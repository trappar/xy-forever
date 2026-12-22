"""Stock OS and factory data are verified and retained independently."""

import hashlib
import os
import struct
import unittest
from unittest.mock import patch

import pytest
import test_sim_adopt as adopt
import test_sim_pack_import as packs
from test_ldr import image
from test_sim_firmware_import import FACTORY, GOOD_OS, firmware

from xy_forever.usb_proto import ids


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class StockRecovery(packs.PackSetup):
    def setUp(self):
        env = patch.dict(os.environ, {adopt.ENV: adopt.official_env(adopt.OFFICIAL)})
        env.start()
        self.addCleanup(env.stop)
        super().setUp()
        self.sim.settle()

    def seeded(self):
        self.base = self.root / 'xy-forever'
        self.recovery = self.base / 'recovery'
        self.library = self.base / 'firmware'
        self.os = self.library / 'opxy-121/os.ldr'
        adopt.seeder({})(self.root)

    def check(self):
        for mode in [1] + [0] * 200:
            code, payload = self.dev.call(ids.RECOVERY, struct.pack('<I', mode))
            if not mode and code == ids.S_BUSY:
                self.sim.advance(50)
                continue
            self.assertEqual(code, 0, mode)
            job, checked, image, content, total = struct.unpack('<5I', payload)
            self.assertEqual(bool(job), bool(mode))
            self.assertEqual(total, 839)
            if checked:
                return image, content
            self.sim.advance(50)
        self.fail('stock check never completed')

    @pytest.mark.gate  # multiple image and factory checks in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_verify_each_source(self):
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), self.os.read_bytes())
        self.assertEqual((self.recovery / 'content.sha256').read_bytes(), adopt.official_list())
        for path, data in adopt.OFFICIAL.items():
            blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
            self.assertTrue((self.root / 'content' / path).samefile(blob))
        (self.root / 'content' / path).unlink()
        blob.unlink()
        self.assertEqual(self.check(), (1, 0))

    @pytest.mark.gate  # multiple image and factory checks in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_never_replace_a_file_through_a_linked_parent(self):
        live = self.root / 'content/display'
        moved = self.root / 'content/user/display'
        live.rename(moved)
        live.symlink_to(moved)
        original = (moved / 'synth.svg').stat().st_ino
        self.assertEqual(self.check(), (1, 0))
        self.assertEqual((moved / 'synth.svg').stat().st_ino, original)
        self.assertTrue(live.is_symlink())

    @pytest.mark.gate  # two checks of the image and factory set in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_an_unreadable_candidate_is_passed_over(self):
        self.assertEqual(self.check(), (1, 1))
        listing = self.recovery / 'content.sha256'
        path, data = next(iter(adopt.OFFICIAL.items()))
        blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
        live = self.root / 'content' / path
        live.unlink()  # the blob's other name
        live.write_bytes(data)
        for file in (self.recovery / 'os.ldr', listing, blob):
            file.chmod(0)
        self.assertEqual(self.check(), (1, 1))
        # Each was replaced from a later candidate: the library's OS, the pinned list, the live file.
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), self.os.read_bytes())
        self.assertEqual(listing.read_bytes(), adopt.official_list())
        self.assertEqual(blob.read_bytes(), data)

    @pytest.mark.gate
    @pytest.mark.uses('host/sim/')
    def test_verified_backup_and_content_are_independent(self):
        self.assertEqual(self.check(), (1, 1))
        original = self.os.read_bytes()
        for path in self.library.glob('*/os.ldr'):
            path.unlink()
        (self.recovery / 'os.ldr').unlink()
        (self.recovery / 'backup.ldr').write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        self.assertEqual(self.check(), (0, 1))
        (self.recovery / 'backup.ldr').write_bytes(original)
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), original)


