"""The busy rule in the simulator: in each busy state the menu can be in, one request of every type (busy_probe)."""

import hashlib
import os
import struct
import tempfile
import time
import unittest
from pathlib import Path

import busy_probe as B
import pytest
import test_sim_pack_import as I
from test_sim_device_uninstall import UninstallBase

from xy_forever import bounds, device_jobs, menu_log
from xy_forever import usb_proto_ids as ids
from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host as host

UNAVAILABLE = sim.available() or (None if sim.STOCK_OS.is_file() else 'private stock 1.2.1 os.ldr absent')
DUMP = os.environ.get('XYF_BUSY_DUMP')  # a folder: each test writes its probe's answers there (the PR's table)


def dump(state, statuses):
    if DUMP:
        Path(DUMP, state + '.txt').write_text(
            ''.join('%s\t%s\n' % (name, B.status_name(code)) for name, code in statuses.items())
        )


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class FileStates(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-busy-')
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
        self.addCleanup(self.sim.stop)
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.addCleanup(self.dev.t.close)
        self.assertEqual(self.dev.hello()[0], 0)
        self.sim.wait_storage(self.dev)

    def held(self):
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)

    def test_idle(self):
        self.held()
        statuses = B.probe(self.sim, self.dev)
        dump('idle', statuses)
        self.assertEqual(B.refused(statuses), set())

    def test_file_hash(self):
        path = '/yaffs2/xy-forever/tmp/hash/big.bin'
        local = self.dir / 'yaffs2' / path[len('/yaffs2/') :]
        local.parent.mkdir(parents=True, exist_ok=True)
        local.write_bytes(bytes(range(256)) * 4096)  # 1 MiB: 128 reads, each 50 ms late on A
        self.sim.set('a_slow_ms', 50)
        self.held()
        self.dev.seq += 1
        hashed = self.dev.seq
        self.dev.t.write(host.P.encode(ids.HASH_FILE, hashed, path.encode() + b'\0'))
        statuses = B.probe(self.sim, self.dev)
        dump('hash', statuses)
        self.assertEqual(B.refused(statuses), B.expected(self.dev))

    def test_package_window(self):
        token = hashlib.sha256(b'busy').digest()
        self.assertEqual(self.dev.call(ids.PACKAGE_SESSION, struct.pack('<II', 1, 0) + token)[0], 0)
        self.held()
        statuses = B.probe(self.sim, self.dev)
        dump('package', statuses)
        self.assertEqual(B.refused(statuses), B.expected(self.dev, package=True, takes_later=True))


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class PlanStates(I.PackSetup):
    def test_a_saved_change_written(self):
        """A pack change saved: its write at the quiet moment is a job (the record)."""
        self.sim.set('a_slow_ms', 50)
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.assertEqual(self.held(lambda: self.change('enable', 'test.tfw')), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while (f := self.held(lambda: device_jobs.job_status(self.dev)))[0] or f[1]['phase'] >= 8:
            self.assertLess(time.monotonic(), deadline, f)
            self.sim.advance(50)
        statuses = B.probe(self.sim, self.dev)
        dump('job', statuses)
        self.assertEqual(B.refused(statuses), B.expected(self.dev, takes_later=True))

    def test_a_boot(self):
        """menu.converge mode 1: the boot's plan runs (the clock held), then the OS."""
        found = {}
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.boot(during=lambda: found.update(B.probe(self.sim, self.dev)))
        dump('booting', found)
        self.assertEqual(B.refused(found, ids.S_BOOTING), B.expected(self.dev))
        self.assertEqual(B.refused(found), set())


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Uninstalling(UninstallBase):
    @pytest.mark.gate  # full stock setup and recovery verification before the uninstall probe
    @pytest.mark.uses('host/sim/')
    def test_uninstall(self):
        self.sim.set('a_slow_ms', 50)
        self.sim.set('hold_clock', 1)  # (tearDown stops the simulator)
        I.PackSetup.held(self, self.start_job)
        statuses = B.probe(self.sim, self.dev)
        dump('uninstall', statuses)
        self.assertEqual(B.refused(statuses), B.expected(self.dev))


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class ContentPageStates(I.PackSetup):
    """The menu reads the packs on its own (home's background reading): the inbox's test.tfw is a copy of the pack
    already in content/dlc, so after its peek the menu writes its facts (inbox-packs.json: A's write window opened,
    left out) and removes it as a duplicate (the unlink, left out). A's first change in each waits in A's read-write
    mount (rw_mount_ms, held), as a large file's removal does on the device: a host's file request meanwhile answers
    busy, never link (it would wait for A's answer past the claim's bound). config.get answers busy too, and config.set
    (saved later) is taken without asking A."""

    def seeded(self):
        live = self.root / 'content/dlc/fixture'
        (live / 'samples').mkdir(parents=True)
        (live / 'manifest.json').write_bytes(b'{"folder":"fixture"}')
        (live / 'samples/hand.wav').write_bytes(I.SAMPLE)

    def until(self, done, step=50):
        deadline = time.monotonic() + bounds.WAIT_S
        while not done():
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(step)

    def mounts(self):
        return self.sim.log.read_text(errors='replace').count('the read-write mount takes')

    def test_the_content_pages_change_on_a(self):
        tfw = self.inbox / 'test.tfw'
        read = b'/yaffs2/xy-forever/inbox/test.tfw\0' + struct.pack('<II', 0, 16)
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        # Held, each request goes through self.held: the menu may be in a wait on device time when it comes.
        self.until(lambda: any('content: read' in x for x in self.held(lambda: menu_log.live(self.dev))[3]))
        code, fields = self.held(lambda: packs.saved(self.dev))
        self.assertEqual(code, ids.S_OK)
        kept = packs.save_request(fields, fields['on'] or [], fields['deleted'])  # the inputs as they are
        for left in ('its facts written', 'the duplicate removed'):
            seen = self.mounts()
            self.sim.set('rw_mount_ms', 600000)
            self.until(lambda: self.mounts() > seen)
            self.assertTrue(tfw.exists(), left)
            self.assertEqual(B.answer(self.sim, self.dev, ids.READ_FILE, read), ids.S_BUSY, left)
            self.assertEqual(B.answer(self.sim, self.dev, ids.CONFIG_GET, struct.pack('<I', 2)), ids.S_BUSY, left)
            if left == 'the duplicate removed':  # (last: its own write follows, a mount of its own)
                self.assertEqual(B.answer(self.sim, self.dev, ids.CONFIG_SET, kept), ids.S_OK, left)
            self.sim.set('rw_mount_ms', 0)
            self.sim.advance(1)  # A sees it before the next round sets it again, else this mount never ends
        self.until(lambda: not tfw.exists())
