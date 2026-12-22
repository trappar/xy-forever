"""A put's SHA-256 check of a file over file.hash's limit (too_large) is no mismatch: the host reads it back and
hashes it, or says plainly it could not check."""

import argparse
import contextlib
import hashlib
import io
import os
import struct
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

from xy_forever import device_client, host_write, package_store, transport
from xy_forever import usb_proto as P
from xyf_dev.host import xyf_host

TOO_LARGE = P.ids.S_TOO_LARGE


class Dev(xyf_host.Device):
    """A device in memory: file.hash answers hash_status (the file's SHA-256 when 0); file.read gives what is stored."""

    def __init__(self, stored, hash_status=TOO_LARGE, read_status=0):
        super().__init__(None)
        self.stored, self.hash_status, self.read_status = stored, hash_status, read_status
        self.hello_info = mock.Mock(pre_v1=False)
        self.hello_info.answers = lambda command: command == P.ids.HASH_FILE
        self.reads = 0

    def call(self, command, payload=b'', timeout=None):
        assert command == P.ids.HASH_FILE
        if self.hash_status:
            return self.hash_status, b''
        return 0, len(self.stored).to_bytes(4, 'little') + hashlib.sha256(self.stored).digest()

    def read_file(self, path, offset):
        self.reads += 1
        return self.read_status, self.stored[offset : offset + P.ids.MAX_READ]


