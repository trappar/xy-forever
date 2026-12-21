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

from xy_forever import bounds, device_jobs
from xy_forever import usb_proto_ids as ids
from xyf_dev import sim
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
    def test_uninstall(self):
        self.sim.set('a_slow_ms', 50)
        self.sim.set('hold_clock', 1)  # (tearDown stops the simulator)
        self.start_job()
        statuses = B.probe(self.sim, self.dev)
        dump('uninstall', statuses)
        self.assertEqual(B.refused(statuses), B.expected(self.dev))
