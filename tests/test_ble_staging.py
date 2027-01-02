"""Only a pinned Bluetooth application can become a candidate. Import is never consent to program."""

import unittest

import pytest
import test_sim_firmware_import as imports
import test_sim_pack_import as packs

from xyf_dev import paths, sim

MEMBER = 'firmware/ble/bin/ble.bin'
IMAGE = paths.DECRYPTED / 'opxy_firmware_1_2_5/firmware/ble/bin/ble.bin'
CANDIDATE = 'xy-forever/bluetooth-102.bin'
IMAGE_101 = paths.DECRYPTED / 'opxy_firmware_1_2_1/extracted/firmware/ble/bin/ble.bin'
CANDIDATE_101 = 'xy-forever/bluetooth-101.bin'


class Page:
    """The Bluetooth page under the OP-XY's own keys, for a test on packs.PackSetup."""

    def hardware_key(self, key, ms=100):
        for down in (1, 0):
            self.assertTrue(self.sim.control(f'realkey {key} {down}')['ok'])
            self.sim.advance(ms if down else 150)

    def device(self):
        """From Home to Device's first row, the chip's: Device is Home's last row but one. The chip answers there."""
        self.assertTrue(self.sim.control('knob 1 2 6')['ok'])
        self.sim.advance(200)
        self.assertTrue(self.sim.control('knob 1 -2')['ok'])
        self.sim.advance(200)
        self.hardware_key(10)
        self.sim.advance(600)
        self.assertTrue(self.sim.control('knob 1 -2 6')['ok'])
        self.sim.advance(200)

    def page(self, turn=0):
        """From Home: Device, its Bluetooth row, then the versions and the page of the one that is offered first. After
        an install that did not finish XY Forever opens on the page by itself."""
        self.sim.advance(6500)
        log = self.log()
        start = max(i for i, line in enumerate(log) if 'frame: menu at' in line)
        seen = len(self.lines('menu: Bluetooth: '))
        if not any('menu: opens on the unfinished Bluetooth install' in line for line in log[start:]):
            self.device()
            self.hardware_key(10)
            if not self.lines('menu: Bluetooth: ')[seen:]:  # (an unfinished install: its page at once)
                self.assertTrue(self.lines('menu: screen 13 '), self.log()[-15:])
                if turn:  # the versions' next row
                    self.assertTrue(self.sim.control(f'knob 1 {2 * turn} 1')['ok'])
                    self.sim.advance(200)
                self.hardware_key(10)
            self.sim.until(lambda: self.lines('menu: Bluetooth: ')[seen:], 'the look at the chip', most=50)

    def nothing_to_install(self):
        """Device has the chip's row all the same, and the versions open, but no button there leads on."""
        self.sim.advance(6500)
        versions, pages = (len(self.lines(line)) for line in ('menu: screen 13 ', 'menu: Bluetooth: '))
        self.device()
        self.hardware_key(10)
        self.sim.advance(600)
        self.assertEqual(len(self.lines('menu: screen 13 ')), versions + 1)
        for turn in -2, 2:
            self.sim.control(f'knob 1 {turn} 1')
            self.sim.advance(200)
            for key in (10, 8, 7):
                self.hardware_key(key, 1500)
        self.assertEqual(len(self.lines('menu: Bluetooth: ')), pages)

    def checked(self):
        return self.lines('menu: Bluetooth: ')[-1]


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class BluetoothImport(Page, packs.PackSetup):
    """The gate tier, marked on each test to override PackSetup's simulator tier."""

    def add(self, data, release=6, name=MEMBER):
        package = imports.firmware((1, 2, release, 0), extra=[(name, data)])
        (self.inbox / 'opxy.tfw').write_bytes(package)
        self.menu_again(startup_ready=True)
        self.boot()
        self.assertTrue((self.root / f'xy-forever/firmware/opxy-12{release}/os.ldr').exists())
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())
        self.assertFalse((self.root / 'xy-forever/bluetooth.job').exists())

    @pytest.mark.gate
    def test_untrusted_bytes_cannot_replace_a_candidate(self):
        target = self.root / CANDIDATE
        target.write_bytes(b'previous')
        self.add(bytes(244816))
        self.assertEqual(target.read_bytes(), b'previous')

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_only_the_pinned_application_at_its_exact_path_is_staged(self):
        data = IMAGE.read_bytes()
        target = self.root / CANDIDATE
        self.add(data, 4)
        self.assertFalse(target.exists())
        self.add(data, 5, 'firmware/ble/bin/nordic_bootloader_0.bin')
        self.assertFalse(target.exists())
        self.add(data)
        self.assertEqual(target.read_bytes(), data)
        self.add(data[:-1] + bytes([data[-1] ^ 1]))
        self.assertEqual(target.read_bytes(), data)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_a_firmware_that_is_already_there_brings_it_too(self):
        data = IMAGE.read_bytes()
        target = self.root / CANDIDATE
        self.add(data)
        target.unlink()  # as if an XY Forever before this update had added it
        self.add(data)
        self.assertEqual(target.read_bytes(), data)

    @unittest.skipUnless(IMAGE_101.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_the_older_firmwares_bring_1_0_1(self):
        data = IMAGE_101.read_bytes()
        target = self.root / CANDIDATE_101
        for version in (1, 2, 4, 0), (1, 2, 1, 0), (1, 1, 33, 0):
            with self.subTest(version=version):
                target.unlink(missing_ok=True)
                if version[2] == 1:  # (a repair of the entry there wants the original OS)
                    (self.root / 'xy-forever/firmware/opxy-121').rename(self.root / 'outside-library')
                package = imports.firmware(version, extra=[(MEMBER, data)])
                (self.inbox / 'opxy.tfw').write_bytes(package)
                self.menu_again(startup_ready=True)
                self.boot()
                self.assertEqual(target.exists(), version[2] != 4)
                if target.exists():
                    self.assertEqual(target.read_bytes(), data)
        self.assertFalse((self.root / CANDIDATE).exists())

    @pytest.mark.gate
    def test_without_a_file_nothing_can_be_installed(self):
        self.nothing_to_install()
        self.assertFalse(self.lines('menu: hold begins'))
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_confirmation_rechecks_file_and_power(self):
        target = self.root / CANDIDATE
        data = IMAGE.read_bytes()
        target.write_bytes(data)
        self.page()
        self.assertIn('File verified', self.checked())
        target.write_bytes(data + b'x')
        self.hardware_key(7, 1600)
        self.assertIn('verify the Bluetooth file', self.checked())
        target.write_bytes(data)
        self.sim.control('battery 50 -1')
        self.hardware_key(7)
        self.sim.advance(3500)  # role negotiation and both replies
        self.assertIn('too low', self.lines('menu: Bluetooth power: ')[-1])
        self.hardware_key(7, 1600)
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_bluetooth_power_refreshes_without_timing_the_hold_or_leaving_the_page(self):
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.page()
        for state, allowed in (
            ('50 0', False),
            ('50 -60', False),
            ('49 200 1', False),
            ('49 200 0 0', False),
            ('49 200', True),
            ('none', False),
            ('51 -300 0 0', True),
        ):
            with self.subTest(state=state):
                self.assertTrue(self.sim.control('battery ' + state)['ok'])
                self.sim.advance(3600)
                self.assertEqual('ready' in self.lines('menu: Bluetooth power: ')[-1], allowed)
                self.hardware_key(7, 300)  # a short physical touch can never confirm
                self.assertFalse(self.lines('menu: hold done'))
        self.sim.advance(15500)
        self.hardware_key(7, 1600)
        self.sim.advance(12000)
        self.assertIn('1.0.2 is running', self.checked(), self.log()[-15:])

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_usb_change_during_hold_cancels_then_low_battery_can_use_charging(self):
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.page()
        self.assertTrue(self.sim.control('realkey 7 1')['ok'])
        self.sim.advance(800)
        self.assertTrue(self.sim.control('battery 50 -50')['ok'])
        self.sim.advance(600)
        self.assertTrue(self.sim.control('realkey 7 0')['ok'])
        self.sim.advance(2900)
        self.assertFalse(self.lines('menu: hold done'))
        self.assertIn('too low', self.lines('menu: Bluetooth power: ')[-1])
        self.assertFalse(self.job.exists())
        self.assertTrue(self.sim.control('battery 50 100 0 250')['ok'])
        self.sim.advance(3500)
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        self.assertIn('1.0.2 is running', self.checked(), self.log()[-15:])
        self.assertEqual(self.sim.control('ble status')['prepares'], 1)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_firmware_import_to_owner_confirmation_to_running_chip(self):
        self.add(IMAGE.read_bytes())
        self.page()
        self.assertIn('File verified', self.checked())
        self.hardware_key(7, 1800)
        self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) == 2, 'update result', most=50)
        self.assertIn('1.0.2 is running', self.checked(), self.log()[-15:])
        status = self.sim.control('ble status')
        self.assertEqual((status['result'], status['prepares'], status['chunks'], status['marker']), (2, 1, 988, 0))
        self.assertEqual((self.root / 'xy-forever/bluetooth.job').read_bytes()[5], 3)
        self.assertEqual(self.sim.status()['boot_writes'], 0)

    def updater(self, data):
        folder = self.root / 'upgrade' / MEMBER
        folder.parent.mkdir(parents=True, exist_ok=True)
        folder.write_bytes(data)
        self.sim.set('ble_trial', 3)
        self.menu_again(startup_ready=True)
        self.sim.set('ble_trial', 3)
        self.sim.advance(40000)  # no host for a while
        self.assertEqual(folder.read_bytes(), data)  # only read

    @unittest.skipUnless(IMAGE.is_file() and IMAGE_101.is_file(), 'private Bluetooth applications absent')
    @pytest.mark.gate
    def test_the_stock_updaters_file_is_copied_by_an_idle_menu(self):
        for name, image in (CANDIDATE, IMAGE), (CANDIDATE_101, IMAGE_101):
            self.updater(image.read_bytes())
            self.assertEqual((self.root / name).read_bytes(), image.read_bytes())
        there = bytes(IMAGE.stat().st_size)  # the import's own copy is never replaced
        (self.root / CANDIDATE).write_bytes(there)
        self.updater(IMAGE.read_bytes())
        self.assertEqual((self.root / CANDIDATE).read_bytes(), there)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_another_file_or_full_storage_copies_nothing(self):
        data = bytearray(IMAGE.read_bytes())
        data[5000] ^= 1
        self.updater(data)
        self.assertFalse((self.root / CANDIDATE).exists())
        self.sim.set('space', 200 << 10)
        self.updater(IMAGE.read_bytes())
        self.assertFalse((self.root / CANDIDATE).exists())
        self.sim.set('space', -1)

    def install_from_menu(self, fault=0, cut=0):
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.page()
        self.assertIn('File verified', self.checked())
        self.sim.set('ble_fault', fault)
        if cut:
            self.sim.set('ble_cut', cut)
        self.hardware_key(7, 1800)
        if cut:
            self.sim.until(lambda: self.sim.status()['cuts'] == 1 and self.sim.status()['listening'], 'recovered menu')
        else:
            self.sim.until(lambda: len(self.lines('menu: Bluetooth: ')) == 2, 'update result', most=50)
        return self.sim.control('ble status')

    @property
    def backup(self):
        return self.root.parent / 'bootpart.bin.ble-original'

    @property
    def compared(self):
        return self.root.parent / 'bootpart.bin.ble-compared'

    @property
    def job(self):
        return self.root / 'xy-forever/bluetooth.job'

    def restart_owner(self):
        self.assertTrue(self.sim.control('power play')['ok'])
        self.sim.advance(12000)
        self.assertTrue(self.sim.status()['listening'])
        return self.sim.control('ble status')

    def confirm(self, expected):
        self.page()
        self.assertIn(expected, self.checked())
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        return self.sim.control('ble status')

    def shutdown(self, step, prepares, chunks, exits):
        self.sim.set('ble_off_at', step)
        result = self.install_from_menu()
        self.assertEqual((result['off'], result['result'], result['uncertain']), (1, 11, 0))
        self.assertEqual((result['prepares'], result['chunks'], result['exits']), (prepares, chunks, exits))
        self.assertIn('off and on', self.checked())
        self.assertFalse(self.compared.exists())
        self.assertTrue(self.sim.status()['listening'])
        self.assertEqual(self.sim.status()['cuts'], 0)

    def needs_check(self):
        self.assertTrue(self.sim.control('power plain')['ok'])
        self.sim.advance(12000)
        status = self.sim.control('ble status')
        self.assertEqual((status['off'], status['result'], status['prepares'], status['exits']), (0, 18, 0, 0))
        self.assertTrue(self.sim.status()['listening'])
        self.assertFalse(self.compared.exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_before_update_never_starts_the_original(self):
        self.shutdown(1, 0, 0, 0)
        self.assertFalse(self.backup.exists())
        self.assertFalse(self.job.exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_on_final_writing_readback_consumes_the_erase_decision(self):
        self.shutdown(110, 0, 0, 1)  # only the original started
        prior = self.job.read_bytes()
        self.assertEqual(prior[5], 1)
        status = self.restart_owner()
        self.assertEqual((status['off'], status['result'], status['prepares'], status['exits']), (0, 16, 0, 0))
        self.sim.set('ble_off_at', 3)
        status = self.confirm('repair')  # prepare was accepted before the notice
        self.assertEqual((status['off'], status['result'], status['prepares'], status['chunks']), (1, 11, 1, 988))
        self.assertEqual(self.job.read_bytes()[5], 4)
        self.job.write_bytes(prior)  # replay the pre-erase state over an installed target
        self.needs_check()
        status = self.confirm('verify')
        self.assertEqual((status['result'], status['prepares'], status['chunks'], status['exits']), (2, 0, 0, 1))

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_at_the_last_prepare_gate_blocks_erase(self):
        self.shutdown(2, 0, 0, 1)
        self.assertEqual(self.restart_owner()['result'], 16)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_during_transfer_finishes_data_but_waits_for_a_new_decision(self):
        self.shutdown(1494, 1, 988, 1)
        original = self.backup.read_bytes()
        self.assertEqual(self.job.read_bytes()[5], 4)
        self.sim.set('ble_off_at', 0)  # disarming the injector cannot clear the notice
        self.sim.set('hold_clock', 1)  # reset both processors on the same tick
        for processor in ('a', 'b'):
            self.assertTrue(self.sim.control(f'reset {processor}')['ok'])
        self.sim.set('hold_clock', 0)
        self.sim.advance(12000)
        status = self.sim.control('ble status')
        self.assertEqual(
            (status['off'], status['result'], status['prepares'], status['exits']), (1, 11, 0, 0), self.log()[-15:]
        )
        self.assertTrue(self.sim.status()['listening'])
        self.needs_check()
        self.sim.set('ble_off_at', 5)
        status = self.confirm('verify')  # second shutdown, right before the check-only jump
        self.assertEqual((status['off'], status['result'], status['prepares'], status['exits']), (1, 11, 0, 0))
        self.needs_check()
        status = self.confirm('verify')
        self.assertEqual((status['result'], status['prepares'], status['chunks'], status['exits']), (2, 0, 0, 1))
        self.assertEqual(self.backup.read_bytes(), original)
        self.assertEqual(self.job.read_bytes(), self.compared.read_bytes())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_does_not_bypass_a_missing_chunk_reply(self):
        self.sim.set('ble_off_at', 1494)
        status = self.install_from_menu(fault=8)
        self.assertEqual((status['off'], status['result'], status['chunks'], status['exits']), (1, 11, 494, 1))
        self.assertEqual(self.job.read_bytes()[5], 1)
        self.assertFalse(self.compared.exists())
        self.sim.set('ble_fault', 0)
        status = self.restart_owner()
        self.assertEqual((status['result'], status['prepares'], status['exits']), (16, 0, 0))

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_after_validity_blocks_both_exits(self):
        self.shutdown(4, 1, 988, 1)
        self.needs_check()

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_during_checking_publication_blocks_both_exits(self):
        self.shutdown(405, 1, 988, 1)
        self.needs_check()

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_shutdown_after_session_exit_blocks_the_last_jump(self):
        self.shutdown(5, 1, 988, 2)
        self.needs_check()

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_owner_cut_uses_up_the_hold_and_leaves_recovery_evidence_only(self):
        result = self.install_from_menu(cut=494)
        self.assertEqual((result['result'], result['prepares'], result['chunks'], result['exits']), (16, 0, 0, 0))
        pending = self.job.read_bytes()
        original = self.backup.read_bytes()
        self.assertEqual(self.backup.stat().st_mode & 0o777, 0o400)
        self.assertTrue(pending[96:] == IMAGE.read_bytes())
        self.assertNotIn(b'serial:', pending[:96])
        self.assertFalse(any('serial:XXXXXXXX' in line for line in self.log()))
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-owner').exists())
        self.assertFalse(self.compared.exists())
        for _ in range(2):
            self.assertEqual(self.restart_owner()['result'], 16)
            self.hardware_key(9, 1600)
            self.assertEqual(self.sim.control('ble status')['prepares'], 0)
        self.dev = self.connect(startup_ready=True)
        self.page()
        self.assertIn('repair', self.checked())
        self.key(7, 1)
        self.sim.advance(1700)
        self.key(7, 0)
        self.hardware_key(7, 200)
        self.assertEqual(self.sim.control('ble status')['prepares'], 0)
        self.assertEqual(self.job.read_bytes(), pending)
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        result = self.sim.control('ble status')
        self.assertEqual((result['result'], result['prepares'], result['chunks']), (2, 1, 988))
        receipt = self.job.read_bytes()
        self.assertEqual((len(receipt), receipt[4:7]), (96, bytes((2, 3, 1))))
        self.assertEqual(receipt, self.compared.read_bytes())
        self.assertEqual(self.backup.read_bytes(), original)
        self.assertEqual(self.restart_owner()['result'], 0)
        self.page()
        self.assertIn('already installed', self.checked())
        self.hardware_key(7, 1600)
        self.assertEqual(self.job.read_bytes(), receipt)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_changed_identity_and_forged_completion_cannot_clear_review(self):
        import hashlib

        status = self.install_from_menu(fault=24)
        self.assertEqual((status['result'], status['prepares']), (15, 1))
        checking = self.job.read_bytes()
        self.assertEqual((len(checking), checking[5:7], checking[25]), (96, bytes((4, 1)), 1))
        self.assertFalse(self.compared.exists())
        original = self.backup.read_bytes()
        # Match the public record checksum exactly. Only a live comparison can support a receipt.
        forged = bytearray(checking)
        forged[5] = 3
        forged[25] = 0
        pin = hashlib.sha256(IMAGE.read_bytes()).digest()
        forged[32:64] = hashlib.sha256(forged[:32] + pin + forged[64:]).digest()
        self.job.write_bytes(forged)
        result = self.restart_owner()
        self.assertEqual((result['result'], result['prepares'], result['exits']), (18, 0, 0))
        status = self.confirm('verify')
        self.assertEqual((status['result'], status['prepares']), (15, 0))
        self.assertEqual(self.backup.read_bytes(), original)
        self.assertFalse(self.compared.exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_no_replay_or_missing_original_can_erase_after_process_restart(self):
        self.assertEqual(self.install_from_menu(fault=8)['result'], 8)
        self.sim.stop()
        original = self.backup.read_bytes()
        job = self.job.read_bytes()
        for name, backup, public, expected in (
            ('damaged', original[:-1] + bytes([original[-1] ^ 1]), job, 15),
            ('missing', None, job, 15),
            ('both-missing', None, None, 15),
            ('intact', original, job, 16),
            ('no-job', original, None, 12),
        ):
            self.backup.unlink(missing_ok=True)
            self.job.unlink(missing_ok=True)
            if backup:
                self.backup.write_bytes(backup)
                self.backup.chmod(0o400)
            if public:
                self.job.write_bytes(public)
            with sim.Simulator(
                self.root, self.root.parent / 'bootpart.bin', log=self.root.parent / (name + '.log'), play=False
            ) as board:
                board.advance(12000)
                result = board.control('ble status')
                self.assertEqual((result['result'], result['prepares'], result['exits']), (expected, 0, 0), name)
                self.assertTrue(board.status()['listening'])

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_loss_of_all_history_does_not_enable_the_protocol_harness(self):
        self.assertEqual(self.install_from_menu(fault=8)['result'], 8)
        self.sim.stop()
        self.backup.unlink()
        self.job.unlink()
        (self.root.parent / 'bootpart.bin.ble-card').unlink()
        with sim.Simulator(
            self.root, self.root.parent / 'bootpart.bin', log=self.root.parent / 'orphan.log', play=False
        ) as board:
            board.advance(12000)
            self.assertFalse(board.control('ble update')['ok'])
            for pressed in (1, 0):
                board.control(f'realkey 9 {pressed}')
                board.advance(1000)
            status = board.control('ble status')
            self.assertEqual((status['result'], status['prepares'], status['exits']), (15, 0, 0))
            self.assertTrue(board.status()['listening'])
            self.assertFalse(self.job.exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_orphaned_peer_must_still_answer_and_identify_itself(self):
        self.assertEqual(self.install_from_menu(cut=-4)['prepares'], 0)
        self.sim.stop()
        self.backup.unlink()
        self.job.unlink()
        (self.root.parent / 'bootpart.bin.ble-card').unlink()
        chip = self.root.parent / 'bootpart.bin.ble-chip'
        flash = bytearray(chip.read_bytes())
        flash[8] = 7
        chip.write_bytes(flash)
        for fault, expected in ((0, 10), (1, 11), (4, 7)):
            with sim.Simulator(
                self.root,
                self.root.parent / 'bootpart.bin',
                log=self.root.parent / 'orphan.log',
                faults={'ble_fault': fault},
                play=False,
            ) as board:
                board.advance(12000)
                state = board.control('ble status')
                self.assertEqual((state['result'], state['prepares'], state['exits']), (expected, 0, 0))
                self.assertTrue(board.status()['listening'])

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_a_forged_failed_launch_is_verification_only_and_invalidates_old_receipts(self):
        import hashlib

        self.assertEqual(self.install_from_menu()['result'], 2)
        receipt = self.job.read_bytes()
        forged = bytearray(receipt)
        forged[5], forged[25] = 2, 1
        pin = hashlib.sha256(IMAGE.read_bytes()).digest()
        forged[32:64] = hashlib.sha256(forged[:32] + pin + forged[64:]).digest()
        self.job.write_bytes(forged)
        self.sim.set('ble_fault', 24)
        self.assertEqual(self.restart_owner()['result'], 18)
        status = self.confirm('verify')
        self.assertEqual((status['result'], status['prepares']), (15, 0))
        self.assertFalse(self.compared.exists())
        self.job.write_bytes(receipt)
        self.assertEqual(self.restart_owner()['result'], 18)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_interrupted_publication_requires_fresh_approval(self):
        result = self.install_from_menu(cut=-3)
        self.assertEqual((result['result'], result['prepares']), (16, 0))
        self.assertEqual(self.confirm('repair')['result'], 2)
        self.assertEqual(self.job.read_bytes()[4:7], bytes((2, 3, 1)))

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_lost_public_job_can_be_repaired_only_with_a_new_hold(self):
        self.assertEqual(self.install_from_menu(fault=8)['result'], 8)
        self.job.unlink()
        self.sim.set('ble_fault', 0)
        self.assertEqual(self.restart_owner()['prepares'], 0)
        self.hardware_key(9)
        self.assertEqual(self.sim.control('ble status')['prepares'], 0)
        self.assertEqual(self.confirm('repair')['result'], 2)
        self.assertEqual(
            (self.root.parent / 'bootpart.bin.ble-chip').read_bytes()[16 : 16 + 244816], IMAGE.read_bytes()
        )

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_double_cut_retains_identity_but_requires_new_launch_only_decisions(self):
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.page()
        self.sim.set('ble_loss', 3)
        self.sim.set('ble_store_cut', 408)
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        original = self.backup.read_bytes()
        self.assertEqual(self.job.read_bytes()[5], 1)
        self.sim.set('ble_loss', 0)
        self.sim.set('ble_store_cut', 401)
        status = self.confirm('verify')
        self.assertEqual(self.sim.status()['cuts'], 2)
        self.assertEqual(self.backup.read_bytes(), original)
        self.assertEqual((status['result'], status['prepares'], status['exits']), (18, 0, 0))
        result = self.confirm('verify')
        self.assertEqual((result['result'], result['prepares'], result['chunks']), (2, 0, 0))
        self.assertEqual(self.backup.read_bytes(), original)