class UploadTests(unittest.TestCase):
    def test_checked_write_computes_each_checksum_once(self):
        data = b'file contents'
        crc, sha = zlib.crc32(data), hashlib.sha256(data).digest()
        header = struct.pack('<II', len(data), crc) + sha
        dev = xyf_host.Device(None)
        dev.hello_info = mock.Mock(pipe=1)
        end = struct.pack('<III', len(data), crc, 0) + sha
        dev.call = mock.Mock(side_effect=[(0, b''), (0, struct.pack('<I', len(data))), (0, end)])
        with (
            mock.patch.object(hashlib, 'sha256', wraps=hashlib.sha256) as digest,
            mock.patch.object(zlib, 'crc32', wraps=zlib.crc32) as checksum,
        ):
            result = host_write.put_checked(dev, data, '/yaffs2/x', say=lambda _: None)
        self.assertEqual(result, (0, True))
        digest.assert_called_once_with(data)
        checksum.assert_called_once_with(data)
        self.assertEqual(dev.call.call_args_list[0].args[1], b'/yaffs2/x\0' + header)

    def test_matching_crc_does_not_excuse_a_wrong_readback_hash(self):
        data = b'x'
        dev = xyf_host.Device(None)
        end = struct.pack('<III', 1, zlib.crc32(data), 0) + bytes(32)
        dev.call = mock.Mock(side_effect=[(0, b''), (0, struct.pack('<I', 1)), (0, end)])
        self.assertEqual(host_write.put_checked(dev, data, '/yaffs2/x', say=lambda _: None), (1, False))

    def test_a_busy_start_and_a_lost_end_reply_are_asked_again(self):
        data = b'x'
        dev = xyf_host.Device(mock.Mock())
        end = struct.pack('<III', 1, zlib.crc32(data), 0) + hashlib.sha256(data).digest()
        busy, sent = (P.ids.S_BUSY, b''), (0, struct.pack('<I', 1))
        dev.call = mock.Mock(side_effect=[busy, (0, b''), sent, TimeoutError(), busy, (0, end)])
        self.assertEqual(host_write.put_checked(dev, data, '/yaffs2/x', say=lambda _: None), (0, True))
        self.assertEqual(dev.t.pause.call_count, 2)

    def test_stage_rejects_bad_counts_before_progress_or_end(self):
        dev = xyf_host.Device(None)
        progress = mock.Mock()
        for reply in (b'', struct.pack('<I', 0), struct.pack('<I', P.ids.PUT_CHUNK + 1)):
            with self.subTest(reply=reply):
                dev.call = mock.Mock(side_effect=[(0, b''), (0, reply)])
                with self.assertRaisesRegex(OSError, 'stage.data'):
                    dev.stage(bytes(P.ids.PUT_CHUNK + 1), progress)
                progress.assert_not_called()

    def test_pipeline_accepts_a_resend_ahead_but_never_past_the_file(self):
        data = bytes(P.ids.MAX_DATA + 1)
        dev = xyf_host.Device(None)
        dev.hello_info = mock.Mock(pipe=2)
        dev.call = mock.Mock(return_value=(0, b''))
        progress = mock.Mock()

        def replies(received):
            yield 0, struct.pack('<I', received)
            yield P.ids.S_STORAGE, b''

        dev.pipeline = mock.Mock(return_value=replies(len(data)))
        result = host_write.write_stream(dev, '/yaffs2/x', data, progress)
        self.assertEqual(result[:2], (P.ids.S_STORAGE, P.ids.MAX_DATA))
        progress.assert_called_once_with(P.ids.MAX_DATA, len(data))
        dev.call.assert_called_once()  # no write_end after a failed piece
        dev.pipeline.return_value = replies(len(data) + 1)
        with self.assertRaisesRegex(OSError, 'file.write_data'):
            host_write.write_stream(dev, '/yaffs2/x', data)

    def test_pipeline_range_recovers_in_1_kib_pieces_and_jumps_past_acknowledged_bytes(self):
        data = bytes(i & 0xFF for i in range(2 * P.ids.MAX_DATA + 500))
        crc, sha = zlib.crc32(data), hashlib.sha256(data).digest()
        dev = xyf_host.Device(None)
        dev.hello_info = mock.Mock(pipe=4)
        calls, pipelines, progress = [], [], []

        def call(kind, payload=b'', timeout=None, **copies):
            calls.append((kind, payload, timeout))
            if kind == P.ids.WRITE_BEGIN:
                return 0, b''
            if kind == P.ids.WRITE_DATA:
                offset = struct.unpack_from('<I', payload)[0]
                self.assertEqual((offset, len(payload) - 4), (0, P.ids.PUT_CHUNK))
                # First 4 KiB chunk had actually landed on the device before its ok reply was lost.
                return 0, struct.pack('<I', P.ids.MAX_DATA)
            self.assertEqual(kind, P.ids.WRITE_END)
            return 0, struct.pack('<III', len(data), crc, 0) + sha

        def pipeline(kind, payloads, depth, timeout):
            sent = [struct.unpack_from('<I', p)[0] for p in payloads]
            pipelines.append((depth, timeout, sent))
            if len(pipelines) == 1:
                yield P.ids.S_RANGE, b''
                return
            done = P.ids.MAX_DATA
            for offset in sent:
                self.assertEqual(offset, done)
                done = min(done + P.ids.PUT_CHUNK, len(data))
                yield 0, struct.pack('<I', done)

        dev.call = call
        dev.pipeline = pipeline
        code, written, back, _, back_sha = host_write.write_stream(
            dev, '/yaffs2/x', data, lambda d, t: progress.append(d)
        )
        self.assertEqual((code, written, back, back_sha), (0, len(data), crc, sha))
        self.assertEqual(pipelines[0][:2], (4, 0.35))
        self.assertEqual(pipelines[1][:2], (4, 0.35))
        self.assertEqual(pipelines[1][2][0], P.ids.MAX_DATA)
        self.assertEqual(progress[0], P.ids.MAX_DATA)
        self.assertEqual(progress[-1], len(data))
        self.assertEqual(progress, sorted(set(progress)))

    def test_unrecoverable_range_or_silent_write_stops_without_write_end(self):
        data = bytes(2 * P.ids.MAX_DATA)
        # Persistent range on the single recovery probe fails at once without write_end.
        dev = xyf_host.Device(None)
        dev.hello_info = mock.Mock(pipe=4)
        dev.call = mock.Mock(side_effect=[(0, b''), (P.ids.S_RANGE, b'')])
        dev.pipeline = mock.Mock(return_value=(r for r in [(P.ids.S_RANGE, b'')]))
        self.assertEqual(host_write.write_stream(dev, '/yaffs2/x', data)[:2], (P.ids.S_RANGE, 0))
        self.assertEqual(len(dev.call.call_args_list), 2)

        # Silent port: short retries, then every second until the command's timeout is over, no write_end.
        silent = xyf_host.Device(None)
        silent.t = mock.Mock()
        silent.hello_info = mock.Mock(pipe=4)
        timeouts, waits = [], []

        def silent_call(kind, payload=b'', timeout=None, again=None, stalls=0):
            if kind == P.ids.WRITE_BEGIN:
                return 0, b''
            timeouts.append(timeout)
            waits.extend(again(n) for n in range(5))
            raise TimeoutError('silent')

        silent.call = silent_call
        silent.pipeline = mock.Mock(side_effect=TimeoutError('silent'))
        with self.assertRaises(TimeoutError):
            host_write.write_stream(silent, '/yaffs2/x', data)
        self.assertEqual(timeouts, [3 * 0.35 + host_write.timeout_of(P.ids.WRITE_DATA)])
        self.assertEqual(waits, [0.35, 0.35, 0.35, 1.0, 2.0])


