"""In the simulator: the idle menu collects /yaffs2's garbage blocks (target/menu/usb_menu_collect.cpp): when it starts,
stops, gives way and ends. The simulator's storage is a folder, not yaffs: what a collection does to the volume, and a
power cut inside one, are the stock code's (docs/hardware/storage-server.md). Needs clang++ and the private stock 1.2.1
images (skipped without them). No device access."""

import struct
import unittest

import pytest
import test_simulator as T
from sim_base import tree

from xy_forever import usb_proto as P

QUIET_MS = 8000


@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class IdleCollect(unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    setUp, tearDown, connect, write = (
        T.SimulatorTest.setUp,
        T.SimulatorTest.tearDown,
        T.SimulatorTest.connect,
        T.SimulatorTest.write,
    )

    def quiet(self, blocks):
        """The menu started with blocks to collect (counted at a mount), its start's own writes over."""
        dev = self.connect(startup_ready=True)
        self.sim.set('garbage', blocks)
        boots = self.sim.status()['b_boots']
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        self.wait(lambda s: s['b_boots'] > boots and s['listening'], 'the menu')
        dev = self.connect(startup_ready=True)
        self.sim.advance(QUIET_MS // 2)
        self.assertEqual((self.sim.status()['collected'], self.sim.status()['rw_open']), (0, 0))
        return dev

    def wait(self, ready, what, step=100, limit=600):
        for _ in range(limit):
            status = self.sim.status()
            if ready(status):
                return status
            self.sim.advance(step)
        self.fail('%s: %s' % (what, self.sim.status()))

    def kept(self):
        """Every file but the menu's own log."""
        return {k: v for k, v in tree(self.dir / 'yaffs2').items() if '/log/' not in k}

    @pytest.mark.sim
    def test_one_burst_then_rest(self):
        """A big delete's blocks go in one window, which closes at once; then nothing more, however long it is idle,
        and not for a few blocks."""
        dev = self.quiet(300)
        files = self.kept()
        opened = self.wait(lambda s: s['collected'], 'collecting')['rw_mounts']
        s = self.wait(lambda s: s['garbage'] == 0 and not s['rw_open'], 'collected')
        self.assertEqual(s['rw_mounts'], opened)
        self.sim.advance(60000)
        s = self.sim.status()
        self.assertEqual((s['collected'], s['a']), (300, 'running'))
        self.assertEqual(self.kept(), files)
        self.sim.set('garbage', 100)
        self.assertEqual(self.write(dev, b'y', '/yaffs2/xy-forever/log/x.txt')[0], 0)
        self.sim.advance(4 * QUIET_MS)
        self.assertEqual(self.sim.status()['collected'], 300)

    @pytest.mark.sim
    def test_gives_way(self):
        """A request or a key ends the burst; it goes on once the menu is quiet again. A restart in the middle closes
        the window first."""
        dev = self.quiet(700)
        for act in (
            lambda: self.assertEqual(self.write(dev, b'z', '/yaffs2/xy-forever/log/x.txt')[0], 0),
            lambda: self.assertEqual(dev.call(P.KEY, struct.pack('<II', 1, 1))[0], 0),
        ):
            at = self.sim.status()['collected']
            self.wait(lambda s, at=at: s['collected'] > at + 20, 'collecting')
            act()
            stopped = self.sim.status()['collected']
            self.sim.advance(QUIET_MS // 2)
            self.assertLessEqual(self.sim.status()['collected'], stopped + 1)
        at = self.sim.status()['collected']
        self.wait(lambda s: s['collected'] > at + 20, 'collecting again')
        s = self.sim.status()
        self.assertTrue(s['rw_open'])
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        s = self.wait(lambda now: now['b_boots'] > s['b_boots'] and now['listening'], 'back in the menu')
        self.assertEqual(s['unclean_mounts'], 0)
        self.connect(startup_ready=True)

    @pytest.mark.sim
    def test_failure_ends_it(self):
        """A window that does not open ends it for this boot; files still work."""
        dev = self.quiet(300)
        self.sim.set('fail_mount', 1)  # the next mount: the collection's read-write one
        self.sim.advance(6 * QUIET_MS)
        self.assertEqual(self.sim.status()['collected'], 0)
        self.assertEqual(self.write(dev, b'w', '/yaffs2/xy-forever/log/x.txt')[0], 0)
        self.sim.advance(4 * QUIET_MS)
        self.assertEqual(self.sim.status()['collected'], 0)

    @pytest.mark.sim
    def test_power_cut(self):
        """The power cut in the first, a middle and the last collection: every file as before, and the menu starts."""
        for at in (1, 150, 300):
            with self.subTest(at=at):
                self.quiet(300)
                files = self.kept()
                cuts = self.sim.status()['cuts']
                self.sim.set('cut_after', at)
                self.wait(lambda s, cuts=cuts: s['cuts'] == cuts + 1 and s['listening'], 'the cut')
                self.assertEqual(self.kept(), files)
                self.tearDown()
                self.setUp()


if __name__ == '__main__':
    unittest.main()
