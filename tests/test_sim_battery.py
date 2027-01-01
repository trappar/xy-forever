"""In the simulator: the battery (battery.get, protocol 1.57), the side LED's colour and the menu's warning while the
OP-XY powers the computer, as its PSoC answers (control battery). Needs clang++ and the private stock 1.2.1 images
(skipped without them). No device access."""

import hashlib
import struct
import unittest
import zlib

import pytest
import test_simulator as T

from xy_forever import usb_proto as P
from xyf_dev import sim

ORANGE, GREEN, RED = 0x965300, 0x00C800, 0xC80000
WARNING = 'The OP-XY is charging your computer: replug USB.'


@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class BatteryTest(T.Driver, unittest.TestCase):
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    tearDown = T.SimulatorTest.tearDown
    connect, wait, file = T.SimulatorTest.connect, T.SimulatorTest.wait, T.SimulatorTest.file

    def setUp(self):
        saver = {} if 'direction' in self._testMethodName else {'saver': 'off'}  # minutes without a screen saver drawn
        T.SimulatorTest.setUp(self, settings=sim.settings_text(confirm=False, **saver))

    def battery(self, dev):
        """(known, percent, mA, supplies, limit mA)"""
        code, body = dev.call(P.ids.BATTERY_GET, struct.pack('<I', 1))
        self.assertEqual((code, len(body)), (0, 36))
        version, known, percent, ma, _, _, supplies, limit, _ = struct.unpack('<3IiIi3I', body)
        self.assertEqual(version, 1)
        return known, percent, ma, supplies, limit

    def log(self):
        return (self.dir / 'log.txt').read_text(errors='replace')

    def told(self, *state):
        """The PSoC reports state and that USB changed; the menu has read it."""
        self.assertTrue(self.sim.control(' '.join(map(str, ('battery', *state)))).get('ok'))
        self.sim.advance(600)

    @pytest.mark.sim
    def test_states_led_and_warning(self):
        dev = self.connect(startup_ready=True)
        self.assertEqual(self.battery(dev), (1, 82, 640, 0, 1200))
        self.assertEqual(self.sim.status()['led'], ORANGE)
        self.assertNotIn(WARNING, self.log())
        for state, reply, led in (
            ((95, 200), (1, 95, 200, 0, 1200), GREEN),
            ((12, -300), (1, 12, -300, 0, 1200), RED),
            ((61, -970, 1), (1, 61, -970, 1, 0), GREEN),  # the direction has no colour
        ):
            self.told(*state)
            self.assertEqual(self.battery(dev), reply)
            self.assertEqual(self.sim.status()['led'], led)
        self.assertNotIn(WARNING, self.log())  # the port may still change its role
        self.sim.advance(3000)
        self.assertIn('menu: battery: 4 of 6: ' + WARNING, self.log())
        self.assertIn('menu: battery: 5 of 6 charging', self.log())  # the start's 82 %
        self.assertIn('menu: battery: 1 of 6 low', self.log())
        self.told('none')  # no answer: the last reading stands for 3 minutes, then nothing is said
        self.assertEqual(self.battery(dev)[:2], (1, 61))
        dev.t.close()
        self.sim.advance(180000)
        dev = self.connect()
        self.assertEqual(self.battery(dev), (0, 0, 0, 0, 0))
        self.assertIn('menu: battery: not known', self.log())
        self.assertEqual(dev.call(P.ids.BATTERY_GET, b'')[0], P.ids.S_BAD_REQUEST)
        self.assertEqual(dev.call(P.ids.BATTERY_GET, struct.pack('<I', 2))[0], P.ids.S_UNSUPPORTED)

    def sent(self):
        """The 0x96 the PSoC got, by how each ended."""
        return [line.split('0x96: ')[1].split(' at ')[0] for line in self.log().splitlines() if 'PSoC: 0x96: ' in line]

    def supplying(self, turns):
        """The OP-XY powers the computer until the turns-th 0x96 (0: for good)."""
        self.assertTrue(self.sim.control('set battery_turns %d' % turns).get('ok'))
        self.told(61, -300, 1)

    def shown(self):
        """The battery's line on screen."""
        return [line for line in self.log().splitlines() if 'menu: battery: ' in line][-1].split('battery: ')[1]

    @pytest.mark.sim
    def test_the_direction_is_corrected(self):
        """At the third try (at the first: below); never: 3 tries, the warning stays, and a replug gives 3 more. Once it
        stays: asked for under the screen saver, the battery's answer comes and the saver stays; read once a minute meanwhile."""
        self.supplying(3)
        self.assertEqual(self.shown(), '4 of 6')
        self.sim.advance(2600)
        self.assertEqual(self.shown(), '4 of 6: ' + WARNING)
        self.sim.advance(45000)
        self.assertEqual(self.sent(), ['supplies', 'supplies', 'takes power'])
        self.assertEqual(self.shown(), '4 of 6 charging')
        self.supplying(0)
        self.sim.advance(45000)
        dev = self.connect()
        self.sim.advance(65000)
        saver = lambda: self.log().split('saver: on at ')
        savers = len(saver())
        for _ in range(3):
            self.assertEqual(self.battery(dev), (1, 61, -300, 1, 0))
            self.sim.advance(25000)
        self.assertEqual(len(saver()), savers)
        self.assertNotIn('busy after', saver()[-1])
        self.assertEqual(dev.call(P.STATUS)[0], 0)  # another request ends it
        self.sim.until(lambda: 'busy after' in saver()[-1], 'the saver ended', 1000)
        self.assertEqual(self.sent()[3:], ['supplies'] * 3)
        self.assertEqual(self.shown(), '4 of 6: ' + WARNING)
        self.assertEqual(self.sim.status()['led'], GREEN)
        self.assertTrue(self.sim.control('unplug').get('ok'))
        self.sim.advance(45000)
        self.assertEqual(self.sent()[6:], ['supplies'] * 3)

    @pytest.mark.sim
    def test_the_direction_waits_for_a_transfer(self):
        """An upload with pauses, then the quiet time; the file arrives whole."""
        dev = self.connect(startup_ready=True)
        self.supplying(1)
        data = bytes(range(256)) * 48
        head = (
            b'/yaffs2/direction.bin\0' + struct.pack('<II', len(data), zlib.crc32(data)) + hashlib.sha256(data).digest()
        )
        self.assertEqual(dev.call(P.ids.WRITE_BEGIN, head, timeout=30.0)[0], 0)
        for at in range(0, len(data), 4096):
            self.sim.advance(4000)
            piece = struct.pack('<I', at) + data[at : at + 4096]
            self.assertEqual(dev.call(P.ids.WRITE_DATA, piece, timeout=30.0)[0], 0)
        self.assertEqual(dev.call(P.ids.WRITE_END, timeout=60.0)[0], 0)
        self.sim.advance(9000)
        self.assertEqual(self.sent(), [])
        self.assertEqual(self.file('/yaffs2/direction.bin'), data)
        self.sim.advance(20000)
        self.assertEqual((self.sent(), self.shown()), (['takes power'], '4 of 6 charging'))
        self.assertEqual(self.sim.status()['rw_open'], 0)

    @pytest.mark.sim
    def test_the_direction_does_not_wait_for_an_open_website(self):
        """Its page in front reads the battery, the saved inputs and the settings for as long as it is open; a tool
        that asks for the status every few seconds is at work."""
        dev = self.connect(startup_ready=True)
        self.supplying(1)
        for _ in range(10):
            self.assertEqual(dev.call(P.STATUS)[0], 0)
            self.sim.advance(3000)
        self.assertEqual(self.sent(), [])
        for _ in range(3):
            self.assertEqual(self.battery(dev)[3], 1)
            self.assertEqual(dev.call(P.ids.CONFIG_GET, struct.pack('<I', 2))[0], 0)
            self.assertEqual(dev.call(P.ids.SETTINGS_GET, struct.pack('<I', 1))[0], 0)
            self.assertEqual(self.sent(), [])
            self.sim.advance(3000)
        self.sim.advance(3000)
        self.assertEqual(self.sent(), ['takes power'])
        self.assertEqual(self.battery(self.connect())[3], 0)
