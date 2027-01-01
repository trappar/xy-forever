"""The version just installed starts without a restart (target/boot/hand_over.hpp): in the simulator, which starts a
processor again with its memory as it was where the OP-XY's stub loads the image. What the stub, the loader and the caches
do is the device test's (scripts/device/start_without_restart.py)."""

import hashlib
import re
import struct
import unittest

import pytest
import test_simulator as support
from sim_base import OTP
from test_ldr import image
from test_simulator import P, sim

ENTRY, MODULE = 0x11A00000, 0x8AB00000
IMAGE = 10
# hand_over.hpp: the Fault, the Reason the log gives for the restart, the starts without one before it. A's reasons between
# these (the partition, its header, the key, the CRC) leave its check as the image's level does; the device test forces
# each.
FALLBACKS = (
    (1, 3, 0),  # before anything stopped: A's unmount, heap, user area; B's heap
    (2, 2, 0),
    (7, 11, 0),
    (10, 2, 0),
    (8, 13, 0),  # USB had stopped: A refuses, A is silent, the image B received, B's copy of it
    (9, 13, 0),
    (11, 13, 0),
    (12, 13, 0),
    (13, 14, 1),  # the new version, once: USB's timer, storage
    (14, 16, 1),
)


def version(name, level=1):
    """XY Forever's image shape (docs/architecture/boot/hand-over.md): its jump, then the module with its descriptor."""
    descriptor = struct.pack('<7I', 0x584C4348, 1, 0, level, 0, 0, 0)
    module = (bytes(64) + descriptor + name.encode()).ljust(0x4000, b'\0')
    return image([(4, ENTRY, 8, 0, bytes(8)), (4, MODULE, len(module), 0, module)], entry=ENTRY)


@unittest.skipIf(sim.available() or not sim.STOCK_OS.is_file(), 'simulator fixtures unavailable')
class StartWithoutRestart(unittest.TestCase):
    setUpClass = classmethod(support.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(support.SimulatorTest.tearDownClass.__func__)

    def setUp(self):
        support.SimulatorTest.setUp(self, otp=OTP)
        self.seen = 0

    tearDown = support.SimulatorTest.tearDown
    connect = support.SimulatorTest.connect
    restarted = support.SimulatorTest.restarted

    def wait(self, predicate, what='simulator state'):
        """SimulatorTest's, looking less often: a refused start takes seconds of device time."""
        return self.sim.until(lambda: [s for s in (self.sim.status(),) if predicate(s)], what, most=100)[0]

    def log(self):
        """The log's lines since the last call."""
        text = (self.dir / 'log.txt').read_text(errors='replace')
        text, self.seen = text[self.seen :], len(text)
        return text

    def update(self, data, fault=0, starts=1):
        """data installed and the restart asked for, as a host does; the log until the menu is back."""
        self.sim.set('hand_over_fault', fault)
        dev = self.connect(startup_ready=True)
        self.assertEqual(dev.stage(data), 0)
        self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (0, len(data)))
        boots = self.sim.status()['b_boots']
        self.log()
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        dev.t.close()
        if starts:
            self.restarted(boots + starts - 1)
        return self.log()

    def handed(self, log):
        self.assertEqual((log.count('cold entry (hand-over)'), log.count('stock reset')), (2, 0), log)
        self.assertIn('menu: line: XY Forever installed.', log)
        # Device time for the new link, independent of the host's polling and the image transfer before entry.
        entered, listening = [
            float(t) for t in re.findall(r'sim B .*? d +([0-9.]+)\] (?:cold entry \(hand-over\)|USB on:)', log)
        ]
        self.assertLess(listening - entered, 0.2, log)

    def fell_back(self, data, reason, fault=0, handed=0):
        """One restart, as before; the log says why, and storage is the user's again."""
        log = self.update(data, fault, 1 + handed)
        self.assertEqual(log.count('cold entry (hand-over)'), 2 * handed, log)
        self.assertEqual((log.count('stock reset'), log.count('cold entry (reset)')), (2, 2), log)
        self.assertIn('hand-over: refused, reason %d\n' % reason, log)
        self.assertIn('menu: line: XY Forever installed.', log)
        self.assertEqual(self.sim.status()['partition'], 0)
        ahead = int(re.search(r"B resets (-?\d+) ms after A's last reset", log).group(1))
        # B's 100 ms after A's answer, less what A takes to send it (boot.hpp answer_out_ms, answer_quiet_ms)
        self.assertTrue(45 <= ahead <= 150, ahead)

    @pytest.mark.sim
    def test_updates(self):
        """Kept: the feature: updates one after another in one power-on, storage whole after each, then a firmware starts.
        Every refusal, on each side, ends in the new version through the restart as ever, as does an image at another
        level (a version from before this). What no restart ends, a processor that stands still in its loader or a link that
        died, ends with a power cycle."""
        listed = lambda: self.connect(startup_ready=True).list_dir('/yaffs2/xy-forever/firmware')
        before = listed()
        for processor in (1, 2):
            with self.subTest(hangs='AB'[processor - 1]):
                self.sim.set('hand_over_halt', processor)
                self.update(version('hangs'), starts=0)
                self.wait(lambda s: s['ab'[processor - 1]] == 'halted', 'the hang')
                boots = self.sim.status()['b_boots']
                self.sim.control('power play')
                self.restarted(boots)
        for at in (3, 4):  # the link dies at GO, or after the release: no restart of B alone, which would hang it
            with self.subTest(link_dies=at):
                self.sim.set('hand_over_halt', at)
                self.update(version('link'), starts=0)
                self.wait(lambda s: s['b'] == 'halted', 'the message')
                log = self.log()
                self.assertIn("screen: can't start | Internal link lost. | Turn the OP-XY off and on.", log)
                self.assertNotIn('board: B resets', log)
                for name in ('hand_over_halt', 'a_silent'):
                    self.sim.set(name, 0)
                boots = self.sim.status()['b_boots']
                self.sim.control('power play')
                self.restarted(boots)
        self.sim.set('hand_over_halt', 0)
        for fault, reason, handed in FALLBACKS:
            with self.subTest(fault=fault):
                self.fell_back(version('fault %d' % fault), reason, fault, handed)
        with self.subTest('A still mounts when the new version restarts'):  # B alone would hang
            self.sim.set('hand_over_fault', 13)
            dev, data = self.connect(startup_ready=True), version('slow')
            self.assertEqual(dev.stage(data), 0)
            self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (0, len(data)))
            boots = self.sim.status()['b_boots']
            self.sim.set('hold_clock', 1)
            self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
            self.sim.until(lambda: self.sim.status()['b_boots'] > boots, 'the new version', most=20)
            self.sim.set('a_slow_ms', 1500)  # more than boot.hpp fetch_wait_ms
            self.sim.set('hold_clock', 0)
            self.restarted(boots + 1)
            self.sim.set('a_slow_ms', 0)
        with self.subTest('another level'):
            self.fell_back(version('older', level=0), IMAGE)
        for name in ('one', 'two'):
            data = version(name)
            self.handed(self.update(data))
            self.assertEqual(self.sim.control('partition')['sha256'], hashlib.sha256(data).hexdigest())
            self.assertEqual(listed(), before)
        dev = self.connect(startup_ready=True)
        self.assertIn('started without a restart', (self.dir / 'yaffs2/xy-forever/log/menu.txt').read_text())
        self.log()
        self.assertEqual(dev.library_boot('opxy-121'), 0)
        self.wait(lambda s: s['a'] == s['b'] == 'os', 'the firmware')
        self.assertNotIn('stock reset', self.log())
