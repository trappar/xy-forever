"""Firmware goes into the inbox intact. The boot plan owns extraction and library publication."""

import hashlib
import json
import shutil
import struct
import unittest

import pytest
import test_sim_job_recovery as recovery
import test_sim_pack_import as packs
import test_sim_startup as startup
import test_sim_stop_resume as resume
from test_sound_pack_archive import package
from test_tfw import container
from test_tfw_os import BOOTLOADER, GOOD_OS, GOOD_VERSION, OS, VERSION

from xy_forever import device_jobs
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document
from xyf_dev import sim

FACTORY = {'op1_factory.json': b'{}', 'samples/hat.wav': packs.SAMPLE, 'samples/hat2.wav': packs.SAMPLE}


def firmware(version=(1, 2, 6, 0), image=GOOD_OS, extra=()):
    members = [(OS, image), (VERSION, GOOD_VERSION), (BOOTLOADER, b'never applied')]
    members.extend((packs.PREFIX + key, value) for key, value in FACTORY.items())
    data = bytearray(container(package(members + list(extra))))
    data[0x44] = 1
    for offset in (8, 0x110):
        struct.pack_into('<4H', data, offset, *version)
    return data


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class FirmwareInbox(packs.PackSetup):
    pick = startup.Startup.pick
    written = startup.Startup.written

    def seeded(self):
        self.file = self.inbox / 'renamed.tfw'
        self.file.write_bytes(firmware())
        self.library = self.root / 'xy-forever/firmware'
        self.entry = self.library / 'opxy-126'

    def test_plain_import(self):
        self.assertFalse(self.entry.exists())
        self.boot()
        self.assertFalse(self.file.exists())
        self.assertTrue((self.inbox / 'test.tfw').exists())
        self.assertEqual((self.entry / 'os.ldr').read_bytes(), GOOD_OS)
        self.assertEqual(json.loads((self.entry / 'manifest.json').read_bytes())['version'], '1.2.6')
        self.assertEqual(
            sorted(p.name for p in self.entry.iterdir()),
            ['content.sha256', 'files.sha256', 'firmware.version', 'manifest.json', 'os.ldr'],
        )
        refs = []
        for path, data in sorted(FACTORY.items()):
            key = hashlib.sha256(data).hexdigest()
            refs.append(f'{key}  {path}\n')
            self.assertEqual((self.root / 'xy-forever/blobs' / key).read_bytes(), data)
        self.assertEqual((self.entry / 'content.sha256').read_text(), ''.join(refs))

    def test_select_before_import(self):
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.assertFalse(self.entry.exists())
        self.assertTrue(self.file.exists())
        self.boot()
        for name, data in FACTORY.items():
            live = self.root / 'content' / name
            self.assertEqual(live.read_bytes(), data)
            self.assertTrue(live.samefile(self.root / 'xy-forever/blobs' / hashlib.sha256(data).hexdigest()))

    def test_separate_pack_and_multiple_firmware_steps(self):
        (self.inbox / 'second.tfw').write_bytes(firmware((1, 1, 33, 1)))
        (self.inbox / 'copy.tfw').write_bytes(self.file.read_bytes())
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect()
        self.sim.settle()
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.boot()
        self.assertTrue((self.library / 'opxy-1-1-33-1/os.ldr').is_file())
        self.assertEqual(
            (self.entry / 'content.sha256').read_bytes(), (self.library / 'opxy-1-1-33-1/content.sha256').read_bytes()
        )
        self.assertTrue(self.live.is_dir())
        self.assertFalse(list(self.inbox.iterdir()))
        key = hashlib.sha256(packs.SAMPLE).hexdigest()
        self.assertTrue((self.live / 'samples/hand.wav').samefile(self.root / 'xy-forever/blobs' / key))
        self.assertEqual(self.saved(), ('fixture', None))

    def set_aside(self):
        """The upload the plan refused, passed over: it booted, the file waits as NAME.tfw.failed, the log says so."""
        self.boot()
        self.assertFalse(self.file.exists())
        self.assertFalse(self.entry.exists())
        self.assertIn('Firmware import failed, file set aside | %s' % self.file.name, self.events())
        return self.inbox / (self.file.name + '.failed')

    def events(self):
        return (self.root / 'xy-forever/log/menu.txt').read_text()

    def test_refuses_content_under_pack_and_user_roots(self):
        for name in ('dlc/test/manifest.json', 'user/forbidden'):
            data = firmware(extra=[(packs.PREFIX + name, b'no')])
            self.file.write_bytes(data)
            self.restart_menu()
            self.assertEqual(self.set_aside().read_bytes(), data)
            self.assertFalse((self.root / 'content' / name).exists())

    def test_conflicting_outer_version_does_not_claim_another_release(self):
        data = firmware()
        struct.pack_into('<H', data, 0x114, 5)
        self.file.write_bytes(data)
        self.set_aside()

    def test_writable_legacy_blob_replaced_with_sealed_copy(self):
        path = self.root / 'xy-forever/blobs' / hashlib.sha256(packs.SAMPLE).hexdigest()
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(packs.SAMPLE)
        self.boot()
        self.assertEqual(path.stat().st_mode & 0o777, 0o444)
        self.assertEqual(path.read_bytes(), packs.SAMPLE)

    def test_importing_again_restores_a_missing_blob(self):
        self.boot()
        original = {p.name: (p.stat().st_ino, p.read_bytes()) for p in self.entry.iterdir()}
        blob = self.root / 'xy-forever/blobs' / hashlib.sha256(packs.SAMPLE).hexdigest()
        blob.unlink()
        self.file.write_bytes(firmware())
        self.restart_menu()
        self.boot()
        self.assertEqual(blob.read_bytes(), packs.SAMPLE)
        self.assertEqual(blob.stat().st_mode & 0o777, 0o444)
        self.assertEqual({p.name: (p.stat().st_ino, p.read_bytes()) for p in self.entry.iterdir()}, original)
        self.assertFalse(self.file.exists())
        self.assertFalse(list((self.root / resume.TMP).glob('pkg-r-*')))

    def test_same_os_different_content_keeps_both_the_installed_entry_and_upload(self):
        self.boot()
        original = (self.entry / 'content.sha256').read_bytes()
        self.file.write_bytes(firmware(extra=[(packs.PREFIX + 'samples/new.wav', b'new')]))
        self.restart_menu()
        self.boot()
        self.assertTrue((self.inbox / 'renamed.tfw.failed').exists())
        self.assertEqual((self.entry / 'content.sha256').read_bytes(), original)

    def test_low_space_leaves_archive_for_retry(self):
        self.boot()  # migrate the original content first
        self.entry = self.library / 'opxy-125'
        self.file.write_bytes(firmware((1, 2, 5, 0)))
        self.restart_menu()
        self.sim.set('space', 100000)
        self.boot()
        self.assertIn('Firmware import failed, file kept | renamed.tfw', self.events())
        self.assertTrue(self.file.exists())
        self.assertFalse(self.entry.exists())
        self.sim.set('space', -1)
        self.boot()
        self.assertTrue(self.entry.exists())
        self.assertFalse(self.file.exists())

    def test_corrupt_ldr(self):
        self.file.write_bytes(firmware(image=b'bad image' * 100))
        self.set_aside()

    def test_a_cut_short_upload_is_passed_over_and_the_next_one_imported(self):
        good = self.file.read_bytes()
        self.file.write_bytes(good[:1000])
        (self.inbox / 'second.tfw').write_bytes(firmware((1, 1, 33, 1)))
        self.restart_menu()
        self.assertEqual(self.set_aside().read_bytes(), good[:1000])
        self.assertTrue((self.library / 'opxy-1-1-33-1/os.ldr').is_file())

    def test_a_refused_startup_stops_the_plan_and_stays_queued(self):
        self.file.write_bytes(firmware(image=b'bad image' * 100))
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.assertIn('Failed: Importing OP-XY 1.2.6', self.stopped())
        self.assertTrue(self.file.exists())

    def test_original_archive_of_an_edited_startup_stops_once(self):
        """The installed 1.2.1 set has the owner's own files: its original archive is refused, then out of the way."""
        self.boot()
        self.file.write_bytes(firmware((1, 2, 1, 0), image=sim.STOCK_OS.read_bytes()))
        self.restart_menu()
        self.assertIn('Failed: Importing a firmware', self.stopped())
        self.assertTrue((self.inbox / 'renamed.tfw.failed').exists())
        self.boot(shown=False)

    converge = resume.ImportStopResume.converge
    report = resume.ImportStopResume.report
    until = resume.ImportStopResume.until
    key = resume.ImportStopResume.key

    def restart_menu(self):
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect(startup_ready=True)
        self.sim.settle()

    def test_same_name_delete_does_not_remove_both_a_pack_and_firmware(self):
        pack = self.root / 'content/dlc/opxy-126'
        pack.mkdir(parents=True)
        (pack / 'manifest.json').write_text('{"folder":"opxy-126","name":"Unrelated"}')
        self.restart_menu()
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.assertIn('Pack and firmware share a name', self.stopped())
        self.assertTrue((pack / 'manifest.json').exists())
        self.assertTrue(self.file.exists())

    def test_resume_prunes_after_a_cut_between_directory_removal_and_collection(self):
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.boot()
        live = self.root / 'content/samples/hat.wav'
        blob = self.root / 'xy-forever/blobs' / hashlib.sha256(packs.SAMPLE).hexdigest()
        self.assertTrue(live.samefile(blob))
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        (self.root / resume.MARK).write_text(resume.PLAN_RUNNING)
        for entry in ('opxy-121', 'opxy-121-stock'):  # each has a set of its own: none needs the live files
            own = '%s  samples/own.wav\n' % hashlib.sha256(b'own').hexdigest()
            (self.library / entry / 'content.sha256').write_text(own)
        self.entry.rename(self.root / resume.TMP / 'pkg-v1-delete-test')
        self.restart_menu()
        self.until(lambda: not blob.exists(), 'orphaned blob removed')
        self.assertFalse(live.exists())
        self.assertFalse((self.root / 'content/op1_factory.json').exists())

    def test_deleting_the_managed_firmware_leaves_a_custom_startup_its_content(self):
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.boot()
        image = sim.STOCK_OS.read_bytes()
        (self.library / 'mine').mkdir()
        (self.library / 'mine/os.ldr').write_bytes(image)
        (self.library / 'mine/manifest.json').write_bytes(firmware_document('Mine', '60358afdaa9b', 'custom', image))
        self.restart_menu()
        self.assertEqual(self.pick('mine'), ids.S_OK)
        self.written('mine')
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.boot()
        self.assertFalse(self.entry.exists())
        for name, data in FACTORY.items():
            self.assertEqual((self.root / 'content' / name).read_bytes(), data)

    def test_delete_pending_without_import(self):
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.boot()
        self.assertFalse(self.file.exists())
        self.assertFalse(self.entry.exists())

    def test_delete_and_reimport_without_startup(self):
        self.save('delete', 'opxy-121', (self.saved()[0], 'opxy-121'))
        self.converge()
        self.until(lambda: self.report().get('state') == 0, 'no startup')
        self.assertFalse((self.library / 'opxy-121').exists())
        self.assertTrue(self.entry.is_dir())
        self.assertEqual(json.loads((self.root / packs.CONFIG).read_bytes())['desired']['base'], '')
        self.file.write_bytes(firmware((1, 2, 1, 0)))
        self.restart_menu()
        self.converge()
        self.until(lambda: self.report().get('state') == 0, 'no startup after reinstall')
        self.assertEqual((self.library / 'opxy-121/os.ldr').read_bytes(), GOOD_OS)
        baseline = self.root / 'xy-forever/content-official'
        expected = (self.library / 'opxy-121/content.sha256').read_bytes()
        for name in ('content.sha256', 'managed.sha256'):
            self.assertEqual((baseline / name).read_bytes(), expected)
        self.assertEqual((baseline / 'op1_factory.json').read_bytes(), FACTORY['op1_factory.json'])
        self.assertFalse(self.file.exists())
        # A cut between publishing the firmware folder and updating the overlay baseline.
        (baseline / 'managed.sha256').write_bytes(b'stale')
        self.file.write_bytes(firmware((1, 2, 1, 0)))
        self.restart_menu()
        self.converge()
        self.until(lambda: self.report().get('state') == 0, 'after interrupted baseline refresh')
        self.assertEqual((baseline / 'managed.sha256').read_bytes(), expected)
        self.assertFalse(self.file.exists())
        self.assertEqual(json.loads((self.root / packs.CONFIG).read_bytes())['desired']['base'], '')

    def test_a_change_waiting_for_its_owner_is_named(self):
        """A content journal whose source is gone waits for the owner's undo: PLAY says so, it does not spin."""
        shutil.copytree(self.library / 'opxy-121', self.library / 'gone')
        (self.root / recovery.JOURNAL).write_bytes(recovery.intent(self.root, 'gone', 'opxy-121'))
        shutil.rmtree(self.library / 'gone')
        self.restart_menu()
        self.assertEqual(self.stopped(), 'An earlier content change is not finished.')
        self.assertTrue((self.root / recovery.JOURNAL).exists())
        self.assertTrue(self.file.exists())

    def start_slow_import(self):
        rows = [(packs.PREFIX + f'samples/{i}.wav', packs.SAMPLE + bytes([i])) for i in range(64)]
        self.file.write_bytes(firmware(extra=rows))
        self.converge()
        self.sim.set('a_slow_ms', 20)

        def importing():
            code, status = device_jobs.job_status(self.dev)
            return code == ids.S_OK and status['detail'] == 'renamed.tfw' and status['steps'] >= 3

        self.until(importing, 'firmware import with working USB status')
        self.assertFalse(self.entry.exists())

    def test_stop_and_resume(self):
        self.start_slow_import()
        self.key(resume.STOP)
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.report().get('state') == 2, 'stopped')
        self.assertFalse(self.entry.exists())
        self.assertTrue(self.file.exists())
        progress = next((self.root / resume.TMP).glob('pkg-r-*.p0'))
        (progress.with_suffix('') / 'asset.part').write_bytes(b'cut')
        blob = self.root / 'xy-forever/blobs' / hashlib.sha256(packs.SAMPLE).hexdigest()
        blob.unlink()
        self.restart_menu()
        self.until(lambda: self.entry.exists() and not self.file.exists(), 'resumed')
        self.assertEqual(blob.read_bytes(), packs.SAMPLE)
        self.assertFalse((self.entry / 'asset.part').exists())
        self.assertEqual(len((self.entry / 'content.sha256').read_text().splitlines()), 67)

    def test_cut_and_resume(self):
        self.start_slow_import()
        cuts = self.sim.status()['cuts']
        self.sim.set('cut_after', 3)
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.sim.status()['cuts'] > cuts, 'cut')
        self.until(lambda: self.entry.exists() and not self.file.exists(), 'finished import')
        self.assertEqual(len((self.entry / 'content.sha256').read_text().splitlines()), 67)
