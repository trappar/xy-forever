"""The sender's own code on the simulated chip: its port, its last gate, its saved progress and its page."""

import hashlib
import re
import struct
import subprocess
import unittest

import pytest
import test_sim_device_uninstall as uninstalls
import test_sim_pack_import as packs
import ui_preview
import xyf_hosttest
from conftest import verified_build
from test_ble_staging import CANDIDATE, CANDIDATE_101, IMAGE, IMAGE_101, Page

from xy_forever import menu_log
from xy_forever import usb_proto as P
from xyf_dev import paths
from xyf_dev.host import host_uninstall

JOB, ORIGINAL = 'xy-forever/bluetooth.job', 'xy-forever/bluetooth-original.txt'
OFF, ON, OTHER_CHIP = 3, 4, 5  # ble_trial
READY = 'Ready, hold button 2 |'
TEST_ENDS = 'The test stopped before the erase'
WRONG, SILENT = 'Bluetooth gave a wrong answer', 'Bluetooth does not answer'
NOT_SAVED = "XY Forever can't save the progress"
POWER = 'Turn the OP-XY off and on, then open this page.'
AGAIN = 'Install it again before you boot.'
SAVES = (502, 504, 102, 104)  # storage steps (ble_journal.cpp): the chip's answer, then the progress file


@pytest.mark.gate
def test_the_gate_refuses_every_wrong_frame():
    run = subprocess.run([xyf_hosttest.program('ble_gate')], capture_output=True, text=True, timeout=45)
    assert run.returncode == 0, run.stdout + run.stderr
    assert 'Bluetooth gate passed' in run.stdout


