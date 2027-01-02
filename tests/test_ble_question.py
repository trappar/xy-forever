"""The Bluetooth question after a firmware with a newer version was added: when it opens, what answers it, what follows."""

import struct
import unittest

import pytest
import test_sim_firmware_import as imports
import test_sim_pack_import as packs
from sim_base import add_firmware
from test_ble_staging import IMAGE, IMAGE_101, MEMBER, Page

from xy_forever import device_jobs, transport
from xy_forever.usb_proto import ids

M1, M2, M3, M4, KNOB1 = 6, 7, 8, 9, 10
ASKS = 'OP-XY 1.2.6'
LATER = 'You can install it later under device.'
QUIET = 1200


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
@unittest.skipUnless(IMAGE.is_file() and IMAGE_101.is_file(), 'private Bluetooth applications absent')
class Question(Page, packs.PackSetup):
    """The gate tier, marked on each test to override PackSetup's simulator tier."""

    def setUp(self):
        super().setUp()
        self.chip(1)

    def chip(self, patch):
        self.sim.set('ble_trial', 4)
        self.sim.set('ble_fresh', patch)

    def queue(self, release=6):
        data = (IMAGE if release > 4 else IMAGE_101).read_bytes()
        (self.inbox / 'opxy.tfw').write_bytes(imports.firmware((1, 2, release, 0), extra=[(MEMBER, data)]))
        self.menu_again(startup_ready=True)
        self.sim.advance(3000)

    def bring(self, release=6):
        """Added by a computer while the menu is open."""
        name = f'opxy-12{release}'
        ask = lambda: device_jobs.converge(self.dev, device_jobs.IMPORT, name)
        self.assertEqual(transport.unless_busy(self.dev, ask)[0], ids.S_OK)
        self.sim.until((self.root / f'xy-forever/firmware/{name}/os.ldr').exists, 'the import', most=90)

    def questions(self):
        return [line.strip() for line in self.lines('menu: Bluetooth question: ')]

    def asked(self):
        self.sim.until(self.questions, 'the question', most=60)
        self.assertEqual(self.questions(), [ASKS])
        self.sim.until(lambda: self.lines('menu: Bluetooth: '), 'the look at the chip', most=10)

    def sent(self):
        status = self.sim.control('ble status')
        return status['prepares'], status['chunks']

    def boots(self):
        return [line.strip() for line in self.lines('menu: boots ')]

    @pytest.mark.gate
    def test_it_asks_on_the_page_shown_and_not_now_leads_back(self):
        self.queue()
        self.sim.advance(QUIET)
        self.assertTrue(self.sim.control('knob 1 2 6')['ok'])  # Settings, Home's last row
        self.sim.advance(200)
        self.hardware_key(10)
        self.bring()
        # Busy hands keep it away.
        for _ in range(4):
            self.sim.control('knob 1 2 1')
            self.sim.advance(700)
            self.assertFalse(self.questions())
        self.assertTrue(self.sim.control(f'realkey {M3} 1')['ok'])
        self.sim.advance(3 * QUIET)
        self.assertFalse(self.questions())
        self.assertTrue(self.sim.control(f'realkey {M3} 0')['ok'])
        self.sim.until(self.questions, 'the question', most=10)
        self.hardware_key(M1, 20)  # pressed as it opens: not an answer
        self.assertFalse(self.lines(LATER))
        self.asked()
        self.sim.advance(1500)
        self.assertEqual(len(self.lines('menu: Bluetooth: ')), 1)
        key = lambda number, down: self.dev.call(ids.KEY, struct.pack('<II', number, down))[0]
        self.sim.set('ble_trial', 5)
        for number in M1, M2, M3, M4:  # a computer can't answer
            key(number, 1)
            key(number, 0)
        self.sim.set('ble_trial', 4)
        self.hardware_key(M4, 500)
        self.hardware_key(M3, 500)
        self.assertFalse(self.lines(LATER) or self.boots() or self.lines('menu: hold begins'))
        self.hardware_key(M1)
        self.sim.advance(200)
        self.assertTrue(self.lines(LATER))
        self.assertIn('menu: screen 3 ', self.screen())
        self.sim.advance(4 * QUIET)
        self.assertEqual(self.questions(), [ASKS])  # once
        self.assertEqual(self.sent(), (0, 0))

    @pytest.mark.gate
    def test_the_tutorial_stays_in_front_of_it(self):
        self.queue()
        self.device()
        self.sim.control('knob 1 2 1')
        self.sim.advance(200)
        self.hardware_key(KNOB1)
        self.assertTrue(self.lines('tutorial: stage '))
        self.bring()
        self.sim.advance(4 * QUIET)
        self.assertFalse(self.questions())
        for _ in range(3):
            self.hardware_key(M1, 100)  # out of it
        self.asked()

    def screen(self):
        return [line for line in self.log() if 'menu: screen ' in line][-1]

    @pytest.mark.gate
    def test_a_whole_hold_installs_and_back_leads_home(self):
        self.queue()
        self.bring()
        self.asked()
        self.sim.advance(1500)
        self.hardware_key(M2, 300)  # let go too early
        self.assertEqual(self.sent(), (0, 0))
        self.hardware_key(M2, 1800)
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > 1, 'an end', most=90)
        self.assertEqual(self.checked().strip(), 'Bluetooth 1.0.2 is installed |')
        self.sim.advance(1500)
        self.hardware_key(M1)
        self.sim.advance(3 * QUIET)
        self.assertIn('menu: screen 0 ', self.screen())
        self.assertFalse(self.lines(LATER))
        self.assertEqual(self.questions(), [ASKS])

    @pytest.mark.gate
    def test_never_for_the_same_or_an_older_version_or_a_silent_chip(self):
        for release, patch, fault in (6, 2, 0), (1, 2, 0), (6, 1, 1):
            with self.subTest(release=release, patch=patch, fault=fault):
                seen = len(self.questions())
                self.chip(patch)
                if release == 1:
                    (self.root / 'xy-forever/firmware/opxy-121').rename(self.root / 'outside-library')
                self.queue(release)
                self.sim.set('ble_fault', fault)
                self.sim.control('power plain')
                self.os_runs()
                self.sim.set('ble_fault', 0)
                self.assertEqual(self.questions()[seen:], ['none'])
                self.assertFalse(self.lines('menu: Bluetooth: '))
                for path in (self.root / 'xy-forever/firmware').glob('opxy-126'):
                    path.rename(self.root / f'outside-{patch}')
        self.assertEqual(self.sent(), (0, 0))

    def next_start(self, press=None):
        """A .tfw added by the start itself. press: the menu's m4 starts it, else a plain power-on."""
        self.queue()
        if press:
            self.hardware_key(press)
        else:
            self.sim.control('power plain')
        self.asked()
        self.sim.advance(1500)
        self.assertFalse(self.boots())

    @pytest.mark.gate
    def test_before_a_start_not_now_starts_it(self):
        for press in None, M4:
            with self.subTest(press=press):
                self.next_start(press)
                self.assertTrue((self.root / 'xy-forever/firmware/opxy-126/os.ldr').exists())
                self.hardware_key(M1)
                self.os_runs()
                self.assertEqual(len(self.boots()), 1)
                self.assertTrue(self.boots()[0].startswith('the default opxy-121'))
                self.doCleanups()
                self.setUp()

    @pytest.mark.gate
    def test_before_a_start_an_install_leaves_the_choice(self):
        self.next_start()
        self.sim.until(lambda: self.lines('menu: Bluetooth power: ready'), 'the power', most=50)
        self.hardware_key(M2, 1800)
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > 1, 'an end', most=90)
        self.sim.advance(1500)
        self.assertFalse(self.boots())
        self.hardware_key(M4)
        self.os_runs()
        self.assertEqual(self.sim.control('ble status')['prepares'], 1)

    @pytest.mark.gate
    def test_a_computers_start_is_never_held_up(self):
        for kind, payload in (ids.CONTINUE, b''), (ids.REBOOT, struct.pack('<I', 1)):
            with self.subTest(kind=kind):
                self.queue()
                self.assertEqual(self.dev.call(kind, payload)[0], ids.S_OK)
                self.sim.until(lambda: self.boots(), 'the start', most=100)
                self.os_runs()
                self.assertTrue((self.root / 'xy-forever/firmware/opxy-126/os.ldr').exists())
                self.assertFalse(self.questions())
                self.doCleanups()
                self.setUp()

    @pytest.mark.gate
    def test_a_computer_can_start_the_firmware_over_the_question(self):
        self.queue()
        self.bring()
        self.asked()
        self.sim.advance(1500)
        self.assertEqual(self.taken(lambda: self.dev.call(ids.CONTINUE)[0]), ids.S_OK)
        self.os_runs()
        self.assertEqual(self.questions(), [ASKS])

    @pytest.mark.gate
    def test_before_a_boot_once_not_now_starts_that_one(self):
        add_firmware(self.root / 'xy-forever/firmware/mine', 'Mine', '', 'custom')  # no content to install
        self.queue()
        self.hardware_key(KNOB1)
        self.sim.advance(300)
        self.assertTrue(self.sim.control('knob 1 -2 1')['ok'])  # the row before the startup firmware
        self.sim.advance(300)
        self.hardware_key(M4)
        self.asked()
        self.sim.advance(1500)
        self.assertEqual(self.boots(), [])
        self.hardware_key(M1)
        self.os_runs()
        self.assertEqual(self.boots(), ['once mine'])
