"""Faster serial transfers (protocol 1.33) in the simulator: file.read_stream keeps a file open between pieces, and with
hello pipe=4 the hosts send max_data pieces with several requests in flight (file.read_stream, file.write_data). Older
devices (no file.read_stream, pipe=1 on the stock serial fallback) keep the 1 KiB path. A damaged, cut short or aborted
transfer never passes as whole, and a lost reply's request is sent again. Needs clang++ and the private stock 1.2.1
images (skipped without them). No device access."""

import hashlib
import os
import struct
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

import pytest

from xy_forever import host_write
from xy_forever import usb_proto as P
from xyf_dev import sim
from xyf_dev.host import xyf_host as host

ids = P.ids
UNAVAILABLE = sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent')
TARGET = '/yaffs2/user/fast/image.bin'
SIZE = 2_373_336  # the stock os.ldr's size: what xyf stock-os and xyf dev move


def old_client(dev):
    """The host as before 1.33: no file.read_stream, one request at a time."""
    dev.hello_info.cmds &= ~(1 << ids.READ_STREAM)
    dev.hello_info.keys.pop('pipe')


class CutReplies:
    """The transport with the last `cut` bytes of chosen replies lost (Web Serial's lost tails): replies by number
    of the given type, from 1."""

    def __init__(self, port, kind, cuts):
        self.port, self.kind, self.cuts = port, kind | P.REPLY, dict(cuts)
        self.parser, self.seen = P.Parser(), 0

    def write(self, data):
        self.port.write(data)

    def read(self, timeout):
        out = b''
        for kind, seq, body in self.parser.feed(self.port.read(timeout)):
            frame = P.encode(kind, seq, body)
            if kind == self.kind:
                self.seen += 1
                frame = frame[: len(frame) - self.cuts.get(self.seen, 0)]
            out += frame
        return out

    def close(self):
        self.port.close()


class LateReply:
    """The transport with the first reply of the given type kept back until the reply to its resend came, then given
    twice. sent, answered: the (seq, payload) of that type's requests and the (seq, body) of its replies."""

    def __init__(self, port, kind):
        self.port, self.kind, self.late = port, kind, None
        self.out, self.parser = P.Parser(), P.Parser()
        self.sent, self.answered = [], []

    def write(self, data):
        self.sent += [(seq, body) for kind, seq, body in self.out.feed(data) if kind == self.kind]
        self.port.write(data)

    def read(self, timeout):
        out = b''
        for kind, seq, body in self.parser.feed(self.port.read(timeout)):
            frame = P.encode(kind, seq, body)
            if kind == self.kind | P.REPLY:
                self.answered.append((seq, body))
                if len(self.answered) == 1:
                    self.late = frame
                    continue
                again = [s for s, payload in self.sent[1:] if payload == self.sent[0][1]]
                if self.late and seq in again:
                    frame, self.late = frame + 2 * self.late, None
            out += frame
        return out

    def close(self):
        self.port.close()