def test_every_line_of_the_page_fits_the_screen():
    source = (paths.REPO / 'target/ui/ble_sender.cpp').read_text()
    lines = re.findall(r'"([A-Z][^"]{11,})"', source[source.index('using xyf::ble_sender::Said;') :])
    lines += re.findall(r'"([A-Z][^"]{11,})"', (paths.REPO / 'target/menu/usb_menu_bluetooth_sender.ipp').read_text())
    assert len(lines) > 25
    # A line under the title is in the small face (test_ui_bluetooth draws the long one).
    small = {'Connect USB power, or charge the battery to more than 50%.'}
    assert small < set(lines)
    wide = {line for line in {*lines} - small if ui_preview.build().ui_width(line.encode()) > 455}
    assert not wide
    home = re.search(r'unfinished\[\] = "(.*)"', source)[1]
    assert ui_preview.build().ui_width(home.encode()) <= 434


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
@unittest.skipUnless(IMAGE.is_file() and IMAGE_101.is_file(), 'private Bluetooth applications absent')
class Sender(Page, packs.PackSetup):
    """The gate tier, marked on each test to override PackSetup's simulator tier."""

    new, old, image, candidate, chunks = '1.0.2', '1.0.1', IMAGE, CANDIDATE, 988
    source = 6

    def setUp(self):
        super().setUp()
        self.done, self.no_start = f'Bluetooth {self.new} is installed |', f'Bluetooth {self.new} does not start'
        self.still = f'Bluetooth is still {self.old}.'
        self.sim.set('ble_fresh', int(self.old[-1]))

    def start(self, trial=ON):
        self.sim.set('ble_trial', trial)
        (self.root / self.candidate).write_bytes(self.image.read_bytes())
        self.page()

    def said(self):
        return self.checked().strip()

    def hold(self, fault=0):
        self.sim.set('ble_fault', fault)
        self.sim.advance(1500)  # what is pressed right after the look only looks again
        seen = len(self.lines('menu: Bluetooth: '))
        self.hardware_key(7, 1800)
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > seen, 'an end', most=300)
        return self.said()

    def again(self):
        self.sim.set('ble_fault', 0)
        self.hardware_key(7)
        self.sim.advance(6500)
        return self.said()

    def counts(self):
        status = self.sim.control('ble status')
        return status['prepares'], status['chunks'], status['marker']

    def unfinished(self):
        return (self.root / JOB).exists()

    @pytest.mark.gate
    def test_sending_off_goes_up_to_the_erase_and_leaves_nothing(self):
        self.start(OFF)
        self.assertIn('Ready', self.said())
        self.assertEqual(self.hold(), f'{TEST_ENDS} | {self.still}')
        self.assertEqual(self.counts(), (0, 0, 0))
        self.assertFalse(self.unfinished() or (self.root / ORIGINAL).exists())
        log = '\n'.join(menu_log.live(self.dev)[3])
        self.assertIn('Bluetooth erase | not sent', log)
        frames = re.findall(r'Bluetooth sent \| (.*)', log)
        # Firmware's question, the page's look, the run
        self.assertEqual(len(frames), 2 + int(re.search(r'frames sent \| (\d+)', log)[1]))
        self.assertRegex(frames[0], r'^version \| \d+ ms$')
        for later in frames[1:3]:  # opened in the middle of a greeting
            self.assertRegex(later, r'^version \| \d+ ms, damaged frames 1$')
        self.assertFalse([line for line in frames if 'no answer' in line or 'no greeting' in line])
        self.assertEqual(frames.count('enter | session, quiet as expected'), 1)

    @pytest.mark.gate
    def test_a_host_key_starts_a_run_only_with_sending_off(self):
        key = lambda down: self.assertEqual(self.dev.call(P.ids.KEY, struct.pack('<II', 7, down))[0], P.ids.S_OK)
        self.start(OFF)
        self.assertEqual(self.said(), READY)
        self.sim.advance(1500)  # what comes right after the work is late
        for trial, ends in (ON, 1), (OFF, 2):
            self.sim.set('ble_trial', trial)
            key(1)
            key(0)
            self.sim.advance(9000)
            self.assertEqual(len(self.lines('menu: Bluetooth: ')), ends, self.log()[-12:])
        self.assertEqual(self.said(), f'{TEST_ENDS} | {self.still}')
        self.assertEqual(self.counts(), (0, 0, 0))

    @pytest.mark.gate
    def test_a_host_click_that_opens_the_page_is_answered_ok(self):
        """Its release comes during the look at the chip or in the quiet time after it."""
        key = lambda number, down: self.dev.call(P.ids.KEY, struct.pack('<II', number, down))[0]
        self.start(OFF)
        for pause in 0, 60:
            self.hardware_key(6)
            self.sim.advance(1500)
            seen = len(self.lines('menu: Bluetooth: '))
            self.assertEqual(key(10, 1), P.ids.S_OK)
            self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > seen, 'the look at the chip', most=5)
            self.sim.advance(pause)
            self.assertEqual(key(10, 0), P.ids.S_OK)
            # Every other key is still refused, and the same release a second time.
            self.assertEqual([key(7, 1), key(7, 0), key(10, 0)], [P.ids.S_BUSY] * 3)
            self.sim.advance(3000)
            self.assertEqual(len(self.lines('menu: Bluetooth: ')), seen + 1)
        self.assertEqual(self.said(), READY)
        self.assertEqual(self.counts(), (0, 0, 0))

    @pytest.mark.gate
    def test_sending_on_installs_the_other_version(self):
        self.start()
        self.assertEqual(self.hold(), self.done, self.log()[-20:])
        self.assertEqual(self.counts(), (1, self.chunks, 0))
        self.assertFalse(self.unfinished() or (self.root / ORIGINAL).exists())
        self.assertGreater(len(self.lines('menu: Bluetooth shows: Updating Bluetooth: ')), 3)

    @pytest.mark.gate
    def test_the_waves_move_while_the_line_is_open_only_during_the_install(self):
        """The picture's frames are counted at each opening and closing of the serial port."""
        self.start()
        self.sim.advance(1500)
        self.hold()
        count = lambda what: [int(n) for n in re.findall(rf'Bluetooth line {what}: pulse=(\d+)', '\n'.join(self.log()))]
        opened, closed = count('opens'), count('closes')
        self.assertEqual(len(opened), 3)  # Firmware's question, the page's look, the install
        self.assertEqual(opened[:2], closed[:2])
        self.assertGreater(opened[2], opened[1] + 10)  # they moved before the hold
        self.assertGreater(closed[2], opened[2] + 30)

    @pytest.mark.gate
    def test_a_display_that_hangs_during_the_install_changes_nothing(self):
        self.start()
        self.sim.advance(1500)
        self.assertTrue(self.sim.control('realkey 7 1')['ok'])
        self.sim.until(lambda: self.lines('menu: Bluetooth shows: Updating Bluetooth: 1'), 'a transfer')
        self.sim.set('display_hangs', 1)
        self.sim.control('realkey 7 0')
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > 1, 'an end', most=90)
        self.assertEqual(self.said(), self.done)
        self.assertEqual(self.counts(), (1, self.chunks, 0))

    @pytest.mark.gate
    def test_another_version_between_the_look_and_the_hold_is_refused(self):
        """Its file is there and right: only the sender's own memory of the look stops it."""
        self.start()
        other = CANDIDATE_101 if self.candidate == CANDIDATE else CANDIDATE
        (self.root / other).write_bytes((IMAGE_101 if other == CANDIDATE_101 else IMAGE).read_bytes())
        self.assertEqual(self.said(), READY)
        asked = len(re.findall('Bluetooth line opens', '\n'.join(self.log())))
        self.sim.set('ble_target', int(self.old[-1]))
        self.assertEqual(self.hold(), 'Open this page again. |')
        self.assertEqual(self.counts(), (0, 0, 0))
        self.assertEqual(len(re.findall('Bluetooth line opens', '\n'.join(self.log()))), asked)
        self.assertFalse(self.unfinished() or (self.root / ORIGINAL).exists())
        self.sim.set('ble_target', 0)
        looks = len(self.lines('menu: Bluetooth: '))
        for key in 6, 10:  # back to the versions, and the same one opened again
            self.hardware_key(key)
        self.sim.until(lambda: self.lines('menu: Bluetooth: ')[looks:], 'the look at the chip', most=50)
        self.assertEqual(self.said(), READY)
        self.assertEqual(self.hold(), self.done)

    @pytest.mark.gate
    def test_an_open_page_and_usb_change_nothing_during_the_transfer(self):
        self.start()
        self.sim.set('ble_fault', 0)
        self.assertTrue(self.sim.control('realkey 7 1')['ok'])
        self.sim.until(lambda: self.lines('menu: Bluetooth shows: Updating Bluetooth: 1'), 'a transfer')
        for key in (7, 6, 10, 9, 1):  # held button 2 again, back, PLAY: all dropped
            self.sim.control(f'realkey {key} 0')
            self.sim.control(f'realkey {key} 1')
            self.sim.control(f'realkey {key} 0')
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > 1, 'an end', most=300)
        self.assertEqual(self.said(), self.done)
        self.sim.advance(3000)
        self.assertEqual((self.counts(), len(self.lines('menu: hold begins'))), ((1, self.chunks, 0), 1))
        self.assertTrue(self.sim.status()['listening'])

    def asked_during_the_transfer(self, requests):
        """Each request's answers, sent while a hold's transfer runs (its end: the page's line)."""
        self.sim.set('ble_fault', 0)
        seen = len(self.lines('menu: Bluetooth: '))
        self.assertTrue(self.sim.control('realkey 7 1')['ok'])
        self.sim.until(lambda: self.lines('menu: Bluetooth shows: Updating Bluetooth: 1'), 'a transfer')
        for seq, (kind, payload) in enumerate(requests, 200):
            self.dev.t.write(P.encode(kind, seq, payload))
        self.assertEqual(len(self.lines('menu: Bluetooth: ')), seen)
        self.sim.control('realkey 7 0')
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > seen, 'an end', most=300)
        self.sim.advance(3000)
        parser = P.Parser()
        return {seq: struct.unpack_from('<I', data)[0] for _, seq, data in parser.feed(self.dev.t.read(1))}

    @pytest.mark.gate
    def test_what_usb_asks_during_the_transfer_is_refused_and_not_done_later(self):
        changes = [
            (P.CONTINUE, struct.pack('<I', 0)),
            (P.ids.LIBRARY_BOOT, b'opxy-121\0'),
            (P.REBOOT, struct.pack('<I', 1)),
            (P.ids.UNINSTALL, bytes(32)),
            (P.ids.INSTALL, bytes(32)),
            (P.ids.UNINSTALL_START, bytes(4)),
            (P.ids.KEY, struct.pack('<II', 6, 1)),
            (P.ids.KEY, struct.pack('<II', 6, 0)),
        ]
        self.start()
        answers = self.asked_during_the_transfer([*changes, (P.ids.STATUS, b'')])
        self.assertEqual(list(answers.values()), [P.ids.S_BUSY] * len(changes) + [P.ids.S_OK])
        self.assertEqual(self.said(), self.done)
        self.assertEqual(self.counts(), (1, self.chunks, 0))
        self.assertTrue(self.sim.status()['listening'])
        self.assertTrue(self.lines('menu: screen ')[-1].startswith('12 '))  # the Bluetooth page: no key left it
        self.assertEqual(self.dev.call(P.ids.KEY, struct.pack('<II', 6, 0))[0], P.ids.S_OK)  # afterwards as ever

    @pytest.mark.gate
    def test_a_session_left_open_by_a_restart_is_left_in_the_first_hold(self):
        for trial, end in [
            (OFF, f'{TEST_ENDS} | {self.still}'),
            (ON, self.done),
        ]:
            with self.subTest(trial=trial):
                self.start(trial) if trial == OFF else self.sim.set('ble_trial', trial)
                self.assertTrue(self.sim.control('ble session')['ok'])
                self.assertEqual(self.again(), 'Ready, hold button 2 |')
                self.assertEqual(self.hold(), end, self.log()[-12:])
        self.assertEqual(self.counts(), (1, self.chunks, 0))

    @pytest.mark.gate
    def test_any_op_xys_chip_is_installed(self):
        self.start(OTHER_CHIP)
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertEqual(self.counts(), (1, self.chunks, 0))

    def nothing_saved(self):
        """Both files gone after a stop, and the OP-XY started again: nothing says what happened or which chip it is."""
        (self.root / JOB).unlink()
        (self.root / ORIGINAL).unlink()
        self.sim.set('ble_fault', 0)
        self.menu_again(startup_ready=True)
        self.dev = self.connect(startup_ready=True)
        self.page()
        self.assertEqual(self.said(), READY)
        self.assertEqual(self.dev.call(P.CONTINUE, struct.pack('<I', 0))[0], P.ids.S_REFUSED)

    @pytest.mark.gate
    def test_a_chip_without_an_application_is_repaired_with_nothing_saved(self):
        self.stops(8, WRONG, POWER)
        self.nothing_saved()
        self.assertEqual(self.hold(8), f'{WRONG} | {POWER}')  # and stopped once more: the progress file is enough
        self.assertTrue(self.unfinished())
        self.assertFalse((self.root / ORIGINAL).exists())
        self.restarts()
        self.assertEqual(self.said(), READY)
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertFalse(self.unfinished())
        self.dev = self.connect(startup_ready=True)
        log = menu_log.live(self.dev)[3]
        self.assertTrue([line for line in log if 'Bluetooth chip | not compared: nothing was saved' in line], log[-12:])

    @pytest.mark.gate
    def test_with_nothing_saved_a_failed_save_still_holds_back_every_os(self):
        self.stops(8, WRONG, POWER)
        self.nothing_saved()
        erased = self.counts()
        for stage in 102, 104:
            self.sim.set('ble_store_fail', stage)
            self.assertEqual(self.hold(), f'{NOT_SAVED} | {AGAIN}')
            self.assertFalse(self.unfinished())
            self.assertEqual(self.dev.call(P.CONTINUE, struct.pack('<I', 0))[0], P.ids.S_REFUSED)
            self.assertEqual(self.again(), READY)
        self.assertEqual(self.counts(), erased)
        self.assertEqual(self.hold(), self.done, self.log()[-12:])

    @pytest.mark.gate
    def test_with_nothing_saved_a_version_that_never_starts_is_written_again(self):
        self.stops(8, WRONG, POWER)
        self.nothing_saved()
        self.assertEqual(self.hold(20), f'{self.no_start} | Install it again.')
        self.again()
        self.assertEqual(self.hold(), f'{self.no_start} | Install it again.')
        self.assertIn('installs it again', self.again())
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertEqual(self.counts()[0], 3)

    @pytest.mark.gate
    def test_a_damaged_record_alone_is_as_good_as_none(self):
        for at in 0, 70:  # its mark, the chip's digest
            with self.subTest(at=at):
                self.sim.set('ble_fresh', int(self.old[-1]))
                (self.root.parent / 'bootpart.bin.ble-chip').unlink(missing_ok=True)
                if at:
                    self.menu_again(startup_ready=True)
                    self.dev = self.connect(startup_ready=True)
                self.stops(8, WRONG, POWER, prepares=self.counts()[0] + 1)
                (self.root / ORIGINAL).unlink()
                self.damage(at)
                self.restarts()
                self.assertEqual(self.said(), READY)
                self.assertEqual(self.hold(), self.done, self.log()[-12:])
                self.assertFalse(self.unfinished())

    @pytest.mark.gate
    def test_the_log_keeps_the_whole_run_over_a_power_cycle_and_no_address(self):
        self.start()
        self.assertEqual(self.hold(), self.done)
        kept = self.root / 'xy-forever/log/menu.txt'
        self.sim.until(lambda: 'Bluetooth slowest answer' in kept.read_text(), 'the log in its file', most=30)
        self.assertTrue(self.sim.control('power play')['ok'])
        text = kept.read_text()
        for line in (
            rf'Bluetooth holds \| {re.escape(self.old)} \| in its loader',
            r'Bluetooth sent \| prepare \| \d+ ms',
            rf'Bluetooth sent \| image \| {self.chunks} \| {self.chunks} answered, slowest \d+ ms',
            r'Bluetooth sent \| finish \| \d+ ms',
            rf'Bluetooth holds \| {re.escape(self.new)} \| running',
            r'Bluetooth erase \| sent \| \d+ \| ms',
            r'Bluetooth frames received damaged \| \d+ \| repeated \| 0',
            r'Bluetooth slowest answer \| \d+ \| ms',
            r'Bluetooth chip \| the same as before',
        ):
            self.assertRegex(text, r'b\d+ [\d.]+ ' + line)
        self.assertNotRegex(text, r'(?i)C0.00.00|DRY-RUN|FAKE0001')

    def stops(self, fault, line, then, prepares=1):
        """A failure with the power on: said, no retry by itself, no OS, and a new hold finishes, also after a
        restart."""
        self.start()
        self.assertEqual(self.hold(fault), f'{line} | {then}'.strip(), self.log()[-12:])
        self.assertEqual(self.counts()[0], prepares)
        self.assertTrue(self.unfinished())
        self.sim.advance(20000)
        self.assertEqual(self.counts()[0], prepares)

    def finishes(self):
        self.assertIn('Ready', self.again())
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertFalse(self.unfinished())

    def restarts(self):
        self.sim.set('ble_fault', 0)
        self.assertTrue(self.sim.control('power plain')['ok'])
        self.sim.advance(12000)
        self.assertTrue(self.sim.status()['listening'])  # XY Forever, not the startup firmware
        self.page()

    @pytest.mark.gate
    def test_a_lost_answer_in_the_middle_then_a_new_hold(self):
        self.stops(8, WRONG, POWER)
        self.finishes()

    @pytest.mark.gate
    def test_after_the_page_opened_by_itself_device_still_offers_the_other_version(self):
        """Its look was the first question of the start: the files count from there too."""
        for name, image in (CANDIDATE, IMAGE), (CANDIDATE_101, IMAGE_101):
            (self.root / name).write_bytes(image.read_bytes())
        self.stops(8, WRONG, POWER)
        self.restarts()
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        seen = len(self.lines('menu: screen 13 '))
        self.sim.advance(1000)
        self.hardware_key(6)
        self.sim.advance(1000)
        self.device()
        self.hardware_key(10)
        self.assertGreater(len(self.lines('menu: screen 13 ')), seen, self.log()[-12:])

    @pytest.mark.gate
    def test_back_from_a_failed_install_stays_on_home(self):
        """XY Forever opens on the page by itself only if nobody was there in this start."""
        self.stops(8, WRONG, POWER)
        seen = len(self.lines('menu: Bluetooth: '))
        self.hardware_key(6)
        self.sim.advance(3000)
        self.assertFalse(self.lines('menu: opens on the unfinished Bluetooth install'))
        self.assertEqual(len(self.lines('menu: Bluetooth: ')), seen)

    @pytest.mark.gate
    def test_a_late_answer_is_not_waited_for_twice(self):
        self.stops(25, WRONG, POWER)
        self.assertEqual(self.counts()[1], 494)
        self.finishes()

    @pytest.mark.gate
    def test_a_chip_that_restarts_in_the_middle_after_a_restart_of_ours(self):
        self.stops(6, WRONG, POWER)
        self.restarts()
        self.assertEqual(self.said(), 'Ready, hold button 2 |')
        self.assertTrue(self.lines('Install Bluetooth again before you boot.'))
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertFalse(self.unfinished())

    def damage(self, at):
        job = bytearray((self.root / JOB).read_bytes())
        job[at] ^= 1
        (self.root / JOB).write_bytes(job)

    @pytest.mark.gate
    def test_a_damaged_record_still_lets_a_hold_finish(self):
        self.stops(8, WRONG, POWER)
        whole = (self.root / JOB).read_bytes()
        for at in 0, 6, 21, 40:  # its mark, the tries, the version, its checksum
            with self.subTest(at=at):
                (self.root / JOB).write_bytes(whole)
                self.damage(at)
                self.restarts()
                self.assertEqual(self.said(), READY)
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertFalse(self.unfinished())

    @pytest.mark.gate
    def test_a_damaged_record_does_not_let_another_chip_through(self):
        self.stops(8, WRONG, POWER)
        self.damage(6)
        self.restarts()
        self.assertEqual(self.hold(24), 'The installation began on a different chip |')
        self.assertTrue(self.unfinished() and (self.root / ORIGINAL).exists())
        self.damage(70)  # the chip's digest: no longer the saved answer's
        self.restarts()
        self.assertEqual(self.hold(24), 'The installation began on a different chip |')
        self.finishes()

    @pytest.mark.gate
    def test_a_lost_answer_to_the_erase(self):
        self.stops(7, WRONG, POWER)
        self.finishes()

    @pytest.mark.gate
    def test_a_finish_without_an_answer_is_only_checked_again(self):
        self.stops(9, WRONG, POWER)
        self.finishes()
        self.assertEqual(self.counts()[0], 1)

    @pytest.mark.gate
    def test_a_version_that_never_starts_is_written_again_by_the_hold_after_a_failed_start(self):
        self.stops(
            20, self.no_start, 'Install it again.'
        )  # one bit that didn't take: it hangs until the loader's watchdog
        self.restarts()
        self.assertEqual(self.said(), READY)
        self.assertEqual(self.hold(), f'{self.no_start} | Install it again.')
        self.assertEqual(self.counts()[0], 1)
        self.assertEqual(self.again(), f'{READY} If it does not start, XY Forever installs it again.')
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertEqual(self.counts()[0], 2)
        self.assertFalse(self.unfinished())

    @pytest.mark.gate
    def test_a_version_that_never_starts_is_still_written_again_without_the_progress_file(self):
        self.stops(20, self.no_start, 'Install it again.')
        self.assertEqual(self.dev.change(P.ids.DELETE_FILE, '/yaffs2/' + JOB)[0], 0)
        self.menu_again(startup_ready=True)
        self.page()
        self.assertEqual(self.said(), READY)
        self.assertEqual(self.dev.call(P.CONTINUE, struct.pack('<I', 0))[0], P.ids.S_REFUSED)
        self.assertEqual(self.hold(), f'{self.no_start} | Install it again.')
        self.assertEqual(self.again(), READY)
        self.assertEqual(self.hold(), f'{self.no_start} | Install it again.')
        self.assertIn('installs it again', self.again())
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertEqual(self.counts()[0], 2)
        self.assertFalse(self.unfinished() or (self.root / ORIGINAL).exists())
        self.menu_again(startup_ready=True)
        self.nothing_to_install()  # the new version runs, and there is no file for another one

    @pytest.mark.gate
    def test_a_version_that_runs_is_never_written_again(self):
        self.stops(9, WRONG, POWER)
        self.again()
        self.assertEqual(self.hold(15), f'{self.no_start} | {POWER}')  # it runs and says nothing: no watchdog ends it
        self.restarts()
        self.assertEqual(self.hold(15), f'{self.no_start} | {POWER}')
        self.restarts()
        self.assertIn('installs it again', self.said())
        self.assertEqual(self.hold(15), f'{self.no_start} | {POWER}')  # not seen back in its loader: not written
        self.restarts()
        self.assertEqual(self.hold(), self.done, self.log()[-12:])
        self.assertEqual(self.counts()[0], 1)

    @pytest.mark.gate
    def test_the_chip_is_known_by_the_progress_file_alone(self):
        self.stops(8, WRONG, POWER)
        self.assertIn(f'sw_version:{self.old}+0;mac:C0_00'.encode(), (self.root / ORIGINAL).read_bytes())
        (self.root / ORIGINAL).unlink()
        self.finishes()

    @pytest.mark.gate
    def test_the_progress_files_image_is_used_where_the_staged_file_is_gone(self):
        self.stops(8, WRONG, POWER)
        (self.root / self.candidate).unlink()
        self.finishes()

    @pytest.mark.gate
    def test_a_lost_last_answer_is_no_other_chip(self):
        self.stops(26, WRONG, POWER)
        self.finishes()
        self.assertEqual(self.counts()[0], 1)

    @pytest.mark.gate
    def test_a_whole_last_answer_that_differs_is_another_chip(self):
        self.stops(24, 'The installation began on a different chip', '')

    @pytest.mark.gate
    def test_a_chip_that_stays_in_its_session_is_said(self):
        self.start(OFF)
        self.assertEqual(self.hold(27), f'{TEST_ENDS} | {POWER}')

    @pytest.mark.gate
    def test_a_build_is_installed_beside_an_unfinished_update(self):
        data = (verified_build(self) / 'candidate.ldr').read_bytes()
        install = lambda: (self.dev.stage(data), *self.dev.install(hashlib.sha256(data).digest())[:2])
        self.stops(8, WRONG, POWER)
        self.assertEqual(install(), (0, P.ids.S_REFUSED, 0))
        self.assertEqual(self.dev.change(P.ids.DELETE_FILE, '/yaffs2/' + JOB)[0], 0)
        self.assertEqual(install(), (0, P.ids.S_REFUSED, 0))  # until the next start, which PLAY keeps in the menu
        self.menu_again(startup_ready=True)
        self.assertEqual(install(), (0, 0, len(data)))
        boots = self.sim.status()['b_boots']
        self.assertEqual(self.dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        self.sim.until(lambda: self.sim.status()['b_boots'] > boots, 'the installed build')
        self.reconnect(startup_ready=True)
        self.page()  # a build with this page goes on with the saved answer alone
        self.finishes()

    def unharmed(self, fault, line, then):
        self.start()
        self.assertEqual(self.hold(fault), f'{line} | {then}'.strip(), self.log()[-12:])
        self.assertEqual(self.counts()[:2], (0, 0))
        self.assertFalse(self.unfinished())
        self.finishes()

    @pytest.mark.gate
    def test_a_silent_chip(self):
        self.unharmed(1, SILENT, POWER)

    @pytest.mark.gate
    def test_a_damaged_answer(self):
        self.unharmed(2, SILENT, POWER)

    @pytest.mark.gate
    def test_another_product(self):
        self.unharmed(4, SILENT, POWER)

    @pytest.mark.gate
    def test_a_loader_that_refuses_the_erase(self):
        self.unharmed(10, WRONG, POWER)

    @pytest.mark.gate
    def test_a_failed_save_before_the_erase_changes_nothing(self):
        for stage in SAVES:
            with self.subTest(stage=stage):
                self.sim.set('ble_store_fail', stage)
                self.start() if stage == SAVES[0] else self.again()
                self.assertEqual(self.hold(), f'{NOT_SAVED} | {self.still}')
                self.assertEqual(self.counts()[:2], (0, 0))
                self.assertFalse(self.unfinished())

    @pytest.mark.gate
    def test_another_file_never_reaches_the_chip(self):
        self.sim.set('ble_trial', ON)
        data = bytearray(self.image.read_bytes())
        data[1000] ^= 1
        (self.root / self.candidate).write_bytes(data)
        self.page()
        self.assertEqual(
            self.said(), f'The Bluetooth file is damaged | Add OP-XY 1.2.{self.source} again on the website.'
        )
        self.hardware_key(7, 1800)
        self.assertFalse(self.lines('menu: hold begins'))
        self.assertEqual(self.counts()[:2], (0, 0))

    @pytest.mark.gate
    def test_no_os_starts_beside_an_unfinished_update(self):
        self.stops(8, WRONG, POWER)
        for kind, payload in [(P.CONTINUE, b''), (P.ids.LIBRARY_BOOT, b'opxy-121\0'), (P.REBOOT, struct.pack('<I', 1))]:
            self.assertEqual(self.dev.call(kind, payload)[0], P.ids.S_REFUSED)
        self.sim.advance(3000)
        self.assertTrue(self.sim.status()['listening'])

    @pytest.mark.gate
    def test_a_failed_save_after_the_transfer_stops_and_a_new_hold_finishes(self):
        self.start()
        self.sim.set('ble_store_fail', 403)
        self.assertEqual(self.hold(), f'{NOT_SAVED} | {AGAIN}')
        self.assertEqual(self.counts(), (1, self.chunks, 0))
        self.assertTrue(self.unfinished())
        self.finishes()
        self.assertEqual(self.counts()[0], 1)  # checked, not written again

    @pytest.mark.gate
    def test_power_lost_right_before_the_erase(self):
        self.start()
        self.sim.until(lambda: self.lines('menu: Bluetooth power: ready'), 'a reading', most=50)
        self.assertTrue(self.sim.control('realkey 7 1')['ok'])
        self.sim.advance(1300)
        self.assertTrue(self.sim.control('battery 40 -60')['ok'])  # the page asks every 5 s: too late for the hold
        self.sim.until(lambda: self.lines('menu: hold done'), 'the whole hold')
        self.assertTrue(self.sim.control('realkey 7 0')['ok'])
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > 1, 'an end', most=300)
        self.assertIn('The power changed', self.said())
        self.assertEqual(self.counts(), (0, 0, 0))
        self.assertFalse(self.unfinished())


