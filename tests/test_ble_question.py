"""The Bluetooth question after a firmware with a newer version was added: when it opens, what answers it, what follows."""

import hashlib
import struct
import unittest
import zlib

import pytest
import test_sim_firmware_import as imports
import test_sim_pack_import as packs
from sim_base import add_firmware
from test_ble_staging import IMAGE, IMAGE_101, MEMBER, Page

from xy_forever import device_jobs, transport
from xy_forever.usb_proto import ids
from xyf_dev import sim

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
        for number in M2, M3, M4:  # a computer can only say "not now"
            self.computer_key(number)
        self.hardware_key(M4, 500)
        self.hardware_key(M3, 500)
        self.assertFalse(self.lines(LATER) or self.boots() or self.lines('menu: hold begins'))
        self.computer_key(M1)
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

    def computer_key(self, number, downs=(1, 0)):
        for down in downs:
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', number, down))[0], ids.S_OK)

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
        for press, computer in (None, False), (M4, False), (M4, True):
            with self.subTest(press=press, computer=computer):
                self.next_start(press)
                self.assertTrue((self.root / 'xy-forever/firmware/opxy-126/os.ldr').exists())
                if computer:
                    self.computer_key(M1, [1])  # (the OS runs before its release)
                else:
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

    @pytest.mark.gate
    def test_the_screen_saver_runs_over_it_and_the_key_that_wakes_is_no_answer(self):
        (self.root / 'xy-forever/settings.json').write_bytes(sim.settings_text(confirm=False, saver='1'))
        self.next_start()
        self.sim.until(lambda: self.lines('saver: on at '), 'the screen saver', most=90)
        self.hardware_key(M1)
        self.assertTrue(self.lines('saver: off at '))
        self.sim.advance(1500)
        self.assertFalse(self.boots())
        self.hardware_key(M1)
        self.os_runs()
        self.assertEqual(len(self.boots()), 1)

    @pytest.mark.gate
    def test_the_usb_question_goes_first(self):
        self.queue()
        self.dev.t.close()
        self.sim.stop()
        self.sim.ask = True
        (self.root / 'xy-forever/settings.json').write_bytes(sim.settings_text(confirm=True))
        self.sim.start()
        self.chip(1)
        self.sim.settle()
        self.computer_asks()
        self.hardware_key(M4)
        self.bring()
        self.computer_asks()
        self.sim.advance(4 * QUIET)
        self.assertFalse(self.questions())
        self.hardware_key(M4)
        self.asked()

    def computer_asks(self):
        """A new connection's first request: the USB question is up and counts keys."""
        self.dev.t.close()
        self.sim.control('unplug')
        before = len(self.lines('trust: its keys count'))
        self.dev = self.connect()
        self.assertEqual(self.dev.once(ids.JOB_STATUS, struct.pack('<I', 0))[0], ids.S_WAITING)
        self.sim.until(lambda: len(self.lines('trust: its keys count')) > before, 'the USB question', most=10)

    @pytest.mark.gate
    def test_a_transfer_goes_first(self):
        self.queue()
        self.bring()
        data = bytes(range(256)) * 16
        begin = b'/yaffs2/sent.bin\0' + struct.pack('<2I', len(data), zlib.crc32(data)) + hashlib.sha256(data).digest()
        self.assertEqual(self.taken(lambda: self.dev.call(ids.WRITE_BEGIN, begin)[0]), ids.S_OK)
        self.sim.advance(4 * QUIET)
        self.assertFalse(self.questions())
        self.assertEqual(self.dev.call(ids.WRITE_DATA, struct.pack('<I', 0) + data)[0], ids.S_OK)
        self.assertEqual(self.dev.call(ids.WRITE_END)[0], ids.S_OK)
        self.asked()

    @pytest.mark.gate
    def test_two_firmwares_in_a_row_ask_once_for_the_newest(self):
        older = imports.firmware((1, 2, 5, 0), extra=[(MEMBER, IMAGE.read_bytes())])
        (self.inbox / 'older.tfw').write_bytes(older)
        self.queue()
        self.bring(5)
        self.bring(6)
        self.asked()
        self.sim.advance(1500)
        self.hardware_key(M1)
        self.sim.advance(4 * QUIET)
        self.assertEqual(self.questions(), [ASKS])

    @pytest.mark.gate
    def test_a_page_that_never_stops_drawing_does_not_keep_it_away(self):
        self.queue()
        self.sim.set('display_hangs', 1)
        self.bring()
        self.sim.until(self.questions, 'the question', most=10)
        self.sim.set('display_hangs', 0)
        self.asked()

    @pytest.mark.gate
    def test_a_line_that_stays_open_starts_nothing(self):
        """The question's own look at the chip ends with the serial port stuck: the page says what to do, and waits."""
        self.sim.set('ble_fault', 30)  # from the second opening on
        self.queue()
        self.sim.control('power plain')
        self.asked()
        self.stays_stuck()

    @pytest.mark.gate
    def test_a_line_that_stays_open_after_the_first_question_starts_nothing(self):
        self.chip(2)  # nothing to offer, and still no start over an open line
        self.sim.set('ble_fault', 29)
        self.queue()
        self.sim.control('power plain')
        self.sim.until(lambda: self.lines('menu: Bluetooth: '), 'the page', most=60)
        self.stays_stuck()

    def stays_stuck(self):
        self.assertEqual(self.sim.control('ble status')['prepares'], 0)
        self.assertTrue(
            self.checked().startswith('Bluetooth does not answer | Turn the OP-XY off and on'), self.checked()
        )
        self.sim.advance(3 * QUIET)
        self.assertFalse(self.boots())
        self.hardware_key(M1)
        self.sim.advance(3 * QUIET)
        self.assertFalse(self.boots())

    @pytest.mark.gate
    def test_a_key_pressed_while_the_chip_is_asked_is_not_lost(self):
        self.queue()
        self.sim.set('ble_fault', 28)  # the first question stays without an answer
        opened = len(self.lines('Bluetooth line opens'))
        self.bring()
        self.sim.until(lambda: len(self.lines('Bluetooth line opens')) > opened, 'the question to the chip', most=10)
        self.assertFalse(self.questions())
        self.hardware_key(M4)
        self.asked()  # before the start that m4 asked for
        self.sim.advance(1500)
        self.assertFalse(self.boots())
        self.hardware_key(M1)
        self.os_runs()
        self.assertEqual(len(self.boots()), 1)
