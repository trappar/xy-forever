"""Package transactions on the real simulator service, with a cut at every mutation boundary."""

import hashlib
import shutil
import tempfile
import time
import unittest
from pathlib import Path

import pytest
from test_ldr import image

from xy_forever import firmware_tfw, recovery, xyf_entry
from xy_forever import package_store as S
from xy_forever import usb_proto as P
from xy_forever.common import Refused
from xyf_dev import sim
from xyf_dev.host import xyf_host as host


def package(label, content):
    data = image([(4, 0x1000, 2, 0, label.encode())])
    files = {
        'os.ldr': data,
        'manifest.json': xyf_entry.firmware_document(label, '0', 'unverified', data),
        'content.sha256': S.list_text(content),
        'firmware.version': b'test-v1\n',
    }
    files['files.sha256'] = S.list_text(files)
    S.validate(files)
    return files


class Cut(Exception):
    pass


class CountSession(S.Session):
    steps = 0
    stop = None
    simulator = None

    def after(self):
        self.steps += 1
        if self.steps == self.stop:
            self.simulator.control('cut')
            raise Cut()

    def put(self, *args):
        super().put(*args)
        self.after()

    def change(self, *args):
        super().change(*args)
        self.after()

    def rename(self, *args):
        super().rename(*args)
        self.after()