def swept(test):
    """The same test in the sweep tier."""

    @pytest.mark.sweep
    def run(self):
        test(self)

    run.__name__ = test.__name__
    return run


class SenderBack(Sender):
    """The same from 1.0.2 to 1.0.1."""

    new, old, image, candidate, chunks = '1.0.1', '1.0.2', IMAGE_101, CANDIDATE_101, 985
    source = 1

    # What doesn't depend on the version runs once, above.
    for once in (
        'test_a_build_is_installed_beside_an_unfinished_update',
        'test_a_chip_that_stays_in_its_session_is_said',
        'test_a_damaged_record_does_not_let_another_chip_through',
        'test_a_late_answer_is_not_waited_for_twice',
        'test_a_loader_that_refuses_the_erase',
        'test_a_lost_last_answer_is_no_other_chip',
        'test_a_whole_last_answer_that_differs_is_another_chip',
        'test_a_damaged_answer',
        'test_a_failed_save_before_the_erase_changes_nothing',
        'test_a_host_click_that_opens_the_page_is_answered_ok',
        'test_a_host_key_starts_a_run_only_with_sending_off',
        'test_a_silent_chip',
        'test_a_version_that_never_starts_is_still_written_again_without_the_progress_file',
        'test_a_version_that_never_starts_is_written_again_by_the_hold_after_a_failed_start',
        'test_a_version_that_runs_is_never_written_again',
        'test_after_the_page_opened_by_itself_device_still_offers_the_other_version',
        'test_an_open_page_and_usb_change_nothing_during_the_transfer',
        'test_a_damaged_record_alone_is_as_good_as_none',
        'test_any_op_xys_chip_is_installed',
        'test_with_nothing_saved_a_failed_save_still_holds_back_every_os',
        'test_with_nothing_saved_a_version_that_never_starts_is_written_again',
        'test_the_log_keeps_the_whole_run_over_a_power_cycle_and_no_address',
        'test_another_product',
        'test_back_from_a_failed_install_stays_on_home',
        'test_no_os_starts_beside_an_unfinished_update',
        'test_power_lost_right_before_the_erase',
        'test_the_waves_move_while_the_line_is_open_only_during_the_install',
        'test_a_display_that_hangs_during_the_install_changes_nothing',
        'test_what_usb_asks_during_the_transfer_is_refused_and_not_done_later',
    ):
        vars()[once] = None
    del once
    # The same stops as above, on the way back: with the sweeps, for the gate tier's budget. The emulator bench has them too.
    for name in (
        'test_a_chip_that_restarts_in_the_middle_after_a_restart_of_ours',
        'test_a_damaged_record_still_lets_a_hold_finish',
        'test_a_failed_save_after_the_transfer_stops_and_a_new_hold_finishes',
        'test_a_finish_without_an_answer_is_only_checked_again',
        'test_a_lost_answer_in_the_middle_then_a_new_hold',
        'test_a_lost_answer_to_the_erase',
        'test_a_session_left_open_by_a_restart_is_left_in_the_first_hold',
        'test_another_version_between_the_look_and_the_hold_is_refused',
        'test_the_chip_is_known_by_the_progress_file_alone',
        'test_the_progress_files_image_is_used_where_the_staged_file_is_gone',
    ):
        vars()[name] = swept(getattr(Sender, name))
    del name

    @pytest.mark.gate
    def test_the_other_versions_file_is_refused(self):
        self.sim.set('ble_trial', ON)
        (self.root / self.candidate).write_bytes(IMAGE.read_bytes())
        self.nothing_to_install()  # another size
        (self.root / self.candidate).write_bytes(IMAGE.read_bytes()[: IMAGE_101.stat().st_size])
        self.menu_again(startup_ready=True)
        self.page()
        self.assertIn('The Bluetooth file is damaged', self.said())
        self.sim.advance(1500)
        self.hardware_key(7, 1800)
        self.assertIn('The Bluetooth file is damaged', self.said())
        self.assertFalse(self.lines('menu: hold begins'))
        self.assertEqual(self.counts()[:2], (0, 0))


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
@unittest.skipUnless(IMAGE.is_file() and IMAGE_101.is_file(), 'private Bluetooth applications absent')
class BothWays(Page, packs.PackSetup):
    """One chip there and back, and the question alone (ask())."""

    hold, said, counts, unfinished = Sender.hold, Sender.said, Sender.counts, Sender.unfinished

    def log_of(self, word):
        return [line for line in menu_log.live(self.dev)[3] if word in line]

    def there_and_back(self, first):
        self.sim.set('ble_fresh', 3 - first)
        self.sim.set('ble_trial', ON)
        for name, image in (CANDIDATE, IMAGE), (CANDIDATE_101, IMAGE_101):
            (self.root / name).write_bytes(image.read_bytes())
        for version in first, 3 - first:
            self.page()
            self.assertEqual(self.said(), READY)
            self.assertEqual(self.hold(), f'Bluetooth 1.0.{version} is installed |', self.log()[-15:])
            self.assertFalse(self.unfinished() or (self.root / ORIGINAL).exists())
            self.menu_again(startup_ready=True)
            self.dev = self.connect(startup_ready=True)

    @pytest.mark.gate
    def test_up_then_back(self):
        self.there_and_back(2)

    @pytest.mark.gate
    def test_back_then_up(self):
        self.there_and_back(1)

    @pytest.mark.gate
    def test_with_nothing_saved_either_version_can_be_chosen(self):
        for begun in 2, 1:
            with self.subTest(begun=begun):
                (self.root.parent / 'bootpart.bin.ble-chip').unlink(missing_ok=True)
                self.sim.set('ble_fresh', 3 - begun)
                self.sim.set('ble_trial', ON)
                for name, image in (CANDIDATE, IMAGE), (CANDIDATE_101, IMAGE_101):
                    (self.root / name).write_bytes(image.read_bytes())
                self.menu_again(startup_ready=True)
                self.dev = self.connect(startup_ready=True)
                self.page()
                self.assertIn(WRONG, self.hold(8))
                for name in JOB, ORIGINAL:
                    (self.root / name).unlink()
                self.sim.set('ble_fault', 0)
                self.menu_again(startup_ready=True)
                self.page(turn=begun - 1)  # the other one than it was
                self.assertEqual(self.said(), READY)
                self.assertEqual(self.hold(), f'Bluetooth 1.0.{3 - begun} is installed |', self.log()[-15:])

    @pytest.mark.gate
    def test_without_a_file_only_the_versions_ask(self):
        self.sim.set('ble_trial', ON)
        self.sim.advance(6500)
        self.device()
        self.assertFalse(self.log_of('Bluetooth holds'))
        self.hardware_key(10)
        self.sim.advance(600)
        self.assertEqual(len(self.log_of('Bluetooth holds')), 1)
        for _ in range(2):  # Device, and the versions again: asked once in a start
            self.hardware_key(6)
            self.hardware_key(10)
            self.sim.advance(600)
        self.assertEqual(len(self.log_of('Bluetooth holds')), 1)

    @pytest.mark.gate
    def test_a_silent_chip_is_asked_once_more(self):
        """The first question lost: Device shows the version all the same. Both lost: no version, and no third one."""
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.sim.set('ble_fresh', 1)
        for fault, said in (28, ['no answer', '1.0.1']), (1, ['no answer'] * 2):
            with self.subTest(fault=fault):
                self.sim.set('ble_trial', ON)
                self.sim.set('ble_fault', fault)
                before = len(self.log_of('Bluetooth holds'))
                self.sim.advance(6500)
                self.device()
                self.sim.advance(3000)
                holds = self.log_of('Bluetooth holds')[before:]
                self.assertEqual(len(holds), len(said), holds)
                for line, word in zip(holds, said, strict=True):
                    self.assertIn(word, line)
                self.sim.set('ble_fault', 0)
                self.menu_again(startup_ready=True)
                self.dev = self.connect(startup_ready=True)

    @pytest.mark.gate
    def test_the_question_alone_finds_a_version_that_never_started(self):
        """Without the progress file and without either image: the saved answer alone asks."""
        for first in 2, 1:
            with self.subTest(to=first):
                (self.root.parent / 'bootpart.bin.ble-chip').unlink(missing_ok=True)
                self.sim.set('ble_fresh', 3 - first)
                self.sim.set('ble_trial', ON)
                name, image = ((CANDIDATE_101, IMAGE_101), (CANDIDATE, IMAGE))[first - 1]
                (self.root / name).write_bytes(image.read_bytes())
                self.menu_again(startup_ready=True)
                self.dev = self.connect(startup_ready=True)
                self.page()
                self.assertIn(f'1.0.{first} does not start', self.hold(20))
                self.sim.set('ble_fault', 0)
                self.sim.advance(9000)
                self.assertEqual(self.dev.change(P.ids.DELETE_FILE, '/yaffs2/' + JOB)[0], 0)
                (self.root / name).unlink()
                self.menu_again(startup_ready=True)
                self.dev = self.connect(startup_ready=True)
                self.page()
                self.assertTrue(self.log_of('Bluetooth holds'))
                self.assertEqual(self.dev.call(P.CONTINUE, struct.pack('<I', 0))[0], P.ids.S_REFUSED)
                (self.root / ORIGINAL).unlink()


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
@unittest.skipUnless(IMAGE.is_file() and IMAGE_101.is_file(), 'private Bluetooth applications absent')
class Uninstall(Page, uninstalls.UninstallBase):
    """An uninstall goes back to OS 1.2.1, which has Bluetooth 1.0.1."""

    hardware_key, checked, said = Page.hardware_key, Page.checked, Sender.said

    def chip(self, version, fault=0):
        self.sim.set('ble_fresh', version)
        self.sim.set('ble_fault', fault)
        self.sim.set('ble_trial', ON)

    def refused(self, token):
        before = self.files()
        for data in struct.pack('<I', 1), struct.pack('<II', 1, token):
            codes = []
            while not codes or codes[-1] == P.ids.S_BUSY:
                self.assertLess(len(codes), 50)
                codes.append(self.dev.call(P.ids.UNINSTALL_START, data)[0])
                self.sim.advance(100)
            self.assertEqual(codes[-1], P.ids.S_REFUSED)
        self.sim.advance(3000)
        self.assertEqual(self.files(), before)
        self.assertFalse(self.lines('menu: usb line: Restarting into'))

    @pytest.mark.gate
    def test_refused_with_another_version_for_a_host_and_the_page(self):
        self.chip(2)
        token = self.preview()[3]
        self.refused(token)
        said = []
        self.assertEqual(host_uninstall.run(self.dev, True, said.append), 1)
        self.assertIn('needs Bluetooth 1.0.1', said[-1])
        self.uninstall_page()
        self.sim.advance(1000)
        self.hardware_key(7, 3000)  # without 1.0.1's file the page only says where to get it
        self.assertFalse(self.lines('menu: hold begins') or self.lines('menu: Bluetooth: '))
        self.assertTrue((self.root / 'xy-forever').exists())
        self.assertFalse(self.lines('menu: usb line: Restarting into'))

    def raw(self):
        """boot.uninstall, as xyf-host write-stock-os sends it: its status."""
        self.assertEqual(self.dev.stage(self.image), 0)
        codes = []
        while not codes or codes[-1] == P.ids.S_BUSY:
            self.assertLess(len(codes), 50)
            codes.append(self.dev.uninstall(hashlib.sha256(self.image).digest())[0])
            self.sim.advance(100)
        return codes[-1]

    def unfinished(self, to, fault=0):
        """An install that reached the erase, its progress file deleted: only the saved answer tells."""
        self.chip(3 - to)
        name, image = ((CANDIDATE_101, IMAGE_101), (CANDIDATE, IMAGE))[to - 1]
        (self.root / name).write_bytes(image.read_bytes())
        self.page()
        self.hardware_key(7, 100)
        self.sim.set('ble_fault', 8)
        self.sim.advance(1500)
        seen = len(self.lines('menu: Bluetooth: '))
        self.hardware_key(7, 1800)
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) > seen, 'an end', most=300)
        self.assertTrue((self.root / ORIGINAL).exists(), self.log()[-12:])
        (self.root / JOB).unlink()
        self.menu_again()
        self.sim.set('ble_fault', fault)

    @pytest.mark.gate
    def test_the_raw_request_follows_the_same_rule(self):
        self.chip(2)
        self.assertEqual(self.raw(), P.ids.S_REFUSED)
        self.assertNotEqual(self.sim.control('partition').get('size'), len(self.image))

    @pytest.mark.gate
    def test_the_raw_request_writes_with_1_0_1(self):
        self.chip(1)
        self.assertEqual(self.raw(), 0)
        self.assertEqual(self.sim.control('partition').get('size'), len(self.image))

    @pytest.mark.gate
    def test_an_erased_chip_with_the_saved_answer_alone_refuses_the_raw_request(self):
        for to in 2, 1:
            with self.subTest(to=to):
                (self.root.parent / 'bootpart.bin.ble-chip').unlink(missing_ok=True)
                self.unfinished(to)
                self.assertEqual(self.raw(), P.ids.S_REFUSED)
                self.assertNotEqual(self.sim.control('partition').get('size'), len(self.image))
                (self.root / ORIGINAL).unlink()
                self.menu_again()

    @pytest.mark.gate
    def test_a_silent_chip_with_a_saved_answer_refuses(self):
        self.unfinished(2, fault=1)
        self.refused(self.preview()[3])
        self.assertEqual(self.raw(), P.ids.S_REFUSED)
        self.uninstall_page()
        self.sim.advance(1000)
        self.assertTrue(self.lines(f'menu: uninstall check: Bluetooth does not answer. | {POWER}'), self.log()[-20:])
        holds = len(self.lines('menu: hold begins'))
        self.hardware_key(7, 3000)
        self.assertEqual(len(self.lines('menu: hold begins')), holds)
        self.assertTrue((self.root / ORIGINAL).exists())
        self.assertNotEqual(self.sim.control('partition').get('size'), len(self.image))

    @pytest.mark.gate
    def test_the_page_installs_1_0_1_first_then_uninstalls(self):
        self.chip(2)
        (self.root / CANDIDATE_101).write_bytes(IMAGE_101.read_bytes())
        self.uninstall_page()
        self.sim.advance(1000)
        self.hardware_key(7)
        self.wait(lambda: self.lines('menu: Bluetooth: ' + READY.strip(' |')), 'the look at the chip')
        self.assertFalse(self.lines('menu: uninstall restores: 2'))
        self.sim.advance(6500)
        self.assertEqual(Sender.hold(self), 'Bluetooth 1.0.1 is installed |')
        self.sim.advance(1000)
        self.hardware_key(6)  # back, to Uninstall
        self.hold_m2()
        self.uninstalled()

    @pytest.mark.gate
    def test_refused_with_an_unfinished_install(self):
        self.chip(1)
        (self.root / JOB).write_bytes(b'damaged')
        self.menu_again()
        self.chip(1)
        self.refused(1)

    @pytest.mark.gate
    def test_goes_on_with_1_0_1(self):
        self.chip(1)
        self.start_job(self.preview()[3])
        self.uninstalled()

    @pytest.mark.gate
    def test_goes_on_when_the_chip_does_not_answer(self):
        self.chip(1, fault=1)
        self.start_job(self.preview()[3])
        self.uninstalled()