class CutRequests:
    """The transport with the last `cut` bytes of chosen requests lost: requests by number of the given type,
    from 1."""

    def __init__(self, port, kind, cuts):
        self.port, self.kind, self.cuts = port, kind, dict(cuts)
        self.parser, self.seen = P.Parser(), 0

    def write(self, data):
        out = b''
        for kind, seq, body in self.parser.feed(data):
            frame = P.encode(kind, seq, body)
            if kind == self.kind:
                self.seen += 1
                cut = self.cuts.get(self.seen, 0)
                frame = frame[: max(0, len(frame) - cut)]
            out += frame
        self.port.write(out)

    def read(self, timeout):
        return self.port.read(timeout)

    def pause(self, seconds):
        self.port.pause(seconds)

    def close(self):
        self.port.close()


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class FastSerialTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-fast-serial-')
        cls.out = sim.build()
        cls.runs = 0

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def start(self, stock_serial=False):
        type(self).runs += 1
        self.dir = Path(self.tmp.name) / ('run-%d' % self.runs)
        sim.seed(self.dir / 'yaffs2')
        machine = sim.Simulator(
            self.dir / 'yaffs2', self.dir / 'bootpart.bin', binary=self.out, log=self.dir / 'log.txt'
        )
        if stock_serial:  # the device's limits on the stock serial fallback (usb_menu_transport.cpp pipe_depth)
            os.environ['XYF_SIM_STOCK_SERIAL'] = '1'
        try:
            self.sim = machine.start()
        finally:
            os.environ.pop('XYF_SIM_STOCK_SERIAL', None)
        self.addCleanup(self.sim.stop)

    def connect(self):
        dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.addCleanup(dev.t.close)
        self.assertEqual(dev.hello()[0], 0)
        return dev

    def local(self, path):
        return self.dir / 'yaffs2' / path[len('/yaffs2/') :]

    def uploads(self):
        tmp = self.local('/yaffs2/xy-forever/tmp')
        return sorted(p.name for p in tmp.iterdir() if p.name.startswith('put-')) if tmp.is_dir() else []

    def measured(self, work):
        """work()'s result, the device time it took (ms) and the link messages B sent A for it."""
        before = self.sim.status()
        result = work()
        after = self.sim.status()
        return result, after['clock_ms'] - before['clock_ms'], after['to_a'] - before['to_a']

    def sent(self, dev):
        """The request types dev sends from now on, in order."""
        kinds, write = [], dev.t.write

        def spy(data):
            kinds.extend(kind for kind, _, _ in P.Parser().feed(data))
            write(data)

        dev.t.write = spy
        return kinds

    @pytest.mark.gate  # the 1.32 path's 2.3 MB (about 14000 requests to A): the sim tier has no room
    def test_a_2_3_mb_image_moves_with_a_fraction_of_the_link_traffic(self):
        """Kept: the throughput measure: a 2.3 MB image written and read back whole, both ways, the new path
        (max_data pieces, pipe in flight, the file kept open) against the 1.32 path on the same device; device time and
        B's requests to A, which the simulator counts (it has no USB timing: the device's own figures are measured on
        it)."""
        self.start()
        data = hashlib.shake_256(b'xyf').digest(SIZE)
        figures = {}
        for path in ('new', 'old'):
            dev = self.connect()
            if path == 'old':
                old_client(dev)
            self.assertEqual(dev.hello_info.pipe, ids.MAX_PIPE if path == 'new' else 1)
            kinds = self.sent(dev)
            code, write_ms, write_msgs = self.measured(lambda: host_write.put(dev, data, TARGET, say=lambda _: None))
            self.assertEqual(code, 0)
            (code, back), read_ms, read_msgs = self.measured(lambda: dev.read_all(TARGET, limit=SIZE + 8192))
            self.assertEqual((code, back == data), (0, True))
            self.assertEqual(self.local(TARGET).read_bytes(), data)
            figures[path] = write_ms, write_msgs, read_ms, read_msgs
            stream = ids.READ_STREAM in kinds
            self.assertEqual((stream, ids.READ_FILE in kinds), (path == 'new', path == 'old'))
            if path == 'new':
                # The website's Checking step: write_end on serial, file.hash after MTP. Allow one
                # request per 32 KiB plus EOF and fixed work (mount, open, close, rename, menu traffic).
                checks = SIZE // 32768 + 2 + 40
                self.assertLessEqual(write_msgs, kinds.count(ids.WRITE_DATA) + checks)
                (code, reply), _, requests = self.measured(lambda: dev.call(ids.HASH_FILE, TARGET.encode() + b'\0'))
                self.assertEqual((code, reply), (0, struct.pack('<I', SIZE) + hashlib.sha256(data).digest()))
                self.assertLessEqual(requests, checks)
            dev.t.close()
        new, old = figures['new'], figures['old']
        print(
            '2.3 MB (device ms, link messages): write %s, read %s; 1.32 path: write %s, read %s'
            % (new[:2], new[2:], old[:2], old[2:])
        )
        # A read: one request to A per 4 KiB, not six per 1 KiB. Its device time is printed, not compared: while the
        # simulator waits on a busy host's next request its clock steps on, so a loaded run reads slower.
        self.assertLess(new[3] * 10, old[3])
        self.assertLess(new[1] * 2, old[1])  # a write (with its read-back): 4 KiB storage writes, 32 KiB reads

    @pytest.mark.sim
    def test_the_stock_serial_fallback_and_older_hosts_keep_1_kib_one_at_a_time(self):
        """Kept: compatibility: on the stock serial fallback the device says pipe=1 and refuses a 4 KiB piece; the
        hosts then read and write 1 KiB pieces, one at a time, as an older host does with any device."""
        self.start(stock_serial=True)
        dev = self.connect()
        self.assertEqual(dev.hello_info.pipe, 1)
        self.assertIn(';pipe=1;', dev.hello_info.text)
        data = os.urandom(5000)
        self.assertEqual(host_write.put(dev, data, TARGET, say=lambda _: None), 0)
        payload = TARGET.encode() + b'\0'
        self.assertEqual(dev.call(ids.READ_STREAM, payload + struct.pack('<II', 0, 4096))[0], ids.S_BAD_REQUEST)
        kinds = self.sent(dev)
        self.assertEqual(dev.read_all(TARGET), (0, data))
        self.assertEqual(kinds, [ids.READ_STREAM] * 5)  # 1 KiB pieces, the last short
        del kinds[:]
        self.assertEqual(host_write.put(dev, data[::-1], TARGET, say=lambda _: None), 0)
        self.assertEqual(kinds.count(ids.WRITE_DATA), 5)
        self.assertEqual(self.local(TARGET).read_bytes(), data[::-1])

    @pytest.mark.sim
    def test_lost_reply_tails_damaged_cut_short_and_aborted_transfers(self):
        """Kept: integrity with requests in flight: a reply whose tail is lost is asked again and the bytes come
        whole; a damaged piece or a write cut short never replaces the target (file.write_end's CRC-32 and SHA-256);
        an aborted read leaves the device answering and the file readable again."""
        self.start()
        dev = self.connect()
        data = os.urandom(10 * ids.MAX_DATA + 99)
        self.assertEqual(host_write.put(dev, data, TARGET, say=lambda _: None), 0)
        head = TARGET.encode() + b'\0'
        quiet = b'\xff' * 50_000 + data  # masked replies (1.53): the same bytes, none of those sent 0xFF
        self.assertEqual(host_write.put(dev, quiet, TARGET, say=lambda _: None), 0)
        ask = lambda at: dev.call(ids.READ_STREAM, head + struct.pack('<III', at, 4096, 1))[1]
        self.assertEqual(b''.join(P.unmask(ask(at)) for at in range(0, len(quiet), 4096)), quiet)
        code, body = dev.call(ids.READ_STREAM, head + struct.pack('<III', 0, 4096, 1))
        self.assertEqual((code, len(body), body.count(0xFF)), (0, 4116, 0))
        for tail in (struct.pack('<III', 0, 4096, 2), bytes(10)):
            self.assertEqual(dev.call(ids.READ_STREAM, head + tail)[0], ids.S_BAD_REQUEST)
        self.assertEqual(host_write.put(dev, data, TARGET, say=lambda _: None), 0)
        kinds = self.sent(dev)
        dev.t = CutReplies(dev.t, ids.READ_STREAM, {2: 40, 7: 5})  # two pieces' replies cut short
        self.assertEqual(dev.read_all(TARGET), (0, data))
        self.assertEqual(kinds.count(ids.READ_STREAM), 11 + 3 + 2)  # the pieces, the three past the end, two resends
        dev.t = dev.t.port
        dev.t = CutReplies(dev.t, ids.WRITE_DATA, {3: 6})
        other = data[::-1]
        self.assertEqual(host_write.put(dev, other, TARGET, say=lambda _: None), 0)  # the lost reply's piece again
        dev.t = dev.t.port
        self.assertEqual(self.local(TARGET).read_bytes(), other)

        # A damaged piece: the announced checks fail at the end; the target and the device's tmp/ stay clean.
        crc, sha = zlib.crc32(data) & 0xFFFFFFFF, hashlib.sha256(data).digest()
        head = TARGET.encode() + b'\0' + struct.pack('<II', len(data), crc) + sha
        self.assertEqual(dev.call(ids.WRITE_BEGIN, head, timeout=30.0)[0], 0)
        pieces = [struct.pack('<I', at) + data[at : at + ids.MAX_DATA] for at in range(0, len(data), ids.MAX_DATA)]
        pieces[3] = pieces[3][:100] + bytes([pieces[3][100] ^ 1]) + pieces[3][101:]
        self.assertEqual([code for code, _ in dev.pipeline(ids.WRITE_DATA, pieces, ids.MAX_PIPE, 30.0)], [0] * 11)
        self.assertEqual(dev.call(ids.WRITE_END, timeout=60.0)[0], ids.S_CRC)
        # Cut short: file.write_end refuses it (state) and the target stays as it was.
        self.assertEqual(dev.call(ids.WRITE_BEGIN, head, timeout=30.0)[0], 0)
        list(dev.pipeline(ids.WRITE_DATA, pieces[:5], ids.MAX_PIPE, 30.0))
        self.assertEqual(dev.call(ids.WRITE_END, timeout=60.0)[0], ids.S_STATE)
        self.assertEqual(self.local(TARGET).read_bytes(), other)

        # An aborted read: the host stops after two pieces; its file is closed on the next request (or after 1 s).
        replies = dev.pipeline(
            ids.READ_STREAM,
            (TARGET.encode() + b'\0' + struct.pack('<II', at, ids.MAX_DATA) for at in range(0, 1 << 20, ids.MAX_DATA)),
            ids.MAX_PIPE,
            15.0,
        )
        self.assertEqual([next(replies)[1], next(replies)[1]], [other[:4096], other[4096:8192]])
        replies.close()  # the replies to the requests still out come later, stale: dropped
        self.sim.advance(6000)  # past the read stream's idle close (1 s) and the cut-short upload's (5 s)
        self.assertEqual(dev.read_all(TARGET), (0, other))
        self.assertEqual(self.uploads(), [])

    def bad_frames(self, dev, kind, at, piece):
        """A piece at `at` damaged, cut short, then with other bytes than its CRC-32 says: none is answered."""
        whole = P.encode(kind, 200, struct.pack('<I', at) + piece)
        for bad in (
            whole[:14] + bytes([whole[14] ^ 0xFF]) + whole[15:],  # a data byte
            whole[:-4] + bytes(4),  # the CRC-32
            whole[: len(whole) // 2],  # its second half lost
        ):
            dev.t.write(bad)
            self.sim.advance(2 * ids.IDLE_RESET_MS)  # the cut frame's rest never comes

    @pytest.mark.sim
    def test_damaged_short_and_resent_frames_leave_no_byte_behind(self):
        """Kept: a frame is received where it is checked, never where its bytes go: a damaged or cut-short piece leaves
        nothing in the staged image (what an install writes) or in the file's next piece, and neither does a resend
        whose bytes differ: refused by the staging, not stored again by the file."""
        self.start()
        dev = self.connect()
        data, other = os.urandom(3 * ids.MAX_DATA + 11), os.urandom(ids.MAX_DATA)
        header = struct.pack('<II', len(data), zlib.crc32(data)) + hashlib.sha256(data).digest()
        staged, streamed = '/yaffs2/user/fast/staged.bin', '/yaffs2/user/fast/streamed.bin'
        for kind, begin, end, differs in (
            (P.PUT_DATA, (P.PUT_BEGIN, header), P.PUT_END, ids.S_RANGE),
            (ids.WRITE_DATA, (ids.WRITE_BEGIN, streamed.encode() + b'\0' + header), ids.WRITE_END, 0),
        ):
            self.assertEqual(dev.call(*begin, timeout=30.0)[0], 0)
            for at in range(0, len(data), ids.MAX_DATA):
                piece = data[at : at + ids.MAX_DATA]
                self.bad_frames(dev, kind, at, other[: len(piece)])
                self.assertEqual(dev.call(kind, struct.pack('<I', at) + piece), (0, struct.pack('<I', at + len(piece))))
                if at:  # the piece before again: the same bytes, then others
                    again = struct.pack('<I', at - ids.MAX_DATA)
                    self.assertEqual(dev.call(kind, again + data[at - ids.MAX_DATA : at])[0], 0)
                    self.assertEqual(dev.call(kind, again + other)[0], differs)
            self.assertEqual(dev.call(end, timeout=60.0)[0], 0)
        self.assertEqual(dev.file_write(staged, hashlib.sha256(data).digest(), 60.0)[0], 0)
        self.assertEqual(self.local(staged).read_bytes(), data)
        self.assertEqual(self.local(streamed).read_bytes(), data)

    @pytest.mark.sim
    def test_a_file_changed_while_a_read_is_ahead_reads_as_it_is_now(self):
        """Kept: A reads up to 16 KiB past the piece asked for. A change of that file, or the write window opening for
        another, drops those bytes: the next piece comes from the file as it is then."""
        self.start()
        dev = self.connect()
        old, new = os.urandom(9 * ids.MAX_DATA + 3), os.urandom(9 * ids.MAX_DATA + 3)

        def piece(at):
            request = TARGET.encode() + b'\0' + struct.pack('<II', at, ids.MAX_DATA)
            code, body = dev.call(ids.READ_STREAM, request, timeout=15.0)
            self.assertEqual(code, 0)
            return body

        for ahead in (1, 2, 3):  # the change at each phase of the read-ahead's halves
            self.assertEqual(host_write.put(dev, old, TARGET, say=lambda _: None), 0)
            for k in range(ahead):
                self.assertEqual(piece(k * ids.MAX_DATA), old[k * ids.MAX_DATA :][: ids.MAX_DATA])
            self.assertEqual(host_write.put(dev, b'x', TARGET + '.other', say=lambda _: None), 0)  # the window opens
            self.assertEqual(piece(ahead * ids.MAX_DATA), old[ahead * ids.MAX_DATA :][: ids.MAX_DATA])
            self.assertEqual(host_write.put(dev, new, TARGET, say=lambda _: None), 0)
            for k in range(ahead + 1, 10):
                self.assertEqual(piece(k * ids.MAX_DATA), new[k * ids.MAX_DATA :][: ids.MAX_DATA], (ahead, k))
            self.assertEqual(piece(len(new)), b'')

    @pytest.mark.sim
    def test_a_piece_sent_again_is_stored_once_and_its_late_first_reply_dropped(self):
        """file.write_data and stage.data answer a piece they have with ok and their unchanged count, storing nothing;
        the first copy's reply, coming after the second's, changes nothing on the host."""
        self.start()
        dev = self.connect()
        data = os.urandom(9 * ids.MAX_DATA + 77)
        for kind, send in (
            (ids.WRITE_DATA, lambda: host_write.put(dev, data, TARGET, say=lambda _: None)),
            (ids.PUT_DATA, lambda: dev.stage(data)),
        ):
            with self.subTest(kind=kind):
                port = dev.t = LateReply(dev.t, kind)
                try:
                    result = send()
                finally:
                    dev.t = port.port
                self.assertFalse(result[0] if isinstance(result, tuple) else result)
                self.assertIsNone(port.late)  # it came, after the resend's
                self.assertEqual(len(port.sent), 10 + 1)
                counts = [struct.unpack('<II', body)[1] for _, body in port.answered]
                again = next(i for i, (_, p) in enumerate(port.sent) if i and p == port.sent[0][1])
                self.assertEqual(counts[again], counts[again - 1])  # the resend added nothing
                self.assertEqual(counts[-1], len(data))
        self.assertEqual(self.local(TARGET).read_bytes(), data)

    @pytest.mark.sim
    def test_cut_outbound_write_requests_recover_and_unrecoverable_loss_keeps_old_file(self):
        """A pipelined file.write_data request that loses bytes on the way counts bad_crc on the device while the
        later requests in flight answer range; the host resumes at the missing offset in 1 KiB pieces, and
        file.write_end still verifies the read-back. Persistent loss fails clearly without replacing the existing file."""
        self.start()
        dev = self.connect()
        old = b'kept when upload fails\n' * 100
        self.assertEqual(host_write.put(dev, old, TARGET, say=lambda _: None), 0)

        data = os.urandom(16 * ids.MAX_DATA + 321)
        progress = []
        # Piece 2 (4 KiB at 4096) loses 12 bytes: bad_crc, and range on the pieces after it in flight; then two
        # 1 KiB pieces lose bytes too. hold_clock: device time moves by the client's pause after a stall, as wall time
        # does on an OP-XY.
        self.sim.set('hold_clock', 1)
        try:
            dev.t = CutRequests(dev.t, ids.WRITE_DATA, {2: 12, 15: 20, 65: 8})
            code, hashed = host_write.put_checked(
                dev, data, TARGET, progress=lambda d, _: progress.append(d), say=lambda _: None
            )
        finally:
            dev.t = dev.t.port
            self.sim.set('hold_clock', 0)
        self.assertEqual((code, hashed), (0, True))
        self.assertEqual(self.local(TARGET).read_bytes(), data)
        self.assertEqual(self.uploads(), [])
        self.assertEqual(progress[-1], len(data))
        self.assertEqual(progress, sorted(set(progress)))
        usb = host.decode_status(dev.call(P.STATUS)[1])['usb_service']
        self.assertGreaterEqual(usb['bad_crc'], 2)
        self.assertGreaterEqual(usb['dropped'], 4099)

        # Persistent outbound loss: fails without publishing partial data, and tmp/ cleans up after 5 s.
        replacement = os.urandom(4 * ids.MAX_DATA)
        self.sim.set('hold_clock', 1)
        try:
            dev.t = CutRequests(dev.t, ids.WRITE_DATA, dict.fromkeys(range(1, 40), 32))
            with mock.patch.object(host_write, 'timeout_of', return_value=0.5), self.assertRaises(TimeoutError):
                host_write.put_checked(dev, replacement, TARGET, say=lambda _: None)
        finally:
            dev.t = dev.t.port
            self.sim.set('hold_clock', 0)
        self.assertEqual(self.local(TARGET).read_bytes(), data)
        self.sim.advance(6000)
        self.assertEqual(self.uploads(), [])
