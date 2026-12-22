"""In the simulator: the menu's log (target/records/menu_log.hpp). Its lines are readable live (diag.menu_log)
from the boot's start; at the start and at a quiet moment the menu writes them to /yaffs2/xy-forever/log/menu.txt;
a restart into the menu carries them in RAM and the next boot numbers on; a power cut while it writes, or a file only
left as its .part, loses nothing already written. The wrap and the file's size bound: tests/native/menu_log_test.cpp. Needs clang++ and the private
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

    @pytest.mark.sim
    def test_live_then_kept_over_a_restart(self):
        """Kept: the boot's lines live at once and in the file before storage.space says ready (its first write);
        later lines once quiet; a restart into the menu writes nothing, its line carried in RAM to the next boot."""
        dev = self.connect(startup_ready=True)
        self.assertTrue(self.stored().startswith('b1 '))  # the seed has no log: boot 1, written at the start
        code, _, _, lines = menu_log.live(dev)
        self.assertEqual(code, 0)
        self.assertRegex(lines[0], r'^b1 [0-9.]+ start: XY Forever \| v[0-9]+\.[0-9]+\.[0-9]+$')
        self.assertEqual(self.write(dev, b'logged', '/yaffs2/xy-forever/log/x.txt')[0], 0)
        lines = self.durable(dev)
        self.assertTrue(any('Library file written and verified.' in line for line in lines), lines)
        self.assertEqual(self.stored().splitlines(), lines)  # the file: the same lines
        boots = self.sim.status()['b_boots']
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        self.wait(lambda s: s['b_boots'] > boots and s['listening'], 'B back home')
        dev = self.connect(startup_ready=True)
        kept = self.stored()
        self.assertTrue(kept.startswith('\n'.join(lines) + '\n'))  # earlier lines first, whole
        self.assertRegex(
            kept,
            r'\nb1 [0-9.]+ restart: device\.reboot \| to the menu\nb1 [0-9.]+ Restarting\.\.\.\nb2 [0-9.]+ start: XY',
        )
        self.assertIn(' boot: the menu: | a restart into the menu (reboot marker 0x', kept)
        self.assertIn(' log: this is boot | 2 | (the last boot', kept)

    @pytest.mark.sim
    def test_power_cut_while_writing_and_a_part_left(self):
        """Kept: a cut in the menu log's write leaves the file as it was; a file left only as its .part is read."""
        dev = self.connect(startup_ready=True)
        status = self.sim.status()['storage_ops']
        self.assertEqual(self.write(dev, b'one', '/yaffs2/xy-forever/log/x.txt')[0], 0)
        write_ops = self.sim.status()['storage_ops'] - status
        before = '\n'.join(self.durable(dev)) + '\n'
        self.sim.advance(31000)  # past the repeat window: the same write's lines are new again
        self.sim.set('cut_after', write_ops + 2)  # the same write, then the log's: mkdir, the .part created
        ons = self.sim.status()['power_ons']
        self.assertEqual(self.write(dev, b'two', '/yaffs2/xy-forever/log/x.txt')[0], 0)
        for _ in range(100):  # the log's quiet write, cut
            if self.sim.status()['cuts']:
                break
            self.sim.advance(500)
        self.wait(lambda s: s['cuts'] == 1 and s['power_ons'] > ons and s['listening'], 'the cut and power-on')
        self.connect(startup_ready=True)
        kept = self.stored()
        self.assertTrue(
            kept.startswith(before), kept
        )  # the cut write left the file as it was: the next boot's after it
        self.assertEqual(kept.count('Library file written'), 1)  # the cut boot's later lines: lost with its RAM
        self.assertIn('\nb2 ', kept)
        # As a cut between the unlink and the rename: only the .part (whole) is left; the next boot reads it.
        root = self.dir / 'yaffs2'
        kept = self.stored()
        shutil.move(root / LOG, root / PART)
        ons = self.sim.status()['power_ons']
        self.sim.control('cut')
        self.wait(lambda s: s['power_ons'] > ons and s['listening'], 'the power-on')
        self.connect(startup_ready=True)
        self.assertTrue(self.stored().startswith(kept))
        self.assertIn('\nb3 ', self.stored())

    @pytest.mark.sim
    def test_a_part_alone_survives_a_cut_in_the_next_write(self):
        """Only the .part is left (a cut after the old file went): the next start's first write, cut at each of its
        storage operations, never leaves less than that log."""
        self.connect(startup_ready=True)
        root = self.dir / 'yaffs2'
        kept = self.stored()
        for after in range(1, 7):
            with self.subTest(after=after):
                for path in (LOG, PART):
                    (root / path).unlink(missing_ok=True)
                (root / PART).write_text(kept)
                s = self.sim.status()
                self.sim.set('cut_after', after)
                self.sim.control('cut')
                self.wait(
                    lambda n, s=s: n['power_ons'] >= s['power_ons'] + 2 and n['listening'], 'the cut write, a start'
                )
                self.connect(startup_ready=True)
                self.assertTrue(self.stored().startswith(kept), self.stored()[:200])


if __name__ == '__main__':
    unittest.main()