class LossyPort:
    """A port on its own clock that echoes each request's payload; answers(n) gives the reply numbers (from 1) to
    send when request n came, [] for a lost reply."""

    def __init__(self, answers):
        self.answers, self.now, self.out, self.replies = answers, 0.0, b'', []
        self.parser = P.Parser()

    def write(self, data):
        for kind, seq, body in self.parser.feed(data):
            self.replies.append(P.encode(kind | P.REPLY, seq, bytes(4) + body))
            self.out += b''.join(self.replies[n - 1] for n in self.answers(len(self.replies)))

    def answer(self, data, body):
        for kind, seq, _ in self.parser.feed(data):
            self.out += P.encode(kind | P.REPLY, seq, body)

    def read(self, timeout):
        out, self.out = self.out, b''
        if not out:
            self.now += timeout
        return out


class AskAgainTests(unittest.TestCase):
    def pipeline(self, port, payloads, timeout=15.0):
        dev = xyf_host.Device(port)
        with mock.patch.object(device_client.time, 'monotonic', lambda: port.now):
            return [body for _, body in dev.pipeline(P.ids.READ_STREAM, payloads, 2, timeout)]

    def test_a_request_whose_resend_is_lost_too_is_sent_until_the_timeout(self):
        pieces = [b'one', b'two', b'three']
        # Requests 1 to 4 (two pieces, the first again after 3 s and 6 s) lose their replies; from the fifth on each is
        # answered, with every late reply twice behind the fifth's.
        port = LossyPort(lambda n: [] if n < 5 else [5, 1, 2, 3, 4, 1, 3] if n == 5 else [n])
        self.assertEqual(self.pipeline(port, pieces), pieces)

        silent = LossyPort(lambda n: [])
        with self.assertRaises(TimeoutError):
            self.pipeline(silent, pieces)
        self.assertEqual(len(silent.replies), 2 + 3)
        self.assertLess(silent.now, 3 + 15 + 1)  # no longer than one resend with the whole timeout took

    def test_a_slow_reply_to_the_first_copy_counts(self):
        # The reply to request 1 comes with the third copy, and no copy's own ever does.
        port = LossyPort(lambda n: [1] if n == 3 else [])
        dev = xyf_host.Device(port)
        with mock.patch.object(device_client.time, 'monotonic', lambda: port.now):
            self.assertEqual(dev.call(P.ids.READ_STREAM, b'x', timeout=15.0, again=lambda n: 3.0 * 2**n), (0, b'x'))
        port = LossyPort(lambda n: [1, 2] if n == 4 else [])
        self.assertEqual(self.pipeline(port, [b'one', b'two']), [b'one', b'two'])

    def test_a_port_that_takes_no_bytes_ends_an_upload_as_soon_as_before(self):
        port = LossyPort(lambda n: [n])
        write, stalled = port.write, []

        def stall(data):
            if data[2] != P.ids.WRITE_DATA:
                return write(data)
            port.now += transport.WRITE_STALL
            stalled.append(port.now)
            raise TimeoutError('write timeout')

        port.write = stall
        dev = xyf_host.Device(port)
        dev.hello_info = mock.Mock(pipe=4)
        with (
            mock.patch.object(device_client.time, 'monotonic', lambda: port.now),
            self.assertRaisesRegex(TimeoutError, 'write timeout'),
        ):
            host_write.write_stream(dev, '/yaffs2/x', bytes(P.ids.MAX_DATA))
        self.assertEqual(len(stalled), 1 + 4)
        self.assertLess(port.now, 12)

    def test_the_ask_limit_ends_a_read_once(self):
        port = LossyPort(lambda n: [n])
        waiting = struct.pack('<I', P.ids.S_WAITING)
        with mock.patch.object(port, 'write', lambda data: port.answer(data, waiting)):
            dev, asked = xyf_host.Device(port), []
            dev.on_ask, dev.hello_info = asked.append, mock.Mock(pipe=2, pre_v1=False)
            port.pause = lambda seconds: setattr(port, 'now', port.now + seconds)
            with (
                mock.patch.object(device_client.time, 'monotonic', lambda: port.now),
                mock.patch.dict(os.environ, XYF_ASK_LIMIT_S='30'),
                self.assertRaisesRegex(TimeoutError, 'XYF_ASK_LIMIT_S'),
            ):
                dev.read_all('/yaffs2/x')
        self.assertEqual(len(asked), 1)
        self.assertLess(port.now, 32)

    def test_a_reads_first_request_is_sent_again(self):
        port = LossyPort(lambda n: [] if n < 3 else [3, 1, 2])
        dev = xyf_host.Device(port)
        dev.hello_info = mock.Mock(pipe=2, pre_v1=False)
        with mock.patch.object(device_client.time, 'monotonic', lambda: port.now):
            code, body = dev.read_all('/yaffs2/x')
        self.assertEqual((code, body), (0, b'/yaffs2/x\0' + struct.pack('<II', 0, P.ids.MAX_DATA)))


