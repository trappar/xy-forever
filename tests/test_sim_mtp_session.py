"""The MTP session on processor B in the simulator (target/usb/mtp_session, usb_menu job_kind 4), without
real USB: the menu's MTP mode row starts it, the dev command diag.mtp (0x61) is the test transport, and the
scripted MTP client of test_mtp_responder.py drives it. Needs clang++ and the private stock 1.2.1 images
(skipped without them). No device access."""

import hashlib
import random
import shutil
import struct
import tempfile
import time
import unittest
from pathlib import Path

import pytest
import test_mtp_responder as R
from sim_base import UNAVAILABLE, Driver

from xy_forever import bounds, mtp_read, usb_proto
from xy_forever import usb_proto_ids as P
from xyf_dev import paths, sim
from xyf_dev.host import xyf_host as host

TUNNEL = 0x61
PLAY, STOP = 51, 52
PASS_BOUND_MS = 250  # one request per pass (sim timing)


class TunnelClient(R.Client):
    """test_mtp_responder.Client over diag.mtp: out = op 2 (retried while B answers busy), take = op 3 until
    the response container is complete (the session steps the responder from B's menu loop meanwhile)."""

    def __init__(self, dev, sim):
        self.dev, self.sim, self.tid, self.zlps = dev, sim, 0, 0

    def tunnel(self, op, body=b''):
        info, self.dev.hello_info = self.dev.hello_info, None  # diag.mtp is not in the hello list
        try:
            return self.dev.call(TUNNEL, bytes([op]) + body, timeout=10.0)
        finally:
            self.dev.hello_info = info

    def out(self, transfer, timeout=20.0):
        deadline = time.monotonic() + timeout
        while True:
            code, _ = self.tunnel(2, transfer)
            if code == P.S_OK:
                return
            assert code == P.S_BUSY and time.monotonic() < deadline, 'transfer not taken: %d' % code
            self.sim.advance(2)

    def take(self, most=1 << 30, timeout=30.0):
        stream, deadline = b'', time.monotonic() + timeout
        while True:
            at, done = 0, False
            while at + 12 <= len(stream):
                size, kind = struct.unpack_from('<IH', stream, at)
                if at + size > len(stream):
                    break
                at += size
                done = kind == 3
            if done and at == len(stream):
                return stream
            assert time.monotonic() < deadline, 'no response container: %r' % stream[:64]
            code, body = self.tunnel(3, struct.pack('<I', 4096))
            assert code == P.S_OK, code
            self.zlps += struct.unpack_from('<I', body)[0]
            if len(body) == 4:
                self.sim.advance(2)
            stream += body[4:]

    def state(self):
        code, body = self.tunnel(5)
        assert code == P.S_OK
        keys = ('stage', 'bytes_in', 'bytes_out', 'longest_ms', 'device_status', 'link', 'steps', 'requests', 'busy')
        return dict(zip(keys, struct.unpack_from('<9I', body)))


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class MtpSessionTests(Driver, unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        paths.SESSIONS.mkdir(parents=True, exist_ok=True)
        cls.work = Path(tempfile.mkdtemp(prefix='sim-mtp-session-', dir=paths.SESSIONS))  # evidence: private only
        cls.seeded = sim.seed(cls.work / 'seed')
        cls.big = random.Random(35).randbytes(200 * 1024 + 500)  # + the 12-byte header: a multiple of 512 (ZLP)
        (cls.seeded / 'xy-forever/big.bin').write_bytes(cls.big)
        (cls.seeded / 'xy-forever/tmp').mkdir(parents=True, exist_ok=True)
        (cls.seeded / 'user').mkdir(exist_ok=True)
        cls.runs = 0

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.work, ignore_errors=True)

    def setUp(self):
        type(self).runs += 1
        self.dir = self.work / ('run-%d' % self.runs)
        self.root = self.dir / 'yaffs2'
        sim.copy_seed(self.seeded, self.root)
        self.sim = sim.Simulator(self.root, self.dir / 'bootpart.bin', log=self.dir / 'log.txt').start()
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)
        self.c = TunnelClient(self.dev, self.sim)

    def tearDown(self):
        self.dev.t.close()
        self.sim.stop()
        shutil.rmtree(self.dir, ignore_errors=True)

    # -- helpers
    def enter(self, n=1):
        # 188: no MTP mode row (the product enters the session when the composite starts); the sim has no
        # composite, so diag.mtp op 0 enters it.
        self.assertEqual(self.c.tunnel(0)[0], P.S_OK)
        self.assertEqual(self.c.state()['stage'], 1)

    def leave(self, n=1):
        self.assertEqual(self.c.tunnel(1)[0], P.S_OK)  # diag.mtp op 1
        self.until(lambda: not self.c.state()['busy'], "the session's end")
        self.assertEqual(self.c.state()['stage'], 4)

    def file_command(self):
        return self.dev.call(P.LIST_DIR, b'/yaffs2/xy-forever\0' + struct.pack('<I', 0))[0]

    def opened(self):
        self.assertEqual(self.c.transaction(0x1002, 1)[0], R.OK)

    def folder(self, name):
        return self.c.named()[name]

    # -- tests
    @pytest.mark.sim
    def test_browse_download_upload_delete_and_busy(self):
        """Kept: MTP smoke test: browse, download, upload and delete through both processors."""
        self.assertEqual(self.file_command(), P.S_OK)
        self.enter()
        self.assertEqual(self.file_command(), P.S_OK)  # an open session holds nothing
        code, _, info = self.c.transaction(0x1001)
        self.assertEqual(code, R.OK)
        self.assertEqual(mtp_read.device_info(info)['serial'], 'SIM00001')  # the simulator's metadata serial
        self.opened()
        xyf = self.folder('xy-forever')
        names = self.c.named(xyf)
        self.assertIn('big.bin', names)
        self.assertIn('tmp', names)
        code, _, data = self.c.transaction(0x1009, names['big.bin'])
        self.assertEqual(code, R.OK)
        self.assertEqual(data, self.big)  # byte for byte
        self.assertGreaterEqual(self.c.zlps, 1)  # 12 + 200 KiB + 500: a ZLP after the data
        tmp = names['tmp']
        body = random.Random(7).randbytes(5000)
        code, params, _ = self.c.transaction(
            0x100C, R.STORAGE, tmp, data=R.object_info('up.bin', len(body), parent=tmp)
        )
        self.assertEqual(code, R.OK, hex(code))
        handle = params[2]
        self.assertEqual(self.c.transaction(0x100D, data=body)[0], R.OK)
        self.assertEqual((self.root / 'xy-forever/tmp/up.bin').read_bytes(), body)
        self.assertEqual(self.c.transaction(0x100B, handle)[0], R.OK)
        self.assertFalse((self.root / 'xy-forever/tmp/up.bin').exists())
        user = self.folder('user')  # the write rule: user/ is writable
        code, params, _ = self.c.transaction(0x100C, R.STORAGE, user, data=R.object_info('x.bin', 3, parent=user))
        self.assertEqual(code, R.OK)
        self.assertEqual(self.c.transaction(0x100D, data=b'abc')[0], R.OK)
        self.assertEqual((self.root / 'user/x.bin').read_bytes(), b'abc')
        self.assertEqual(self.c.transaction(0x100B, params[2])[0], R.OK)
        self.assertFalse((self.root / 'user/x.bin').exists())
        shutil.rmtree(self.root / 'xy-forever/tmp')  # tmp/ gone: the open makes it again
        code, params, _ = self.c.transaction(0x100C, R.STORAGE, user, data=R.object_info('y.bin', 3, parent=user))
        self.assertEqual(code, R.OK)
        self.assertEqual(self.c.transaction(0x100D, data=b'def')[0], R.OK)
        self.assertEqual((self.root / 'user/y.bin').read_bytes(), b'def')
        self.assertTrue((self.root / 'xy-forever/tmp').is_dir())
        (self.root / 'upgrade').mkdir(exist_ok=True)
        inbox = self.folder('upgrade')
        code, _, _ = self.c.transaction(0x100C, R.STORAGE, inbox, data=R.object_info('x.tfw', 3, parent=inbox))
        self.assertEqual(code, R.ACCESS_DENIED)  # never in the stock updater's inbox
        self.assertFalse((self.root / 'upgrade/x.tfw').exists())
        s = self.c.state()
        self.assertLess(s['longest_ms'], PASS_BOUND_MS, s)
        self.assertEqual(s['link'], 0)
        self.assertTrue(self.lines('mtp screen: stage=1'))
        self.leave()
        self.assertEqual(self.file_command(), P.S_OK)  # serial commands work again

    @pytest.mark.sim
    def test_a_folder_reads_the_same_in_pages_and_entry_by_entry(self):
        """A answers a folder a page at a time (kind and size from the object, a hardlink's from its file); with the
        write window open too. Every name is listed once with the host's kind and size, over file.list and MTP."""
        many = self.root / 'user/many'
        many.mkdir()
        want = {}
        for i in range(90):
            name = ('n%02d-' % i) + 'x' * (i * 3 % 60)
            (many / name).write_bytes(b'z' * (i * 37))
            want[name] = (0, i * 37)
        long = 'L' * 200  # its path still fits; the pages end where any name fits
        (many / long).write_bytes(b'12345')
        want[long] = (0, 5)
        for i in range(3):
            (many / ('sub%d' % i)).mkdir()
            want['sub%d' % i] = (1, 0)
        (many / 'hard').hardlink_to(many / 'n89-xxxxxxxxxxxxxxxxxxxxxxxxxxx')
        want['hard'] = (0, 89 * 37)
        (many / 'soft').symlink_to(many / 'n50-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx')
        want['soft'] = (2, 0)

        def listed():
            rows, skip, more = [], 0, 1
            while more:
                code, body = self.dev.call(P.LIST_DIR, b'/yaffs2/user/many\0' + struct.pack('<I', skip))
                self.assertEqual(code, P.S_OK)
                count, more = struct.unpack_from('<II', body)
                at = 8
                for _ in range(count):
                    kind, size, n = struct.unpack_from('<BIB', body, at)
                    rows.append((body[at + 6 : at + 6 + n].decode(), (kind, size)))
                    at += 6 + n
                self.assertEqual(at, len(body))
                skip += count
            self.assertEqual(len(rows), len(want))
            self.assertEqual(dict(rows), want)

        listed()
        self.enter()
        self.opened()
        folder = self.c.named(self.folder('user'))['many']
        for _ in range(15):  # past the idle menu's storage cleanup, whose requests would count too
            self.sim.advance(1000)
        before = self.sim.status()['to_a']
        # MTP shows files and folders; a link is neither
        shown = {name for name, (kind, _) in want.items() if kind != 2}
        self.assertEqual(set(self.c.named(folder)), shown)
        self.assertLess(self.sim.status()['to_a'] - before, 20)
        # the same with the write window open: a folder made over MTP opens it
        code, params, _ = self.c.transaction(0x100C, R.STORAGE, folder, data=R.object_info('made', fmt=R.FOLDER))
        self.assertEqual(code, R.OK, hex(code))
        want['made'] = (1, 0)
        before = self.sim.status()['to_a']
        self.assertEqual(set(self.c.named(folder)), shown | {'made'})
        self.assertLess(self.sim.status()['to_a'] - before, 20)
        self.leave()
        self.assertEqual(self.dev.change(P.MAKE_DIR, '/yaffs2/user/window')[0], P.S_OK)  # opens the write window
        listed()

    @pytest.mark.sim
    def test_a_folder_of_1100_files_opens(self):
        """Through both processors: every entry once, each object with its name and size; the answer, more than the
        responder stages at once, goes out in parts. Deleted, the folder takes them all."""
        many = self.root / 'user/many'
        many.mkdir()
        sizes = {'%04d' % i + 'x' * 60: 0 if i % 4 else 3 for i in range(1100)}
        for name, size in sizes.items():
            with open(many / name, 'wb') as file:
                file.write(bytes(size))
        self.enter()
        self.opened()
        folder = self.c.named(self.folder('user'))['many']
        handles = self.c.handles(folder)
        self.assertEqual(len(set(handles)), 1100)
        for _ in range(15):  # the idle menu's blob collection runs meanwhile: no file shown here changes
            self.sim.advance(1000)
        before = self.c.state()['requests']
        for handle in handles[::99]:
            info = self.c.info(handle)
            self.assertEqual(info['size'], sizes[info['name']])
        self.assertEqual(self.c.state()['requests'], before)  # all known from the listing
        self.assertEqual(self.c.transaction(0x100B, folder)[0], R.OK)
        self.assertFalse(many.exists())
        self.leave()

    @pytest.mark.sim
    def test_user_storage_fat32(self):
        """The user storage is /fat32, served by A's FatFs provider over the simulated eMMC (a FAT32 image made
        as the device's: an MBR, /projects/workspace.xy): browse, download, upload in place, rename, delete."""
        self.enter()
        self.opened()
        code, _, data = self.c.transaction(0x1004)
        self.assertEqual((code, data), (R.OK, struct.pack('<III', 2, R.STORAGE, R.USER)))

        def named(parent=0xFFFFFFFF):
            code, _, data = self.c.transaction(0x1007, R.USER, 0, parent)
            self.assertEqual(code, R.OK, hex(code))
            handles = struct.unpack_from('<%dI' % struct.unpack_from('<I', data)[0], data, 4)
            return {self.c.info(h)['name']: h for h in handles}

        projects = named()['projects']
        workspace = named(projects)['workspace.xy']
        self.assertEqual(self.c.transaction(0x1009, workspace)[2], b'song')
        body = random.Random(9).randbytes(70000)  # three FAT clusters and a part
        code, params, _ = self.c.transaction(0x100C, R.USER, projects, data=R.object_info('up.bin', len(body)))
        self.assertEqual(code, R.OK, hex(code))
        self.assertEqual(self.c.transaction(0x100D, data=body)[0], R.OK)
        handle = named(projects)['up.bin']
        self.assertEqual(self.c.transaction(0x1009, handle)[2], body)
        self.assertEqual(self.c.transaction(0x9804, handle, 0xDC07, data=R.ptp_string('moved.bin'))[0], R.OK)
        self.assertEqual(self.c.transaction(0x9804, handle, 0xDC07, data=R.ptp_string('workspace.xy'))[0], 0xA803)
        moved = named(projects)['moved.bin']
        self.assertEqual(self.c.transaction(0x1009, moved)[2], body)
        self.assertEqual(self.c.transaction(0x100B, moved)[0], R.OK)
        self.assertEqual(set(named(projects)), {'workspace.xy'})
        self.assertFalse(any((self.root / 'xy-forever/tmp').glob('put-*')))  # nothing staged on /yaffs2
        self.leave()

    @pytest.mark.sim
    def test_a_failed_fat32_upload_keeps_the_file_it_would_replace(self):
        """On /fat32 an upload goes to a temporary name in its folder, put onto the name after the last byte: an
        incomplete one leaves the file it was replacing as it was, and no temporary file; a whole one replaces it.
        (Before, the upload was the file itself, written in place, and a failed one was removed.)"""
        self.enter()
        self.opened()

        def named(parent=0xFFFFFFFF):
            code, _, data = self.c.transaction(0x1007, R.USER, 0, parent)
            self.assertEqual(code, R.OK, hex(code))
            handles = struct.unpack_from('<%dI' % struct.unpack_from('<I', data)[0], data, 4)
            return {self.c.info(h)['name']: h for h in handles}

        projects = named()['projects']
        body = random.Random(4).randbytes(5000)
        info = R.object_info('workspace.xy', len(body) + 1)  # one byte more than comes: incomplete
        self.assertEqual(self.c.transaction(0x100C, R.USER, projects, data=info)[0], R.OK)
        self.assertEqual(self.c.transaction(0x100D, data=body)[0], 0x2007)  # Incomplete_Transfer
        files = named(projects)
        self.assertEqual(set(files), {'workspace.xy'})
        self.assertEqual(self.c.transaction(0x1009, files['workspace.xy'])[2], b'song')
        info = R.object_info('workspace.xy', len(body))
        self.assertEqual(self.c.transaction(0x100C, R.USER, projects, data=info)[0], R.OK)
        self.assertEqual(self.c.transaction(0x100D, data=body)[0], R.OK)
        files = named(projects)
        self.assertEqual(set(files), {'workspace.xy'})
        self.assertEqual(self.c.transaction(0x1009, files['workspace.xy'])[2], body)
        self.leave()

    @pytest.mark.sim
    def test_upload_during_a_file_hash(self):
        """An MTP upload that comes while file.hash runs goes through: the hash lets go of its file for the
        operation (A opens its write window only with nothing of B's open) and goes on after it, still right. (Before,
        the upload failed with General_Error.)"""
        self.enter()
        self.opened()
        data = random.Random(9).randbytes(1 << 20)  # 32 reads, each 10 ms late on A: past the upload
        (self.root / 'xy-forever/tmp/hashed.bin').write_bytes(data)
        caught, feed = [], self.dev.parser.feed

        def keep_hash(chunk):  # the hash's reply, whichever call reads it
            frames = feed(chunk)
            caught.extend(f for f in frames if f[0] == P.HASH_FILE | P.REPLY and f[1] == 99)
            return [f for f in frames if f not in caught]

        self.dev.parser.feed = keep_hash
        self.sim.set('a_slow_ms', 10)
        self.dev.t.write(usb_proto.encode(P.HASH_FILE, 99, b'/yaffs2/xy-forever/tmp/hashed.bin\0'))
        tmp = self.c.named(self.folder('xy-forever'))['tmp']
        body = random.Random(7).randbytes(5000)
        code, _, _ = self.c.transaction(0x100C, R.STORAGE, tmp, data=R.object_info('up.bin', len(body), parent=tmp))
        self.assertEqual(code, R.OK, hex(code))
        self.assertEqual(self.c.transaction(0x100D, data=body)[0], R.OK)
        self.assertEqual((self.root / 'xy-forever/tmp/up.bin').read_bytes(), body)
        deadline = time.monotonic() + 30
        while not caught:
            self.assertLess(time.monotonic(), deadline, 'no file.hash reply')
            self.assertEqual(self.dev.call(P.STATUS)[0], P.S_OK)
        self.sim.set('a_slow_ms', 0)
        body = caught[0][2]
        self.assertEqual(body[:8], struct.pack('<II', 0, len(data)))
        self.assertEqual(body[8:40], hashlib.sha256(data).digest())

    @pytest.mark.sim
    def test_a_silent_clean_error_b_alive(self):
        """Kept: MTP fault: a silent A gives a clean error and B stays alive."""
        self.enter()
        self.opened()
        xyf = self.folder('xy-forever')
        before = self.sim.status()['a_silenced']
        self.sim.set('a_silent', 1)
        self.c.out(self.c.command(0x1007, R.STORAGE, 0, xyf))  # a listing: B's next request is held
        self.until(lambda: self.sim.status()['a_silenced'] != before, 'the request held', 5)
        for _ in range(3):
            self.sim.advance(6000)  # past the request's bound
        self.sim.set('a_silent', 0)
        answers = self.c.answers(self.c.take(timeout=bounds.WAIT_S))
        self.assertEqual(answers[-1][1], R.BUSY)  # a clean error (f_link: Device_Busy)
        self.assertEqual(self.c.state()['link'], 1)
        self.assertEqual(self.dev.hello()[0], 0)  # B alive
        self.assertEqual(self.dev.call(P.STATUS)[0], P.S_OK)
        self.leave()  # leaving still works cleanly
        self.assertEqual(self.file_command(), P.S_LINK)  # the link is down: B answers link
        # Entering needs nothing of A (the composite enables the session at its start); each operation that
        # needs the files checks A first and answers Device_Busy while A is gone (the link above).


if __name__ == '__main__':
    unittest.main()