class ArchiveSetup(packs.PackSetup):
    """An original 1.2.1 archive (synthetic: OS image, FACTORY) waits in the inbox beside a library entry opxy-121
    that is not the original."""

    check = StockRecovery.check
    image = GOOD_OS

    def setUp(self):
        env = patch.dict(
            os.environ,
            {
                adopt.ENV: adopt.official_env(FACTORY, FACTORY['op1_factory.json']),
                'XYF_SIM_STOCK_OS': f'{hashlib.sha256(self.image).hexdigest()} {len(self.image)}',
            },
        )
        env.start()
        self.addCleanup(env.stop)
        super().setUp()
        self.sim.settle()

    def seeded(self):
        self.base = self.root / 'xy-forever'
        self.recovery = self.base / 'recovery'
        self.stock = self.base / 'firmware/opxy-121'
        self.os = (self.stock / 'os.ldr').read_bytes()
        self.archive = self.inbox / 'recovery-121.tfw'
        self.archive.write_bytes(firmware((1, 2, 1, 0), self.image))
        self.edited = self.root / 'content/samples/hat.wav'
        self.edited.parent.mkdir(exist_ok=True)
        self.edited.write_bytes(b'owner edit')

    def restart(self):
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect(startup_ready=True)
        self.sim.settle()

    def rejected(self):
        return [file.read_bytes() for file in self.recovery.glob('rejected-*.tfw')]


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class RecoveryImport(ArchiveSetup):
    @pytest.mark.gate  # multiple image and factory checks in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_another_installed_version_can_supply_all_the_factory_assets(self):
        self.archive.unlink()
        (self.inbox / 'newer.tfw').write_bytes(firmware())
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect(startup_ready=True)
        self.boot()
        # Remove both recovery records and the other image. Only the installed 1.2.6 list
        # and shared blobs can supply the factory set. The owner-edited live file stays put.
        listing = self.recovery / 'content.sha256'
        pin = self.base / 'pack-records/.stock-recovery/xyf-pack-v1.sha256'
        self.assertEqual(listing.read_bytes(), adopt.official_list(FACTORY))
        listing.unlink()
        pin.unlink()
        (self.base / 'firmware/opxy-126/os.ldr').unlink()
        self.assertEqual(self.check(), (0, 1))
        self.assertEqual(self.edited.read_bytes(), b'owner edit')
        self.assertEqual(listing.read_bytes(), adopt.official_list(FACTORY))
        self.assertEqual(pin.read_bytes(), listing.read_bytes())
        unchanged = listing.stat().st_ino, pin.stat().st_ino
        self.assertEqual(self.check(), (0, 1))
        self.assertEqual(unchanged, (listing.stat().st_ino, pin.stat().st_ino))

    @pytest.mark.gate  # multiple image and factory checks in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_wrong_explicit_archive_does_not_block_boot(self):
        wrong = firmware((1, 2, 6, 0))
        self.archive.write_bytes(wrong)
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect(startup_ready=True)
        self.boot()
        self.assertFalse(self.archive.exists())
        self.assertEqual(self.rejected(), [wrong])
        self.assertFalse((self.base / 'firmware/opxy-126').exists())
        self.assertEqual((self.stock / 'os.ldr').read_bytes(), self.os)

    @pytest.mark.gate  # multiple image and factory checks in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_repair_preserves_owner_files_and_replaces_damaged_blob(self):
        blob = self.base / 'blobs' / hashlib.sha256(packs.SAMPLE).hexdigest()
        blob.parent.mkdir(exist_ok=True)
        blob.write_bytes(b'damaged')
        blob.chmod(0o444)
        listing = (self.stock / 'content.sha256').read_bytes()
        self.boot()
        self.assertFalse(self.archive.exists())
        self.assertEqual((self.stock / 'os.ldr').read_bytes(), self.os)
        self.assertEqual((self.stock / 'content.sha256').read_bytes(), listing)
        self.assertEqual(self.edited.read_bytes(), b'owner edit')
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), GOOD_OS)
        self.assertEqual((self.recovery / 'content.sha256').read_bytes(), adopt.official_list(FACTORY))
        self.assertEqual(blob.read_bytes(), packs.SAMPLE)
        self.assertEqual(self.check(), (1, 1))

    @pytest.mark.gate  # a refused plan, then the same upload imported
    @pytest.mark.uses('host/sim/')
    def test_low_space_keeps_a_good_upload_for_the_next_start(self):
        self.sim.set('space', 1000)
        self.assertIn('Importing', self.stopped())
        self.assertTrue(self.archive.exists())
        self.assertEqual(self.rejected(), [])
        self.sim.set('space', -1)
        self.restart()
        self.boot()
        self.assertFalse(self.archive.exists())
        self.assertEqual(self.check(), (1, 1))


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class StockSpace(ArchiveSetup):
    image = image([(4, 0x11A00000, 4096, 0, bytes(4096)), (4, 0x80001000, 1 << 20, 0, bytes(1 << 20))], 0x11A00000)

    @pytest.mark.gate  # two starts
    @pytest.mark.uses('host/sim/')
    def test_a_new_stock_entry_needs_room_for_both_copies_of_its_os(self):
        self.stock.rename(self.base / 'outside-library')
        self.archive.rename(self.inbox / 'opxy-121.tfw')
        self.restart()
        self.sim.set('statfs_block_bytes', 4096)
        self.sim.set('statfs_free_blocks', (3 << 19) // 4096)  # one and a half copies
        self.sim.set('statfs_override', 1)
        self.assertIn('Importing', self.stopped())
        self.assertFalse((self.recovery / 'os.ldr').exists())  # refused before any write
        self.assertFalse(self.stock.exists())
        self.sim.set('statfs_free_blocks', (3 << 20) // 4096)
        self.restart()
        self.boot()
        for file in (self.recovery / 'os.ldr', self.stock / 'os.ldr'):
            self.assertEqual(file.read_bytes(), self.image)