class HostWriteTests(unittest.TestCase):
    def test_package_file_over_the_hash_limit_reads_through_the_last_empty_range(self):
        data = bytes(range(256)) * 8
        dev = Dev(data)
        session = package_store.Session(dev)
        session.command = mock.Mock()
        self.assertEqual(session.sha256('/yaffs2/x'), hashlib.sha256(data).digest())
        session.command.assert_called_once_with(1)
        self.assertEqual(dev.reads, 3)
        dev.read_status = P.ids.S_NOT_FOUND
        self.assertIsNone(session.sha256('/yaffs2/x', optional=True))

    def test_read_back_hashes_each_stream_piece_and_discards_a_partial_digest(self):
        first = b'a' * P.ids.MAX_DATA
        dev = xyf_host.Device(None)
        dev.hello_info = mock.Mock(pipe=2, pre_v1=False)
        for code in (0, P.ids.S_STORAGE):
            with self.subTest(code=code):
                dev.call = mock.Mock(side_effect=[(TOO_LARGE, b''), (0, first)])
                dev.pipeline = mock.Mock(return_value=iter([(code, b'tail')]))
                digest = mock.Mock(wraps=hashlib.sha256())
                with mock.patch.object(hashlib, 'sha256', return_value=digest):
                    result = host_write.stored_sha256(dev, '/yaffs2/x')
                if code:
                    self.assertEqual(result, (code, b''))
                    digest.update.assert_called_once_with(first)
                else:
                    self.assertEqual(result, (0, hashlib.sha256(first + b'tail').digest()))
                    self.assertEqual(digest.update.call_args_list, [mock.call(first), mock.call(b'tail')])

    def test_stream_probes_for_eof_after_a_full_first_piece(self):
        data = bytes(P.ids.MAX_DATA)
        dev = xyf_host.Device(None)
        dev.hello_info = mock.Mock(pipe=2, pre_v1=False)
        dev.call = mock.Mock(return_value=(0, data))

        def pipeline(kind, payloads, depth, timeout):
            for payload in payloads:
                self.assertEqual(struct.unpack('<II', payload[-8:]), (len(data), len(data)))
                yield 0, b''

        dev.pipeline = pipeline
        self.assertEqual(dev.read_all('/yaffs2/x', limit=len(data)), (0, data))

    def test_stream_and_ranges_report_progress_from_the_first_piece(self):
        data = b'x' * P.ids.MAX_READ + b'end'
        for stream in (False, True):
            with self.subTest(stream=stream):
                dev = Dev(data)
                dev.hello_info = mock.Mock(pipe=1, pre_v1=False)
                dev.hello_info.answers.return_value = stream
                dev.call = mock.Mock(return_value=(0, data[:-3]))
                dev.pipeline = mock.Mock(return_value=iter([(0, b'end')]))
                progress = []
                self.assertEqual(dev.read_all('/yaffs2/x', progress=progress.append), (0, data))
                self.assertEqual(progress, [P.ids.MAX_READ, len(data)])

    def test_a_file_over_the_hash_limit_is_read_back_and_hashed(self):
        data = b'a large file'
        dev = Dev(data)
        self.assertEqual(host_write.stored_sha256(dev, '/yaffs2/x', len(data)), (0, hashlib.sha256(data).digest()))
        self.assertEqual(dev.reads, 1)
        self.assertEqual(host_write.holds(dev, '/yaffs2/x', data), (0, True))
        self.assertEqual(host_write.holds(dev, '/yaffs2/x', b'another one'), (0, False))  # a real difference

    def test_a_file_the_device_hashes_is_not_read_back(self):
        data = b'small'
        dev = Dev(data, hash_status=0)
        self.assertEqual(host_write.holds(dev, '/yaffs2/x', data), (0, True))
        self.assertEqual(dev.reads, 0)

    def put(self, dev, data, hashed=False):
        """xyf-host put of data; hashed: the write's own read-back gave its SHA-256 (1.40)."""
        with tempfile.TemporaryDirectory() as tmp:
            local = Path(tmp) / 'file'
            local.write_bytes(data)
            args = argparse.Namespace(command='put', local=local, remote='/yaffs2/xy-forever/x', no_verify=False)
            out = io.StringIO()
            with mock.patch.object(xyf_host, 'put_checked', return_value=(0, hashed)), contextlib.redirect_stdout(out):
                code = xyf_host.files_command(dev, args)
        return code, out.getvalue()

    def test_put_hashed_by_its_read_back_is_not_hashed_again(self):
        """A 1.40 write's read-back gave the SHA-256: no file.hash, no read-back over USB."""
        data = b'x' * 100
        dev = Dev(b'never asked')
        dev.call = mock.Mock(side_effect=AssertionError('file.hash sent'))
        code, out = self.put(dev, data, hashed=True)
        self.assertEqual(code, 0, out)
        self.assertIn('stored SHA-256 identical', out)
        self.assertEqual(dev.reads, 0)

    def test_put_of_a_large_file_reports_identical(self):
        data = b'x' * 100
        code, out = self.put(Dev(data), data)
        self.assertEqual(code, 0, out)
        self.assertIn('stored SHA-256 identical', out)

    def test_put_never_reports_a_mismatch_for_a_check_that_could_not_run(self):
        data = b'x' * 100
        code, out = self.put(Dev(data, read_status=TOO_LARGE), data)
        self.assertEqual(code, TOO_LARGE, out)
        self.assertNotIn('differs', out)
        self.assertIn('SHA-256 not checked: too_large', out)

    def test_put_reports_a_real_mismatch(self):
        code, out = self.put(Dev(b'y' * 100), b'x' * 100)
        self.assertEqual(code, 1, out)
        self.assertIn('SHA-256 differs', out)


