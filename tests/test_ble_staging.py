"""Only a pinned Bluetooth application can become a candidate. Import is never consent to program."""

import unittest

import pytest
import test_sim_firmware_import as imports
import test_sim_pack_import as packs

from xyf_dev import paths, sim

MEMBER = 'firmware/ble/bin/ble.bin'
IMAGE = paths.DECRYPTED / 'opxy_firmware_1_2_5/firmware/ble/bin/ble.bin'
CANDIDATE = 'xy-forever/bluetooth-102.bin'


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class BluetoothImport(packs.PackSetup):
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

    def hardware_key(self, key, ms=100):
        for down in (1, 0):
            self.assertTrue(self.sim.control(f'realkey {key} {down}')['ok'])
            self.sim.advance(ms if down else 150)

    def page(self):
        self.sim.advance(6500)
        for clicks in (4, 0, 4, 2, 0):
            if clicks:
                self.assertTrue(self.sim.control(f'knob 1 2 {clicks}')['ok'])
                self.sim.advance(200)
            else:
                self.hardware_key(10)
        self.assertTrue(self.lines('menu: screen 8 '), self.log()[-15:])
        self.hardware_key(7)
        self.assertTrue(self.lines('menu: Bluetooth: '), self.log()[-16:])

    def checked(self):
        return self.lines('menu: Bluetooth: ')[-1]

    @pytest.mark.gate
    def test_missing_image_cannot_begin_a_hold(self):
        self.page()
        self.assertIn('Add OP-XY', self.checked())
        self.hardware_key(7, 1500)
        self.assertFalse(self.lines('menu: hold begins'))
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_owner_rehearses_a_verified_copy_without_transmitting(self):
        self.sim.set('ble_trial', 1)
        target = self.root / CANDIDATE
        target.write_bytes(IMAGE.read_bytes())
        self.page()
        self.assertIn('File verified', self.checked())
        self.hardware_key(7, 300)
        self.assertFalse(self.lines('menu: hold done'))
        self.key(7, 1)
        self.sim.advance(1600)
        self.key(7, 0)
        self.assertFalse(self.lines('menu: hold done'))
        self.hardware_key(7, 1600)
        self.assertIn('Storage checked', self.checked(), self.log()[-15:])
        self.assertFalse((self.root / 'xy-forever/bluetooth.trial').exists())
        self.assertFalse((self.root / 'xy-forever/bluetooth.job').exists())
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())
        self.assertEqual(target.read_bytes(), IMAGE.read_bytes())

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
        self.assertIn('did not check', self.checked())
        target.write_bytes(data)
        self.sim.control('battery 29 600')
        self.hardware_key(7)
        self.hardware_key(7, 1600)
        self.assertIn('charge', self.checked())
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())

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

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_owner_cut_recovers_identity_and_does_not_offer_another_write(self):
        status = self.install_from_menu(cut=494)
        self.assertEqual((status['result'], status['prepares'], status['marker']), (2, 1, 0))
        ticket = (self.root.parent / 'bootpart.bin.ble-owner').read_bytes()
        job = (self.root / 'xy-forever/bluetooth.job').read_bytes()
        self.assertEqual((ticket[:64], job[4:7]), (job, bytes([2, 3, 2])))
        self.assertIn(b'sw_version:1.0.1+0;', ticket[64:])
        self.assertNotIn(b'serial:', job)
        self.assertFalse(any('serial:XXXXXXXX' in line for line in self.log()))
        self.page()
        self.assertIn('already installed', self.checked())
        self.hardware_key(7, 1600)
        self.assertEqual((self.root.parent / 'bootpart.bin.ble-owner').read_bytes(), ticket)

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_changed_identity_blocks_completion_without_another_erase(self):
        status = self.install_from_menu(fault=24)
        self.assertIn('identity needs review', self.checked())
        self.assertEqual(status['prepares'], 1)
        checking = (self.root / 'xy-forever/bluetooth.job').read_bytes()
        self.assertEqual((len(checking), checking[5:7], checking[25]), (64, bytes((4, 1)), 1))
        self.assertTrue(self.sim.control('power plain')['ok'])
        self.sim.advance(12000)
        status = self.sim.control('ble status')
        self.assertEqual((status['result'], status['prepares']), (15, 0))
        self.assertTrue(self.sim.status()['listening'])

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_owner_identity_binding_survives_process_restart(self):
        self.assertEqual(self.install_from_menu(fault=8)['result'], 8)
        self.sim.stop()
        ticket = self.root.parent / 'bootpart.bin.ble-owner'
        original = ticket.read_bytes()
        ticket.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        with sim.Simulator(
            self.root, self.root.parent / 'bootpart.bin', log=self.root.parent / 'second.log', play=False
        ) as board:
            board.advance(12000)
            status = board.control('ble status')
            self.assertEqual((status['result'], status['prepares']), (12, 0))
            self.assertTrue(board.status()['listening'])
        ticket.unlink()
        with sim.Simulator(
            self.root, self.root.parent / 'bootpart.bin', log=self.root.parent / 'missing.log', play=False
        ) as missing:
            missing.advance(12000)
            self.assertEqual(missing.control('ble status')['prepares'], 0)
            self.assertTrue(missing.status()['listening'])
        ticket.write_bytes(original)
        board = sim.Simulator(
            self.root, self.root.parent / 'bootpart.bin', log=self.root.parent / 'third.log', play=True
        )
        self.addCleanup(board.stop)
        board.start()
        board.advance(12000)
        status = board.control('ble status')
        self.assertEqual((status['result'], status['prepares']), (2, 1))
        self.assertTrue(board.control('power plain')['ok'])
        board.advance(6000)
        self.assertEqual(board.status()['b'], 'os')

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_interrupted_publication_requires_fresh_approval(self):
        result = self.install_from_menu(cut=-3)
        self.assertEqual((result['result'], result['prepares']), (3, 0))
        self.page()
        self.assertIn('repair', self.checked())
        self.hardware_key(7, 1800)
        self.sim.until(lambda: self.sim.control('ble status')['result'] == 2, 'owner repair', most=50)
        self.assertEqual((self.root / 'xy-forever/bluetooth.job').read_bytes()[4:7], bytes((2, 3, 1)))

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_missing_authority_never_auto_writes_and_home_cannot_supply_test_data(self):
        self.assertEqual(self.install_from_menu(fault=8)['result'], 8)
        (self.root.parent / 'bootpart.bin.ble-owner').unlink()
        self.sim.set('ble_fault', 0)
        self.menu_again(startup_ready=True)
        self.hardware_key(9)
        self.assertEqual(self.sim.control('ble status')['prepares'], 0)
        self.page()
        self.assertIn('repair', self.checked())
        self.hardware_key(7, 1800)
        self.sim.until(lambda: self.sim.control('ble status')['result'] == 2, 'repair without identity', most=50)
        self.assertEqual((self.root / 'xy-forever/bluetooth.job').read_bytes()[4:7], bytes((3, 3, 1)))
        self.assertEqual(
            (self.root.parent / 'bootpart.bin.ble-chip').read_bytes()[16 : 16 + 244816], IMAGE.read_bytes()
        )

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_double_cut_retains_private_identity_for_explicit_verification_only(self):
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.page()
        self.sim.set('ble_loss', 3)  # checking grant durable, older public job reappears
        self.sim.set('ble_store_cut', 408)
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        ticket = self.root.parent / 'bootpart.bin.ble-owner'
        auth = ticket.read_bytes()
        self.assertEqual((auth[5], auth[25]), (4, 1))
        self.assertEqual((self.root / 'xy-forever/bluetooth.job').read_bytes()[5], 1)
        self.sim.set('ble_loss', 0)
        self.page()
        self.assertIn('repair', self.checked())
        self.sim.set('ble_store_cut', 401)
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        self.assertEqual(self.sim.status()['cuts'], 2)
        self.assertEqual(ticket.read_bytes(), auth)
        self.assertEqual(self.sim.control('ble status')['prepares'], 0)
        self.page()
        self.assertIn('repair', self.checked())
        self.hardware_key(7, 1800)
        self.sim.advance(12000)
        status = self.sim.control('ble status')
        self.assertEqual((status['result'], status['prepares'], status['chunks']), (2, 0, 0))
        self.assertEqual(ticket.read_bytes()[64:], auth[64:])

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_storage_test_requires_space_before_a_write(self):
        self.sim.set('ble_trial', 1)
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        self.page()
        for name, value in (('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1)):
            self.sim.set(name, value)
        self.hardware_key(7, 1600)
        self.assertIn('test stopped', self.checked())
        self.assertFalse((self.root / 'xy-forever/tmp/put-0003bc90-54534554').exists())
        self.assertFalse((self.root / 'xy-forever/bluetooth.trial').exists())
        self.assertFalse(self.sim.status()['rw_open'])

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_storage_test_preserves_an_existing_trial(self):
        self.sim.set('ble_trial', 1)
        (self.root / CANDIDATE).write_bytes(IMAGE.read_bytes())
        trial = self.root / 'xy-forever/bluetooth.trial'
        trial.write_bytes(b'previous trial')
        self.page()
        self.hardware_key(7, 1600)
        self.assertIn('test stopped', self.checked())
        self.assertEqual(trial.read_bytes(), b'previous trial')
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())