@unittest.skipIf(sim.available(), sim.available())
class Packages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-sim-package-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.build = sim.build()

    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(dir=self.work))
        self.root = sim.seed(self.dir / 'yaffs2', image([(4, 0x1000, 2, 0, b'base')]))
        self.sim = sim.Simulator(self.root, self.dir / 'boot.bin', binary=self.build, log=self.dir / 'sim.log').start()
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)
        self.addCleanup(self.close)

    def close(self):
        self.dev.t.close()
        self.sim.stop()
        shutil.rmtree(self.dir)

    def reconnect(self):
        self.dev.t.close()
        until = time.monotonic() + 15
        while not self.sim.status()['listening']:
            self.assertLess(time.monotonic(), until)
            self.sim.advance(20)
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)

    @pytest.mark.sim
    def test_queue_firmware_and_skip_duplicate(self):
        data = bytearray(9000)
        data[:4] = bytes.fromhex('babecafe')
        data[8:16] = bytes.fromhex('0100020006000000')
        data[64:69] = bytes.fromhex('beefcafe01')
        lines, progress = [], []
        for attempt in range(2):
            progress.clear()
            result = firmware_tfw.add_firmware(
                self.dev, bytes(data), startup=not attempt, out=lines.append, progress=lambda n, _: progress.append(n)
            )
            self.assertEqual(result.id, 'opxy-126')
            self.assertEqual(result.name, 'OP-XY 1.2.6')
            self.assertEqual((self.root / 'xy-forever/inbox/opxy-126.tfw').read_bytes(), data)
            if not attempt:
                self.assertEqual(progress[-1], len(data))
            else:
                self.assertFalse(progress)
                self.assertIn('already queued', lines[-1])
        self.assertFalse((self.root / 'xy-forever/firmware/opxy-126').exists())
        data[-1] ^= 1
        with self.assertRaisesRegex(Refused, 'different file is queued'):
            firmware_tfw.add_firmware(self.dev, bytes(data))
        self.assertEqual((self.root / 'xy-forever/inbox/opxy-126.tfw').read_bytes()[-1], 0)

    @pytest.mark.gate  # full-size image upload and verified read-back
    @pytest.mark.uses('host/sim/')
    @unittest.skipUnless(sim.STOCK_OS.is_file(), 'no private stock OS')
    def test_restore_verified_os_backup_independently(self):
        self.sim.settle()
        stock = sim.STOCK_OS.read_bytes()
        lines = []
        recovery.run(self.dev, stock, out=lines.append, detail=lines.append)
        self.assertEqual((self.root / 'xy-forever/recovery/os.ldr').read_bytes(), stock)
        self.assertIn('OS 1.2.1: verified. Factory files: incomplete.', lines)

    @pytest.mark.sim
    def test_overlay_keeps_saved_factory_set(self):
        root = self.root / 'xy-forever'
        saved = root / 'content-official'
        saved.mkdir(exist_ok=True)
        (saved / 'content.sha256').write_bytes(S.list_text({'a': b'base'}))
        overlay = root / 'firmware/user-overlay'
        overlay.mkdir()
        (overlay / 'files.sha256').write_bytes(S.list_text({'content/b': b'overlay'}))
        with S.Session(self.dev) as session:
            self.assertIn(hashlib.sha256(b'base').hexdigest(), session.references())

    @pytest.mark.sim
    def test_idle_menu_frees_unreferenced_blobs(self):
        # While the menu sits idle (no host request, no job) the idle collector frees blobs nothing refers to:
        # the menu's own page_busy polls must not stop it, only work that needs storage does.
        orphans = [hashlib.sha256(b'orphan %d' % i).hexdigest() for i in range(3)]
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(exist_ok=True)
        for i, sha in enumerate(orphans):
            (blobs / sha).write_bytes(b'orphan %d' % i)
        self.sim.control('cut')  # the device boots again with them in place, then idles at the menu
        self.reconnect()
        self.dev.t.close()  # no host session: the menu is idle
        until = time.monotonic() + 10
        while any((blobs / sha).exists() for sha in orphans):
            self.assertLess(time.monotonic(), until, [sha for sha in orphans if (blobs / sha).exists()])
            self.sim.advance(1000)

    def track_reads(self):
        """Observe the first request for each read, whether the host collects the bytes or hashes them."""
        reads, call = [], self.dev.call

        def track(kind, payload=b'', **kwargs):
            if kind in (P.READ_FILE, P.ids.READ_STREAM):
                reads.append(payload.partition(b'\0')[0].decode())
            return call(kind, payload, **kwargs)

        self.dev.call = track
        return reads

    @pytest.mark.sim
    def test_factory_retention_keeps_and_adds_blobs_whatever_is_live(self):
        """A firmware switch reads blobs alone: one that matches a live file stays, a missing one is stored."""
        sources = {'factory.bin': b'factory bytes', 'live-only.bin': b'live bytes', 'absent.bin': b'cached'}
        references = xyf_entry.read_files_sha256(S.list_text(sources))
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(exist_ok=True)
        (self.root / 'content').mkdir(exist_ok=True)
        for sha, rel in references:
            if rel != 'live-only.bin':
                (blobs / sha).write_bytes(sources[rel])
            if rel != 'absent.bin':
                (self.root / 'content' / rel).write_bytes(sources[rel])

        reads = self.track_reads()
        with S.Session(self.dev) as session:
            session.retain(references, factory=True)
        self.assertFalse(any(path.startswith(S.BLOBS + '/') for path in reads), reads)
        for sha, rel in references:
            self.assertEqual((blobs / sha).read_bytes(), sources[rel])
            if rel != 'absent.bin':
                self.assertEqual((self.root / 'content' / rel).read_bytes(), sources[rel])

    @pytest.mark.sim  # the device's file.hash replaces the host's read-backs
    def test_a_damaged_stored_file_is_caught(self):
        """A stored file changed or cut short after its write (file.write_end checked it) is caught by the next check,
        hashed on the device (file.hash). publish checks the whole staging before its rename (nothing published); write
        checks each file. Undamaged, no staged file is read back."""
        root, target = self.root, S.LIBRARY + '/package-damaged'
        files = package('damaged', {'display/a.svg': b'a'})
        reads = self.track_reads()

        def damage(path, how):
            stored = root / path[len('/yaffs2/') :]
            body = stored.read_bytes()
            stored.write_bytes(body[:-1] if how == 'truncate' else body[:7] + bytes([body[7] ^ 1]) + body[8:])

        class Damage(S.Session):
            how = None

            def put(self, path, data):
                super().put(path, data)
                if self.how and path.endswith('/os.ldr'):
                    damage(path, self.how)

        for how in ('flip', 'truncate'):
            with self.subTest(how=how):
                reads.clear()
                with self.assertRaisesRegex(S.StoreError, 'staged package changed: os.ldr'):
                    with Damage(self.dev) as session:
                        session.how = how
                        session.publish(target, files)
                self.assertFalse((root / 'xy-forever/firmware/package-damaged').exists())
                self.assertFalse(any('/pkg-v1-' in path for path in reads))
                with self.assertRaisesRegex(S.StoreError, 'read-back SHA-256 differs'):
                    with Damage(self.dev) as session:
                        session.how = how
                        session.write(S.TMP + '/damaged/os.ldr', files['os.ldr'])
        reads.clear()
        with Damage(self.dev) as session:
            session.publish(target, files)
        stored = root / 'xy-forever/firmware/package-damaged'
        self.assertEqual({rel: (stored / rel).read_bytes() for rel in files}, files)
        self.assertFalse(any('/pkg-v1-' in path for path in reads))
        with S.Session(self.dev) as session:
            session.remove(target)

    @pytest.mark.sweep  # parked: a serial chain of simulator restarts, the run's critical path
    def test_cut_between_every_add_remove_and_gc_step(self):
        target = S.LIBRARY + '/package-cut'
        kept = S.LIBRARY + '/package-kept'
        shared = {'display/shared.svg': b'shared'}
        old_sources = dict(shared, **{'display/old.svg': b'old'})
        new_sources = dict(shared, **{'display/new.svg': b'new'})
        old, new, other = package('old', old_sources), package('new', new_sources), package('kept', shared)
        state = (self.root / 'xy-forever/state-a.json').read_bytes()

        def prepare():
            with S.Session(self.dev) as session:
                for name, body, sources in ((target, old, old_sources), (kept, other, shared)):
                    session.retain(xyf_entry.read_files_sha256(body['content.sha256']), sources)
                    session.publish(name, body)
                session.collect()

        def run(stop=None, remove=False):
            with CountSession(self.dev) as session:
                session.stop = stop
                session.simulator = self.sim
                if remove:
                    session.remove(target)
                else:
                    session.retain(xyf_entry.read_files_sha256(new['content.sha256']), new_sources)
                    session.publish(target, new)
                session.collect()
                return session.steps

        for remove in (False, True):
            prepare()
            steps = run(remove=remove)
            self.assertGreater(steps, 3)
            for boundary in range(1, steps + 1):
                with self.subTest(remove=remove, boundary=boundary):
                    prepare()
                    with self.assertRaises(Cut):
                        run(boundary, remove)
                    self.reconnect()
                    entry = self.root / 'xy-forever/firmware/package-cut'
                    if entry.exists():
                        actual = {
                            p.relative_to(entry).as_posix(): p.read_bytes() for p in entry.rglob('*') if p.is_file()
                        }
                        self.assertIn(actual, (old, new))
                    self.assertEqual(
                        (self.root / 'xy-forever/blobs' / hashlib.sha256(b'shared').hexdigest()).read_bytes(), b'shared'
                    )
                    self.assertEqual((self.root / 'xy-forever/state-a.json').read_bytes(), state)
                    with S.Session(self.dev) as session:
                        session.collect()
                    until = time.monotonic() + 10
                    while list((self.root / 'xy-forever/tmp').glob('pkg-v1-*')):
                        self.assertLess(time.monotonic(), until)
                        self.sim.advance(20)