class WriteAreaTests(unittest.TestCase):
    """The write area is /yaffs2 (but bootloader.dev and upgrade/) and all of /fat32; the depth rule is /yaffs2's."""

    def test_fat32_is_writable_whole(self):
        for path in ('/fat32/projects/workspace.xy', '/fat32/xyf-test', '/fat32/upgrade', '/fat32/bootloader.dev'):
            self.assertTrue(host_write.in_write_area(path), path)
        for path in ('/fat32', '/fat32/', '/fat32/a/../b', '/fat320/x', '/yaffs2/upgrade/x', '/yaffs2/bootloader.dev'):
            self.assertFalse(host_write.in_write_area(path), path)

    def test_depth_rule_is_yaffs2_only(self):
        from xy_forever import depth

        deep = '/a/b/c/d/e/f/g/h.bin'
        self.assertIsNone(depth.refusal('/fat32' + deep))
        self.assertIsNotNone(depth.refusal('/yaffs2' + deep))

    def test_device_paths_and_moves(self):
        self.assertEqual(xyf_host.device_path('/fat32/projects'), '/fat32/projects')
        self.assertEqual(xyf_host.device_path('/fat32'), '/fat32')
        with self.assertRaises(SystemExit):
            xyf_host.device_path('/fat320/x')
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(xyf_host.run(['mv', '/fat32/a.bin', '/yaffs2/a.bin']), 2)
        self.assertIn('never between them', out.getvalue())


if __name__ == '__main__':
    unittest.main()
