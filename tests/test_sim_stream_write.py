"""#4: streamed, replace-safe file writes (file.write_begin / write_data / write_end, protocol 1.18) in the
simulator: the bytes go into /yaffs2/xy-forever/tmp/put-<size>-<crc>, are read back, and A renames the file onto its
target in one step. A cut cable, a full storage and a power cut leave the target old or new, never partial, and the
temporary file goes away. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import os
import struct
import tempfile
import time
import unittest
import zlib
from pathlib import Path

import pytest

from xy_forever import bounds, host_write, usb_proto
from xy_forever import usb_proto_ids as P
from xyf_dev import sim
from xyf_dev.host import host_inventory
from xyf_dev.host import xyf_host as host

UNAVAILABLE = sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent')
TARGET = '/yaffs2/user/stream/song.bin'


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class StreamWriteTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-stream-')
        cls.out = sim.build()
        cls.seeded = sim.seed(Path(cls.tmp.name) / 'seed')
        cls.runs = 0

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        type(self).runs += 1
        self.dir = Path(self.tmp.name) / ('run-%d' % self.runs)
        sim.copy_seed(self.seeded, self.dir / 'yaffs2')
        self.sim = sim.Simulator(
            self.dir / 'yaffs2', self.dir / 'bootpart.bin', binary=self.out, log=self.dir / 'log.txt'
        ).start()
        self.links = []

    def tearDown(self):
        for link in self.links:
            link.t.close()
        self.sim.stop()

    def connect(self, startup_ready=False):
        dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.links.append(dev)
        self.assertEqual(dev.hello()[0], 0)
        if startup_ready:
            self.sim.wait_storage(dev)
        return dev

    def local(self, path):
        return self.dir / 'yaffs2' / path[len('/yaffs2/') :]

    def uploads(self):
        tmp = self.local('/yaffs2/xy-forever/tmp')
        return sorted(p.name for p in tmp.iterdir() if p.name.startswith('put-')) if tmp.is_dir() else []

    def until(self, predicate, what, timeout=bounds.WAIT_S):
        """predicate() on the files, advancing the device clock (B's idle and sweep turns run on it)."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate():
                return
            if self.sim.status()['b'] == 'resetting':
                self.sim.advance(100)
            else:
                self.sim.advance(250)
                self.sim.advance(10)
        self.fail('%s not reached within %g s' % (what, timeout))

    def begin(self, dev, path, data, crc=None, sha=None):
        crc = zlib.crc32(data) & 0xFFFFFFFF if crc is None else crc
        sha = hashlib.sha256(data).digest() if sha is None else sha
        return dev.call(P.WRITE_BEGIN, path.encode() + b'\0' + struct.pack('<II', len(data), crc) + sha, timeout=30.0)[
            0
        ]

    def old(self, data=b'old file\n'):
        path = self.local(TARGET)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return data

    # -- the write ------------------------------------------------------------------------------
    @pytest.mark.sim
    def test_one_read_back_gives_the_crc_and_the_sha256(self):
        """file.write_end reads the file back once for its CRC-32; the reply carries that and the received bytes'
        SHA-256 (1.40), so a checked write needs no file.hash after it."""
        dev = self.connect(startup_ready=True)
        data = bytes(range(256)) * 40
        code, written, back, _, sha = host_write.write_stream(dev, TARGET, data)
        self.assertEqual((code, written, back), (0, len(data), zlib.crc32(data) & 0xFFFFFFFF))
        self.assertEqual(sha, hashlib.sha256(data).digest())
        self.assertEqual(host_write.put_checked(dev, data[::-1], TARGET, say=lambda _: None), (0, True))
        self.assertEqual(self.local(TARGET).read_bytes(), data[::-1])

    @pytest.mark.sim
    def test_user_files_on_fat32(self):
        """/fat32 (another volume: no rename from /yaffs2's tmp/) takes the streamed write in place, read back and
        checked as any other; then renamed (never over a file) and deleted over serial, with nothing staged on /yaffs2.
        storage.space's user storage is /fat32's free count, which the file takes and gives back."""
        dev = self.connect(startup_ready=True)
        free = lambda: host_inventory.free_bytes(dev, host_inventory.USER)
        before = free()
        self.assertGreater(before, 0)
        target = '/fat32/xyf-test/song.bin'
        data = bytes(range(256)) * 70  # 17.5 KiB: three pieces
        code, written, back, _, sha = host_write.write_stream(dev, target, data)
        self.assertEqual((code, written, back), (0, len(data), zlib.crc32(data) & 0xFFFFFFFF))
        self.assertEqual(before - free(), 2 * 32768)  # a cluster for the folder, one for the file (32 KiB clusters)
        self.assertEqual(sha, hashlib.sha256(data).digest())
        self.assertEqual(self.uploads(), [])
        self.assertEqual(host_write.write_stream(dev, target, data[::-1])[0], 0)  # replaced
        code, entries = dev.list_dir('/fat32/xyf-test')
        self.assertEqual((code, [(name, size) for _, size, name in entries]), (0, [(b'song.bin', len(data))]))
        self.assertEqual(dev.rename(target, '/fat32/projects/workspace.xy')[0], P.S_STATE)  # never replaces
        self.assertEqual(dev.rename(target, '/yaffs2/song.bin')[0], P.S_REFUSED)  # never across volumes
        self.assertEqual(dev.rename(target, '/fat32/xyf-test/moved.bin')[0], 0)
        self.assertEqual(
            host_write.stored_sha256(dev, '/fat32/xyf-test/moved.bin'), (0, hashlib.sha256(data[::-1]).digest())
        )
        self.assertEqual(dev.change(P.DELETE_FILE, '/fat32/xyf-test/moved.bin')[0], 0)
        self.assertEqual(dev.change(P.REMOVE_DIR, '/fat32/xyf-test')[0], 0)
        self.assertEqual([name for _, _, name in dev.list_dir('/fat32')[1]], [b'projects'])
        self.assertEqual(free(), before)

    @pytest.mark.sim
    def test_a_failed_or_abandoned_fat32_replace_keeps_the_old_file(self):
        """On /fat32 the bytes go to a temporary name in the target's own folder, renamed onto the target only after
        every check: a failed check or a cut cable leaves the file being replaced as it was, and no temporary file.
        (Before, the target itself was written in place and removed on failure.)"""
        dev = self.connect(startup_ready=True)
        target = '/fat32/xyf-test/song.bin'
        old, new = b'my project\n' * 100, b'new bytes\n' * 50
        self.assertEqual(host_write.write_stream(dev, target, old)[0], 0)

        def kept(dev):
            code, entries = dev.list_dir('/fat32/xyf-test')
            self.assertEqual((code, [name for _, _, name in entries]), (0, [b'song.bin']))
            self.assertEqual(host_write.stored_sha256(dev, target), (0, hashlib.sha256(old).digest()))

        self.assertEqual(self.begin(dev, target, new, crc=0x12345678), 0)  # a wrong CRC: write_end refuses
        self.assertEqual(dev.call(P.WRITE_DATA, struct.pack('<I', 0) + new)[0], 0)
        self.assertEqual(dev.call(P.WRITE_END, b'', timeout=30.0)[0], P.S_CRC)
        kept(dev)
        self.assertEqual(self.begin(dev, target, new), 0)  # a cut cable: abandoned after 5 s without data
        self.assertEqual(dev.call(P.WRITE_DATA, struct.pack('<I', 0) + new[:100])[0], 0)
        dev.t.close()
        self.links.remove(dev)
        self.sim.advance(6000)
        self.sim.advance(10)
        dev = self.connect()
        kept(dev)
        self.assertEqual(host_write.write_stream(dev, target, new)[0], 0)
        self.assertEqual(host_write.stored_sha256(dev, target), (0, hashlib.sha256(new).digest()))
        self.assertEqual([name for _, _, name in dev.list_dir('/fat32/xyf-test')[1]], [b'song.bin'])

    # -- faults ---------------------------------------------------------------------------------
    @pytest.mark.sim
    def test_cable_pull_mid_write_leaves_the_old_file_and_removes_the_upload(self):
        """Kept: USB fault mid write: the old file stays, the temporary one goes."""
        dev = self.connect(startup_ready=True)
        old = self.old()
        data = b'half sent\n' * 500
        self.assertEqual(self.begin(dev, TARGET, data), 0)
        self.assertEqual(dev.call(P.WRITE_DATA, struct.pack('<I', 0) + data[:1024])[0], 0)
        dev.t.close()
        self.links.remove(dev)
        self.until(lambda: not self.uploads(), 'the abandoned upload removed')
        self.assertEqual(self.local(TARGET).read_bytes(), old)
        dev = self.connect()  # the service goes on
        self.assertEqual(host_write.write_stream(dev, TARGET, data)[0], 0)
        self.assertEqual(self.local(TARGET).read_bytes(), data)

    @pytest.mark.sim
    def test_a_failed_piece_write_is_reported_and_the_old_file_stays(self):
        """A writes a piece while B takes the next one from USB, so a failed write (EIO) or a full storage is
        answered at a later piece: still a failure, the old file kept, the upload removed, the service going on."""
        dev = self.connect(startup_ready=True)
        old = self.old()
        data = bytes(range(256)) * 60  # 15 KiB: four pieces of max_data
        # The second piece's write fails: answered at the third piece, which collects it; the last one's: at write_end.
        for fault, value, at in (('fail_write', 2, 8192), ('space', 6000, 8192), ('fail_write', 4, len(data))):
            self.sim.set(fault, value)
            code, written, _, _, _ = host_write.write_stream(dev, TARGET, data)
            self.sim.set('space', -1)
            self.assertEqual((code, written), (P.S_STORAGE, at), fault)
            self.assertEqual((self.local(TARGET).read_bytes(), self.uploads()), (old, []), fault)
        self.assertEqual(host_write.write_stream(dev, TARGET, data)[0], 0)
        self.assertEqual(self.local(TARGET).read_bytes(), data)

    @pytest.mark.sim
    def test_upload_checks_use_one_read_per_32_kib(self):
        """The website's Checking step: write_end on serial, file.hash after MTP. Count requests to A
        separately from the upload. Both checks must cover the short final read too."""
        dev = self.connect(startup_ready=True)
        data = os.urandom((1 << 20) + 17)
        self.assertEqual(self.begin(dev, TARGET, data), 0)
        for at in range(0, len(data), 4096):
            self.assertEqual(dev.call(P.WRITE_DATA, struct.pack('<I', at) + data[at : at + 4096])[0], 0)
        before = self.sim.status()['to_a']
        code, reply = dev.call(P.WRITE_END, timeout=bounds.WAIT_S)
        written = self.sim.status()['to_a']
        self.assertEqual((code, reply[:8]), (0, struct.pack('<II', len(data), zlib.crc32(data))))
        code, reply = dev.call(P.HASH_FILE, TARGET.encode() + b'\0', timeout=bounds.WAIT_S)
        hashed = self.sim.status()['to_a']
        self.assertEqual((code, reply), (0, struct.pack('<I', len(data)) + hashlib.sha256(data).digest()))
        # 33 reads plus EOF, and room for open, close, rename and the mount.
        requests = written - before, hashed - written
        print('upload checks: requests to A', requests)
        self.assertLessEqual(max(requests), 34 + 26, requests)

    @pytest.mark.sim
    def test_a_failed_or_wrong_read_back_is_refused_and_the_old_file_stays(self):
        """file.write_end reads the file back in halves, A reading the next while B hashes this one. A read that
        fails (EIO) or brings a wrong byte, in a half read while B hashed the one before, still fails the write: the old
        file kept, the upload removed, the next write going through."""
        dev = self.connect(startup_ready=True)
        old = self.old()
        data = os.urandom(68 * 1024)  # two 32 KiB reads and one 4 KiB body
        for kind, code in ((1, P.S_STORAGE), (2, P.S_CRC)):
            self.sim.set('read_fault_kind', kind)
            self.sim.set('read_fault', 9)  # the second half's first body
            got, written, _, _, _ = host_write.write_stream(dev, TARGET, data)
            self.assertEqual((got, written), (code, len(data)), kind)
            self.assertEqual((self.local(TARGET).read_bytes(), self.uploads()), (old, []), kind)
        self.assertEqual(host_write.write_stream(dev, TARGET, data)[0], 0)
        self.assertEqual(self.local(TARGET).read_bytes(), data)

    @pytest.mark.sim
    def test_a_byte_changed_on_the_way_to_storage_or_on_it_is_refused(self):
        """Kept: file.write_end compares the stored file with the received bytes: one flipped between their receipt and
        the storage, or on the storage before the end, is `crc`, whichever piece; the old file stays."""
        dev = self.connect(startup_ready=True)
        old, data = self.old(), os.urandom(3 * 4096 + 7)
        for piece in (1, 2, 4):
            self.sim.set('write_flip', piece)
            code, written, back, _, _ = host_write.write_stream(dev, TARGET, data)
            self.assertEqual((code, written), (P.S_CRC, len(data)), piece)
            self.assertNotEqual(back, zlib.crc32(data))
            self.assertEqual((self.local(TARGET).read_bytes(), self.uploads()), (old, []), piece)
        self.begin(dev, TARGET, data)
        for at in range(0, len(data), 4096):
            self.assertEqual(dev.call(P.WRITE_DATA, struct.pack('<I', at) + data[at : at + 4096])[0], 0)
        self.assertEqual(dev.hello()[0], 0)  # the last piece's write collected
        (name,) = self.uploads()
        with (self.local('/yaffs2/xy-forever/tmp') / name).open('r+b') as f:
            f.seek(5000)
            f.write(bytes([data[5000] ^ 0x80]))
        self.assertEqual(dev.call(P.WRITE_END, timeout=bounds.WAIT_S)[0], P.S_CRC)
        self.assertEqual((self.local(TARGET).read_bytes(), self.uploads()), (old, []))

    @pytest.mark.sim
    def test_file_hash_overlapped_reads_fail_or_hash_what_a_read(self):
        """file.hash reads in halves too, A reading the next while B hashes this one. The SHA-256 and size are the
        whole file's; a read that fails (EIO) in a half read while B hashed the one before fails the hash, a wrong byte
        changes it, and the next hash is right again."""
        dev = self.connect(startup_ready=True)
        path = '/yaffs2/xy-forever/tmp/hash/staged.bin'
        data = os.urandom(68 * 1024 + 3)  # two 32 KiB reads and a short tail
        self.local(path).parent.mkdir(parents=True, exist_ok=True)
        self.local(path).write_bytes(data)

        def hashed():
            code, body = dev.call(P.HASH_FILE, path.encode() + b'\0', timeout=bounds.WAIT_S)
            return code, (struct.unpack_from('<I', body)[0], body[4:36]) if code == 0 else None

        self.assertEqual(hashed(), (0, (len(data), hashlib.sha256(data).digest())))
        self.sim.set('read_fault_kind', 1)
        self.sim.set('read_fault', 9)  # the second half's first body
        self.assertEqual(hashed(), (P.S_STORAGE, None))
        self.sim.set('read_fault_kind', 2)
        self.sim.set('read_fault', 9)
        wrong = bytearray(data)
        wrong[32768] ^= 1
        self.assertEqual(hashed(), (0, (len(data), hashlib.sha256(wrong).digest())))
        self.assertEqual(hashed(), (0, (len(data), hashlib.sha256(data).digest())))

    def raw_calls(self, dev, requests, timeout=bounds.WAIT_S):
        """Sends every (kind, payload) at once, seq 1.., without waiting: {seq: (kind, status, body)} once all replied,
        and the seqs in the order their replies came."""
        for seq, (kind, payload) in enumerate(requests, 1):
            dev.t.write(usb_proto.encode(kind, seq, payload))
        replies, order = {}, []
        deadline = time.monotonic() + timeout
        while len(replies) < len(requests) and time.monotonic() < deadline:
            for k, seq, body in dev.parser.feed(dev.t.read(0.05)):
                if seq and seq <= len(requests) and k == requests[seq - 1][0] | usb_proto.REPLY:
                    replies[seq] = (requests[seq - 1][0], struct.unpack_from('<I', body)[0], body[4:])
                    order.append(seq)
        self.assertEqual(len(replies), len(requests), replies)
        return replies, order

    def staged(self, data):
        path = '/yaffs2/xy-forever/tmp/hash/big.bin'
        self.local(path).parent.mkdir(parents=True, exist_ok=True)
        self.local(path).write_bytes(data)
        return path

    @pytest.mark.sim
    def test_file_hash_runs_in_the_menu_loop_while_other_requests_are_answered(self):
        """file.hash is a job of the menu loop's, a slice per pass, its reply at the end. Requests that came
        meanwhile are answered before it: those that read RAM only (hello, diag.status, screen.read) as always, every
        other one busy (a second file.hash, file.read). The hash is still the whole file's, and the service goes on."""
        dev = self.connect(startup_ready=True)
        data = bytes(range(256)) * 1200  # 300 KiB: 10 reads, each 5 ms late on A (a_slow_ms): many passes
        path = self.staged(data)
        self.sim.set('a_slow_ms', 5)
        hashed = (P.HASH_FILE, path.encode() + b'\0')
        replies, order = self.raw_calls(
            dev,
            [
                hashed,
                (P.HELLO, b''),
                (P.STATUS, b''),
                (P.SCREEN, b'\0' * 4),
                hashed,
                (P.READ_FILE, path.encode() + b'\0'),
            ],
        )
        self.sim.set('a_slow_ms', 0)
        self.assertEqual(order[-1], 1, order)  # the hash's reply came last
        self.assertEqual([replies[s][1] for s in range(2, 7)], [0, 0, 0, P.S_BUSY, P.S_BUSY])
        self.assertEqual(replies[1][1:], (0, struct.pack('<I', len(data)) + hashlib.sha256(data).digest()))
        code, body = dev.call(P.HASH_FILE, hashed[1], timeout=bounds.WAIT_S)  # nothing left busy
        self.assertEqual((code, body[4:36]), (0, hashlib.sha256(data).digest()))

    @pytest.mark.sim
    def test_file_hash_read_failure_in_a_later_pass_ends_in_storage(self):
        """A read that fails (EIO) in a later pass of file.hash's job ends it with storage: the file closed, the
        other requests served again, the next hash right."""
        dev = self.connect(startup_ready=True)
        data = bytes(range(256)) * 1200
        path = self.staged(data)
        self.sim.set('a_slow_ms', 5)
        self.sim.set('read_fault_kind', 1)
        self.sim.set('read_fault', 41)  # the 6th 32 KiB read's first body: past the first slice
        replies, _ = self.raw_calls(
            dev, [(P.HASH_FILE, path.encode() + b'\0'), (P.LIST_DIR, b'/yaffs2/\0' + b'\0' * 4)]
        )
        self.sim.set('a_slow_ms', 0)
        self.assertEqual((replies[1][1], replies[2][1]), (P.S_STORAGE, P.S_BUSY))
        self.assertEqual(dev.list_dir('/yaffs2/xy-forever/tmp/hash')[0], 0)
        code, body = dev.call(P.HASH_FILE, path.encode() + b'\0', timeout=bounds.WAIT_S)
        self.assertEqual((code, body[:4], body[4:36]), (0, struct.pack('<I', len(data)), hashlib.sha256(data).digest()))

    @pytest.mark.sim
    def test_power_cut_mid_write_then_the_sweep(self):
        """Kept: Power cut mid write: the old file stays and the sweep removes the leftover."""
        dev = self.connect(startup_ready=True)
        old = self.old()
        data = b'cut short\n' * 500
        self.assertEqual(self.begin(dev, TARGET, data), 0)
        self.sim.set('cut_after', 2)  # the second piece's write
        with self.assertRaises((OSError, TimeoutError)):
            host_write.write_stream(dev, TARGET, data)
        self.until(lambda: self.sim.status()['cuts'] == 1 and self.sim.status()['listening'], 'power cut, restart')
        self.assertEqual(self.local(TARGET).read_bytes(), old)
        self.until(lambda: not self.uploads(), 'the USB start sweep removing the upload')
        self.assertEqual(self.local(TARGET).read_bytes(), old)

    @pytest.mark.sim
    def test_power_cut_right_after_the_rename_keeps_the_new_file(self):
        """Kept: Power cut after the rename: the new file is kept."""
        dev = self.connect(startup_ready=True)
        self.old()
        data = b'renamed then cut\n' * 100
        self.sim.set('rename_fault_kind', 2)
        self.sim.set('rename_fault', 1)
        with self.assertRaises((OSError, TimeoutError)):
            host_write.write_stream(dev, TARGET, data)
        self.until(lambda: self.sim.status()['cuts'] == 1 and self.sim.status()['listening'], 'power cut, restart')
        self.assertEqual((self.local(TARGET).read_bytes(), self.uploads()), (data, []))


if __name__ == '__main__':
    unittest.main()
