"""Offline only. A native virtual peer in CI, plus the complete two-processor simulator with stock fixtures."""

import functools
import hashlib
import re
import struct
import subprocess
import unittest
from unittest.mock import patch

import pytest
import test_sim_device_uninstall as U
import test_sim_stock_writer as W
import test_simulator as T
import ui_preview
import xyf_hosttest
from conftest import verified_build

from xy_forever import usb_proto as P
from xyf_dev import sim
from xyf_dev.host import xyf_host


def test_each_bluetooth_build_links_its_own_parts_and_none_the_simulator_writer():
    from xyf_dev.build import xyf_build as builder

    assert builder.BLE_PROBE_MODE in builder.MODES
    parts = {
        builder.BLE_PROBE_MODE: {'ble_wire', 'ble_uart'},
        builder.BLE_SENDER_MODE: {'ble_image', 'ble_wire', 'ble_uart', 'ble_journal', 'ble_sender'},
        'xyf-product': {'ble_image', 'ble_wire', 'ble_uart', 'ble_journal', 'ble_sender'},
    }
    for mode in builder.MODES:
        linked = {name for name in builder.module_objects(mode) if name.startswith('ble_')}
        assert linked == parts.get(mode, set()), mode
    assert {'88a23a28', '88a2366a', '88a2411a', '88a3561e'} <= builder.FORBIDDEN_TARGETS


def native(*args):
    report = subprocess.run([xyf_hosttest.program('ble_cuts'), *args], capture_output=True, text=True, timeout=45)
    assert report.returncode == 0, report.stdout + report.stderr
    assert 'Bluetooth model passed' in report.stdout


# The way back is the same code with the other version's image: with the sweeps, for the gate tier's budget.
WAYS = pytest.mark.parametrize(
    'way', [(), pytest.param(('--back',), marks=pytest.mark.sweep)], ids=['to 1.0.2', 'to 1.0.1']
)


@pytest.mark.gate
@WAYS
def test_bluetooth_protocol_and_sampled_cuts(way):
    """Protocol and journal faults, reduced cut matrix. scripts/dev/ble_sweep.py runs the whole set."""
    native(*way)


CASES = (  # ble_cuts --case N, from 1
    'whatever became of the job, the owner can repair a chip without an application',
    'greetings queued while nobody read the port are skipped',
    'an application that says 1.0.2 is not done without the loader',
    'a torn version is written again',
    'an application that does not start is written again',
    'the old application running without its record is updated',
    'nothing is sent into a session that is not open, and one left open is ended',
    'the name and serial in the answer change nothing',
    'a prepare that reached the other loader is not followed',
)


ONE_WAY = {
    'greetings queued while nobody read the port are skipped',
    'a torn version is written again',
    'the name and serial in the answer change nothing',
}


@pytest.mark.gate
@WAYS
@pytest.mark.parametrize('case', range(1, len(CASES) + 1), ids=CASES)
def test_bluetooth_recovery(case, way):
    if way and CASES[case - 1] in ONE_WAY:
        pytest.skip('the version changes nothing here')
    native(*way, '--case', str(case))


@pytest.mark.gate
def test_the_lines_shown_while_the_chip_is_written_say_keep_it_on_and_fit():
    source = (T.ROOT / 'native/ble_flow.ipp').read_text()
    lines = re.findall(r'io\.show\("(.*?)"\)', source)
    assert len(lines) == 2
    for line in lines:
        assert line.endswith('keep the OP-XY on') and ui_preview.build().ui_width(line.encode()) <= 434


class Board(T.Driver):
    otp = None
    setUpClass = classmethod(T.SimulatorTest.setUpClass.__func__)
    tearDownClass = classmethod(T.SimulatorTest.tearDownClass.__func__)
    tearDown = T.SimulatorTest.tearDown
    connect = T.SimulatorTest.connect

    def setUp(self):
        T.SimulatorTest.setUp(self, otp=self.otp, ble_harness=True)
        self.journal = self.dir / 'bootpart.bin.ble-job'
        self.chip = self.dir / 'bootpart.bin.ble-chip'
        self.sim.advance(2500)

    def command(self, cmd):
        self.assertTrue(self.sim.control(cmd)['ok'])
        self.sim.advance(4500)
        return self.sim.control('ble status')

    def button_4(self):
        for down in (1, 0):
            self.sim.control(f'realkey {xyf_host.KEYS["m4"]} {down}')
            self.sim.advance(200)
        self.sim.advance(5000)
        return self.sim.control('ble status')


