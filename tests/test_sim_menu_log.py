"""In the simulator: the menu's log (#356; target/xyf_menu_log.hpp). Its lines are readable live (diag.menu_log)
from the boot's start; at a quiet moment the menu writes them to /yaffs2/xy-forever/log/menu.txt; a restart writes
them first and the next boot numbers on; a power cut while it writes, or a file only left as its .part, loses nothing
already written. The wrap and the file's size bound: tests/native/menu_log_test.cpp. Needs clang++ and the private
stock 1.2.1 images (skipped without them). No device access."""

import shutil
import struct
import unittest
from pathlib import Path

import pytest
import test_simulator as T

from xy_forever import menu_log
from xy_forever import usb_proto as P

LOG = Path('xy-forever/log/menu.txt')
PART = Path('xy-forever/log/menu.txt.part')


@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class MenuLog(unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    setUp, tearDown, connect, wait, write = (
        T.SimulatorTest.setUp,
        T.SimulatorTest.tearDown,
        T.SimulatorTest.connect,
        T.SimulatorTest.wait,
        T.SimulatorTest.write,
    )

    def stored(self):
        path = self.dir / 'yaffs2' / LOG
        return path.read_text() if path.exists() else ''

    def durable(self, dev, boot=None):
        """Until this boot's lines are all in the file (the menu's quiet write): the live lines."""
        for _ in range(100):  # each question a command: the write waits for 300 ms without one
            code, got, _, end, durable, _ = dev.menu_log(0)
            self.assertEqual(code, 0)
            if got and durable == end and (boot is None or got == boot):
                return menu_log.live(dev)[3]
            self.sim.advance(500)
        self.fail('the menu log was never written: %s' % (dev.menu_log(0),))

    def reboot_to_menu(self, dev):
        boots = self.sim.status()['b_boots']
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        self.wait(lambda s: s['b_boots'] > boots and s['listening'], 'B back home')
        return self.connect(startup_ready=True)

    @pytest.mark.sim
    def test_live_then_kept_over_a_restart(self):
        """Kept: the boot's lines live at once, in the file once quiet, and a restart writes its own line first."""
        dev = self.connect(startup_ready=True)
        code, _, _, lines = menu_log.live(dev)
        self.assertEqual(code, 0)
        self.assertRegex(lines[0], r'^b\? [0-9.]+ start: XY Forever \| v[0-9]+\.[0-9]+\.[0-9]+$')
        self.assertEqual(self.write(dev, b'logged', '/yaffs2/xy-forever/log/x.txt')[0], 0)
        lines = self.durable(dev)
        first = lines[0].split()[0]  # b<N>: the seed has no log: boot 1
        self.assertEqual(first, 'b1')
        self.assertTrue(any('Library file written and verified.' in line for line in lines), lines)
        self.assertEqual(self.stored().splitlines(), lines)  # the file: the same lines
        dev = self.reboot_to_menu(dev)
        kept = self.stored()
        self.assertIn('b1 ', kept)
        self.assertRegex(kept, r'b1 [0-9.]+ restart: device\.reboot \| to the menu\n$')  # written before the restart
        lines = self.durable(dev, boot=2)
        self.assertTrue(any('boot: the menu: | a restart into the menu' in line for line in lines), lines)
        self.assertTrue(self.stored().startswith(kept))  # earlier boots' lines first, whole

    @pytest.mark.sim
    def test_power_cut_while_writing_and_a_part_left(self):
        """Kept: a cut in the menu log's write leaves the file as it was; a file left only as its .part is read."""
        dev = self.connect(startup_ready=True)
        before = '\n'.join(self.durable(dev)) + '\n'
        self.sim.set('cut_after', 2)  # the restart's write: mkdir, the .part created
        boots = self.sim.status()['power_ons']
        try:
            dev.call(P.REBOOT, struct.pack('<I', 2))
        except OSError, TimeoutError:
            pass
        self.wait(lambda s: s['cuts'] == 1 and s['power_ons'] > boots and s['listening'], 'the cut and power-on')
        self.assertEqual(self.stored(), before)  # untouched
        dev = self.connect(startup_ready=True)
        self.durable(dev, boot=2)
        self.assertTrue(self.stored().startswith(before))
        # As a cut between the unlink and the rename: only the .part (whole) is left; the next boot reads it.
        root = self.dir / 'yaffs2'
        kept = self.stored()
        shutil.move(root / LOG, root / PART)
        ons = self.sim.status()['power_ons']
        self.sim.control('cut')
        self.wait(lambda s: s['power_ons'] > ons and s['listening'], 'the power-on')
        dev = self.connect(startup_ready=True)
        self.durable(dev, boot=3)
        self.assertTrue(self.stored().startswith(kept))


if __name__ == '__main__':
    unittest.main()
