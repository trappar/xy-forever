"""Only a pinned Bluetooth application can become a candidate. Import is never consent to program."""

import unittest

import pytest
import test_sim_firmware_import as imports
import test_sim_pack_import as packs

from xyf_dev import paths

MEMBER = 'firmware/ble/bin/ble.bin'
IMAGE = paths.DECRYPTED / 'opxy_firmware_1_2_5/firmware/ble/bin/ble.bin'
CANDIDATE = 'xy-forever/bluetooth-102.bin'


@pytest.mark.gate
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class BluetoothImport(packs.PackSetup):
    def add(self, data, release=6, name=MEMBER):
        package = imports.firmware((1, 2, release, 0), extra=[(name, data)])
        (self.inbox / 'opxy.tfw').write_bytes(package)
        self.menu_again(startup_ready=True)
        self.boot()
        self.assertTrue((self.root / f'xy-forever/firmware/opxy-12{release}/os.ldr').exists())
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())
        self.assertFalse((self.root / 'xy-forever/bluetooth.job').exists())

    def test_untrusted_bytes_cannot_replace_a_candidate(self):
        target = self.root / CANDIDATE
        target.write_bytes(b'previous')
        self.add(bytes(244816))
        self.assertEqual(target.read_bytes(), b'previous')

    @unittest.skipUnless(IMAGE.is_file(), 'private Bluetooth application absent')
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