@pytest.mark.gate
@unittest.skipIf(T.UNAVAILABLE, T.UNAVAILABLE)
class BluetoothTest(Board, unittest.TestCase):
    def test_uart_diagnostic_uses_the_key_snapshot_and_fresh_power(self):
        for fault, power, expected, commands in (
            (0, 'battery 80 600', 1, 6),
            (0, 'battery 29 600', 6, 0),
            (0, 'battery none', 6, 0),
            (4, 'battery 80 600', 7, 1),
            (21, 'battery 80 600', 7, 3),
        ):
            self.sim.set('ble_fault', fault)
            self.assertTrue(self.sim.control(power)['ok'])
            self.assertTrue(self.sim.control('ble uart')['ok'])
            self.sim.advance(12000)
            result = self.sim.control('ble status')
            log = (self.dir / 'log.txt').read_text()
            self.assertEqual(result['result'], expected, log[-1800:])
            self.assertIn('eMMC cache unknown' if fault == 4 else 'eMMC cache on 2048 Kbit', log)
            self.assertIn(f'Bluetooth UART: {expected} after {commands} commands', log)
            self.assertEqual((result['prepares'], result['chunks'], result['marker']), (0, 0, 0))
            self.assertEqual(result['exits'], int(expected == 1))
            self.assertFalse(self.journal.exists())

    def test_adapter_closes_and_flushes_the_job_and_keeps_the_link_alive(self):
        self.sim.set('ble_delay_ms', 13)  # 988 replies alone outlast A's ten-second idle window
        self.assertTrue(self.sim.control('ble adapter')['ok'])
        self.sim.advance(25000)
        result = self.sim.control('ble status')
        log = (self.dir / 'log.txt').read_text()
        self.assertEqual((result['result'], result['chunks'], result['marker']), (2, 988, 0), log[-2000:])
        self.assertEqual(log.count('Bluetooth: eMMC flush accepted'), 4)
        self.assertGreater(int(re.search(r'Bluetooth adapter: (\d+) keepalives', log)[1]), 30)
        job = self.dir / 'yaffs2/xy-forever/bluetooth.job'
        self.assertEqual(job.read_bytes(), self.journal.read_bytes())
        self.assertEqual((len(job.read_bytes()), job.read_bytes()[5]), (64, 3))
        self.assertEqual(self.sim.status()['boot_writes'], 0)
        self.assertEqual(self.command('power plain')['result'], 0)
        self.assertEqual(self.sim.status()['b'], 'os')

    def test_adapter_does_not_start_after_a_failed_barrier(self):
        for step in (1, 2):
            if step == 2:
                self.assertFalse(self.sim.control('ble adapter')['ok'])
                self.command('power play')
            self.sim.set('ble_flush_fail', step)
            result = self.command('ble adapter')
            self.assertEqual((result['result'], result['prepares'], result['chunks']), (3, 0, 0))
            # The menu log can have its own window by now. A asserts the close inside ble_flush.
            self.sim.until(lambda: not self.sim.status()['rw_open'], 'menu log window closed')
            self.assertEqual((self.dir / 'log.txt').read_text().count('Bluetooth: eMMC flush failed'), step)
            self.assertFalse(self.journal.exists())
        self.assertEqual(self.command('power plain')['result'], 3)
        self.assertTrue(self.sim.status()['listening'])

    def test_adapter_cut_without_a_grant_stops_but_a_prior_grant_recovers_a_receipt(self):
        for stage in (-3, -18):
            self.sim.set('ble_cut', stage)
            self.assertTrue(self.sim.control('ble adapter')['ok'])
            self.sim.advance(12000)
            result = self.sim.control('ble status')
            self.assertEqual((result['result'], result['prepares'], result['chunks']), (3 if stage == -3 else 2, 0, 0))
            self.assertTrue(self.sim.status()['listening'])
            self.assertEqual(self.sim.status()['boot_writes'], 0)

    def test_adapter_power_cut_during_a_chunk_then_resume(self):
        self.sim.set('ble_cut', 494)
        self.assertTrue(self.sim.control('ble adapter')['ok'])
        self.sim.advance(12000)
        self.assertEqual(self.sim.status()['cuts'], 1)
        result = self.sim.control('ble status')
        self.assertEqual((result['result'], result['chunks'], result['marker']), (2, 988, 0))
        self.assertEqual((self.dir / 'yaffs2/xy-forever/bluetooth.job').read_bytes()[5:7], bytes((3, 2)))

    def test_adapter_rejects_a_replayed_job_and_recovers_an_interrupted_write(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble adapter')['result'], 8)
        job = self.dir / 'yaffs2/xy-forever/bluetooth.job'
        pending = job.read_bytes()
        self.assertEqual(len(pending), 64 + 244816)
        self.sim.set('ble_fault', 0)
        self.assertEqual(self.command('power play')['result'], 2)
        job.write_bytes(pending)
        result = self.command('power plain')
        self.assertEqual((result['result'], result['prepares']), (3, 0))
        self.assertTrue(self.sim.status()['listening'])

    def test_probe_and_power_gate(self):
        probe = self.command('ble probe')
        self.assertEqual((probe['result'], probe['prepares'], probe['exits'], probe['marker']), (1, 0, 1, 0))
        self.assertFalse(self.journal.exists())
        self.assertFalse(self.chip.exists())
        self.sim.control('battery none')
        refused = self.command('ble update')
        self.assertEqual((refused['result'], refused['prepares'], refused['exits']), (6, 0, 0))
        self.assertFalse(self.journal.exists())
        self.assertEqual(self.sim.status()['boot_writes'], 0)

    def test_official_requires_the_pinned_application(self):
        source = self.dir / 'bootpart.bin.ble-input'
        for payload in [b'', bytes(244815), bytes(244816), bytes(244817)]:
            source.write_bytes(payload)
            result = self.command('ble official')
            self.assertEqual((result['result'], result['prepares'], result['exits']), (4, 0, 0))
            self.assertFalse(self.journal.exists())

    def test_cut_at_publish_erase_middle_commit_and_release(self):
        for cut in [-1, -3, -5, 494, *range(-10, -20, -1), -22, -23]:
            with self.subTest(cut=cut):
                self.journal.unlink(missing_ok=True)
                self.chip.unlink(missing_ok=True)
                before = self.sim.status()['cuts']
                self.sim.set('ble_cut', cut)
                result = self.command('ble update')
                self.assertEqual(self.sim.status()['cuts'], before + 1)
                self.assertEqual(result['marker'], 0)
                if cut == -1:
                    self.assertFalse(self.journal.exists())
                    self.assertEqual(self.chip.read_bytes()[8], 1)
                    continue
                self.assertEqual(self.chip.read_bytes()[8], 2)
                self.assertEqual(len(self.journal.read_bytes()), 64)
                self.assertEqual(result['prepares'], int(cut in (-3, -5, 494, -10, -11, -22, -23)))
                self.assertEqual(result['result'], 0 if cut in (-18, -19) else 2)
        self.assertEqual(self.sim.status()['boot_writes'], 0)
        self.command('power plain')
        self.assertEqual(self.sim.status()['b'], 'os')

    def test_lost_ack_retry_cap_and_boot_interlock(self):
        self.sim.set('ble_fault', 8)  # accepted chunk 494, lost ACK
        for n, cmd in enumerate(['ble update', 'power plain', 'power fast'], 1):
            result = self.command(cmd)
            self.assertEqual((result['result'], result['marker'], result['exits']), (8, 0xAB0D, 0))
            self.assertEqual(self.journal.read_bytes()[6], n)
            self.assertEqual(self.chip.read_bytes()[:16], b'\xff' * 16)
            self.assertTrue(self.sim.status()['listening'])
        self.sim.set('ble_fault', 0)
        result = self.command('power plain')
        self.assertEqual((result['result'], result['prepares'], result['exits']), (5, 0, 0))
        stored = self.journal.read_bytes()
        self.assertIn('Finishing Bluetooth update: keep the OP-XY on', (self.dir / 'log.txt').read_text())
        self.assertIn('Bluetooth repair failed', (self.dir / 'log.txt').read_text())
        dev = self.connect(startup_ready=True)
        for kind, payload in [(P.CONTINUE, b''), (P.ids.LIBRARY_BOOT, b'opxy-121\0'), (P.REBOOT, struct.pack('<I', 1))]:
            self.assertEqual(dev.call(kind, payload)[0], P.ids.S_REFUSED)
        self.sim.advance(5000)
        self.assertTrue(self.sim.status()['listening'])
        self.assertEqual(self.journal.read_bytes(), stored)
        self.assertEqual(self.sim.status()['boot_writes'], 0)
        # The owner's yes, on the screen that offers it: written again, whatever the limit says, and the OS can start.
        result = self.button_4()
        self.assertEqual((result['result'], result['prepares'], result['marker']), (2, 1, 0))
        self.assertTrue(self.sim.status()['listening'])
        self.button_4()
        self.assertEqual(self.sim.status()['b'], 'os')

    def test_a_chip_without_an_application_is_repaired_whatever_became_of_the_job(self):
        self.sim.set('ble_fault', 7)  # lost prepare ACK
        self.assertEqual(self.command('ble update')['exits'], 0)
        self.sim.set('ble_fault', 0)
        job, chip = self.journal.read_bytes(), self.chip.read_bytes()
        short = job[:5]  # unreadable
        for broken, expected in ((None, 12), (short, 12), (job[:64], 4), (job[:-1] + bytes([job[-1] ^ 1]), 4)):
            with self.subTest(size=broken and len(broken)):
                self.chip.write_bytes(chip)
                if broken is None:
                    self.journal.unlink()
                else:
                    self.journal.write_bytes(broken)
                result = self.command('power plain')
                self.assertEqual((result['result'], result['prepares'], result['exits']), (expected, 0, 0))
                self.assertTrue(self.sim.status()['listening'])
                self.assertEqual(self.chip.read_bytes(), chip)
                result = self.button_4()
                self.assertEqual((result['result'], result['prepares']), (2, 1))
                self.assertEqual(self.command('power plain')['result'], 0)
                self.assertEqual(self.sim.status()['b'], 'os')

    def test_a_new_process_finishes_the_job(self):
        self.sim.set('ble_fault', 7)
        self.assertEqual(self.command('ble update')['exits'], 0)
        self.sim.stop()
        self.sim = sim.Simulator(
            self.dir / 'yaffs2',
            self.dir / 'bootpart.bin',
            binary=self.out,
            log=self.dir / 'second.log',
            play=False,
            ble_harness=True,
        ).start()
        self.sim.advance(5000)
        self.assertEqual(self.sim.status()['b'], 'os')
        self.assertEqual(self.sim.control('ble status')['result'], 2)

    def test_repeated_cut_spends_the_retry_before_prepare(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble update')['result'], 8)
        # Interrupt the first recovery too. The simulator's automatic restart now gets
        # only the final try, which again loses its chunk acknowledgement.
        self.sim.set('ble_cut', 1)
        self.assertEqual(self.command('power plain')['result'], 8)
        self.assertEqual(self.sim.status()['cuts'], 1)
        self.assertEqual(self.journal.read_bytes()[6], 3)
        self.sim.set('ble_fault', 0)
        self.assertEqual(self.command('power plain')['result'], 5)
        self.assertTrue(self.sim.status()['listening'])

    def test_an_application_that_does_not_start_is_written_again(self):
        self.sim.set('ble_fault', 15)  # no application greeting
        for n, cmd in enumerate(('ble update', 'power plain', 'power plain'), 1):
            result = self.command(cmd)
            self.assertEqual((result['result'], result['prepares'], result['marker']), (9, 1, 0xAB0D))
            saved = self.journal.read_bytes()
            self.assertEqual((saved[5], saved[6], len(saved)), (2, n, 64 + 244816))
        result = self.command('power plain')
        self.assertEqual((result['result'], result['prepares'], result['exits']), (5, 0, 0))
        self.assertEqual(self.command('ble update')['result'], 9)
        self.assertEqual(self.journal.read_bytes()[5:7], bytes((2, 1)))  # asked for: a fresh set of tries
        self.sim.set('ble_fault', 0)
        verified = self.command('power plain')
        self.assertEqual((verified['result'], verified['prepares'], verified['marker']), (2, 1, 0))
        self.assertEqual(self.sim.status()['b'], 'os')

    def test_a_session_left_open_by_a_restart_is_ended_without_a_power_cycle(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble update')['result'], 8)
        self.sim.set('ble_fault', 0)
        boots = self.sim.status()['b_boots']
        dev = self.connect(startup_ready=True)
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        dev.t.close()
        self.sim.until(lambda: self.sim.status()['b_boots'] > boots and self.sim.status()['listening'])
        self.assertEqual(self.sim.status()['b_boots'], boots + 1)
        result = self.sim.control('ble status')
        self.assertEqual((result['result'], result['prepares'], result['marker']), (2, 1, 0))
        self.assertTrue(self.sim.status()['listening'])

    def test_waiting_for_a_power_cycle_costs_no_try(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble update')['result'], 8)
        self.sim.set('ble_fault', 1)  # the chip says nothing
        saved, chip = self.journal.read_bytes(), self.chip.read_bytes()
        for _ in range(4):  # more than the tries there are
            result = self.command('power plain')
            self.assertEqual((result['result'], result['prepares'], result['exits']), (11, 0, 0))
            self.assertEqual((self.journal.read_bytes(), self.chip.read_bytes()), (saved, chip))
            self.assertTrue(self.sim.status()['listening'])
        self.assertIn('Bluetooth: turn the OP-XY off and on', (self.dir / 'log.txt').read_text())
        self.sim.set('ble_fault', 0)
        result = self.command('power plain')
        self.assertEqual((result['result'], result['prepares']), (2, 1))
        self.assertEqual(self.sim.status()['b'], 'os')

    def test_an_application_the_last_try_wrote_is_started_whatever_the_limit_says(self):
        for n, (fault, cmd) in enumerate([(8, 'ble update'), (8, 'power plain'), (9, 'power plain')], 1):
            self.sim.set('ble_fault', fault)
            self.assertEqual(self.command(cmd)['result'], 8)
            self.assertEqual(self.journal.read_bytes()[5:7], bytes((1, n)))
        self.sim.set('ble_fault', 0)
        result = self.command('power plain')
        self.assertEqual((result['result'], result['prepares'], result['exits']), (2, 0, 1))
        self.assertEqual(self.sim.status()['b'], 'os')


@pytest.mark.gate
@unittest.skipIf(U.UNAVAILABLE, U.UNAVAILABLE)
class BlockedInstallTest(Board, unittest.TestCase):
    """Even a genuine build can predate Bluetooth recovery. Keep the current repair menu."""

    otp = W.OTP

    def test_install_cannot_drop_the_boot_block(self):
        self.sim.set('ble_fault', 8)
        self.assertEqual(self.command('ble update')['result'], 8)
        dev = self.connect(startup_ready=True)
        for data in (sim.STOCK_OS.read_bytes(), (verified_build(self) / 'candidate.ldr').read_bytes()):
            self.assertEqual(dev.stage(data), 0)
            self.assertEqual(dev.install(hashlib.sha256(data).digest())[:2], (P.ids.S_REFUSED, 0))
            self.assertEqual(self.sim.status()['boot_writes'], 0)
        self.assertEqual(dev.call(P.REBOOT, struct.pack('<I', 1))[0], P.ids.S_REFUSED)
        dev.t.close()


@pytest.mark.gate
@unittest.skipIf(U.UNAVAILABLE, U.UNAVAILABLE)
class BlockedUninstallTest(U.UninstallBase):
    """An unfinished Bluetooth update: no OS is written over XY Forever, whoever asks."""

    otp = U.OTP

    def setUp(self):
        with patch.object(sim, 'Simulator', functools.partial(sim.Simulator, ble_harness=True)):
            super().setUp()
        self.sim.set('ble_fault', 8)
        self.assertTrue(self.sim.control('ble update')['ok'])
        self.sim.advance(5000)
        self.connect()
        self.sim.settle()
        self.quiet()
        self.assertEqual(self.sim.control('ble status')['result'], 8)
        self.job_file = (self.dir / 'bootpart.bin.ble-job').read_bytes()
        self.before = self.files()

    def kept(self):
        self.sim.advance(5000)
        self.sim.settle()
        self.assertEqual(self.sim.status()['boot_writes'], 0)
        self.assertTrue(self.sim.status()['listening'])
        self.assertEqual(self.files(), self.before)
        self.assertEqual((self.dir / 'bootpart.bin.ble-job').read_bytes(), self.job_file)

    def test_the_uninstall_page_says_why_and_changes_nothing(self):
        self.uninstall_page()
        self.hold_m2()
        self.wait(lambda: self.lines('menu: uninstall: '), 'the answer')
        self.assertEqual(self.lines('menu: uninstall: '), ['Bluetooth write interrupted'])
        self.kept()

    def test_a_computer_is_refused_every_way_to_another_os(self):
        token = self.preview()[3]  # the check alone changes nothing: still answered
        for payload in (struct.pack('<I', 1), struct.pack('<II', 1, token)):
            self.assertEqual(self.dev.call(P.ids.UNINSTALL_START, payload)[0], P.ids.S_REFUSED)
        self.assertEqual(self.dev.call(P.ids.RESTORE_STATUS, struct.pack('<I', 1))[0], 0)
        # An older client's start, which turns the running check into the uninstall.
        self.assertEqual(self.dev.call(P.ids.UNINSTALL_START, struct.pack('<I', 1))[0], P.ids.S_REFUSED)

        def ended():
            code, payload = self.dev.call(P.ids.RESTORE_STATUS, bytes(4))
            return code == 0 and not struct.unpack_from('<I', payload)[0]

        self.wait(ended, 'the check, still only a check')
        self.assertEqual(self.dev.stage(self.image), 0)
        self.assertEqual(self.dev.uninstall(hashlib.sha256(self.image).digest())[:2], (P.ids.S_REFUSED, 0))
        self.kept()
