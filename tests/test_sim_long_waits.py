"""In the simulator: a wait on storage longer than 500 ms gets a line in the menu's log with its code, once it has ended;
the log's own writes get none. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device
access."""

import re
import unittest

import pytest
import test_simulator as T

from xy_forever import menu_log


@pytest.mark.sim
@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class LongWaits(T.Driver, unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    setUp, tearDown = T.SimulatorTest.setUp, T.SimulatorTest.tearDown
    connect, wait = T.SimulatorTest.connect, T.SimulatorTest.wait

    def waits(self, dev):
        text = '\n'.join(menu_log.live(dev)[3])
        return [(code, int(ms)) for code, ms in re.findall(r'wait: (W\d+) took (\d+) ms', text)]

    def test_a_long_wait_is_logged_and_the_logs_own_are_not(self):
        dev = self.connect(startup_ready=True)
        self.sim.advance(15000)
        self.assertEqual(self.waits(dev), [])
        self.sim.set('a_slow_ms', 700)
        dev.list_dir('/yaffs2/xy-forever')
        self.sim.set('a_slow_ms', 0)
        said = self.waits(dev)
        self.assertTrue(said)
        self.assertTrue(all(code.startswith('W') and 500 < ms < 2000 for code, ms in said), said)
        self.sim.set('a_slow_ms', 700)  # the log is written now, each request slow: no line of it, so no next write
        self.sim.advance(60000)
        self.assertEqual(self.waits(dev), said)
        self.assertEqual(menu_log.live(dev)[1], menu_log.live(dev)[2])
