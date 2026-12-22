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

from xy_forever import device_jobs, device_settings, host_write
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document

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
        legacy = self.root / 'xy-forever/blobs' / hashlib.sha256(packs.SAMPLE).hexdigest()
        legacy.parent.mkdir(exist_ok=True)
        legacy.write_bytes(packs.SAMPLE)  # writable: replaced with a sealed copy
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
            blob = self.root / 'xy-forever/blobs' / key
            self.assertEqual((blob.read_bytes(), blob.stat().st_mode & 0o777), (data, 0o444))
        self.assertEqual((self.entry / 'content.sha256').read_text(), ''.join(refs))

    def test_startup_firmware_then_a_refused_copy_then_a_custom_startup(self):
        """One device, three starts: a pending firmware picked and started; another archive of it refused once, then
        out of the way; the firmware deleted with a custom one as the startup, which keeps the live content."""
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.assertFalse(self.entry.exists())
        self.assertTrue(self.file.exists())
        self.boot()
        for name, data in FACTORY.items():
            live = self.root / 'content' / name
            self.assertEqual(live.read_bytes(), data)
            self.assertTrue(live.samefile(self.root / 'xy-forever/blobs' / hashlib.sha256(data).hexdigest()))

        original = (self.entry / 'content.sha256').read_bytes()
        self.file.write_bytes(firmware(extra=[(packs.PREFIX + 'samples/new.wav', b'new')]))
        (self.library / 'mine').mkdir()
        (self.library / 'mine/os.ldr').write_bytes(GOOD_OS)
        (self.library / 'mine/manifest.json').write_bytes(firmware_document('Mine', '60358afdaa9b', 'custom', GOOD_OS))
        self.restart_menu()
        self.boot()  # installed: it starts as it did before
        self.assertIn('Firmware import failed, file set aside | renamed.tfw | %d\n' % ids.S_SHA, self.events())
        self.assertFalse(self.file.exists())
        self.assertTrue((self.inbox / 'renamed.tfw.failed').exists())
        self.assertEqual((self.entry / 'content.sha256').read_bytes(), original)

        self.restart_menu()
        self.assertEqual(self.pick('mine'), ids.S_OK)
        self.written('mine')
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.boot()
        self.assertFalse(self.entry.exists())
        for name, data in FACTORY.items():
            self.assertEqual((self.root / 'content' / name).read_bytes(), data)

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

    def test_one_copied_a_moment_before_the_start_is_imported(self):
        """The menu has not listed it yet: that is not a full library."""
        self.boot()  # nothing else is left to do at the next start
        copied = '/yaffs2/xy-forever/inbox/copied.tfw'
        self.assertEqual(host_write.put(self.dev, bytes(firmware((1, 1, 33, 1))), copied, say=lambda _: None), 0)
        self.boot()
        for name in 'opxy-126', 'opxy-1-1-33-1':
            self.assertEqual((self.library / name / 'os.ldr').read_bytes(), GOOD_OS)

    def test_a_setting_saved_after_the_copy_does_not_hide_it(self):
        """The setting's save closes the write window without listing the library: the copy in it still counts."""
        self.boot()
        copied = '/yaffs2/xy-forever/inbox/packs-1.tfw'
        self.assertEqual(host_write.put(self.dev, bytes(firmware((1, 1, 33, 1))), copied, say=lambda _: None), 0)
        self.assertEqual(device_settings.change(self.dev, 'saver', 'off'), 4)
        while device_settings.read(self.dev)[1]['saving']:
            self.sim.advance(50)
        self.boot()
        self.assertEqual((self.library / 'opxy-1-1-33-1/os.ldr').read_bytes(), GOOD_OS)

    def test_a_full_library_refuses_the_next_firmware_and_keeps_its_file(self):
        have = sum((entry / 'os.ldr').is_file() for entry in self.library.iterdir())
        for i in range(16 - have):
            mine = self.library / f'mine-{i}'
            mine.mkdir()
            (mine / 'os.ldr').write_bytes(GOOD_OS)
            (mine / 'manifest.json').write_bytes(firmware_document(f'Mine {i}', '60358afdaa9b', 'custom', GOOD_OS))
        self.restart_menu()
        self.assertEqual(self.stopped(), 'Firmware library full. Remove a firmware first.')
        self.assertFalse(self.entry.exists())
        self.assertEqual(self.file.read_bytes(), firmware())

    @pytest.mark.gate  # two firmware imports and a switch
    @pytest.mark.uses('host/sim/')
    def test_a_switch_links_every_factory_file_to_its_blob_again(self):
        """Kept: a factory file is left alone only while its live name and its blob are one file. From 1.2.6 to 1.1.33+1,
        which has the same samples: one renamed over another (still read-only), one damaged and one whose blob was lost,
        both blobs written anew by an import since. Each live name is its blob again. The row of unchanged files is looked
        up in A's table of blobs, where the simulator accepts no other file than yaffs's own search finds."""
        names = ('kick', 'snare', 'damaged', 'lost', *('same-%02d' % i for i in range(8)))
        extra = [(packs.PREFIX + 'samples/%s.wav' % n, n.encode() * 9) for n in names]
        self.file.write_bytes(firmware(extra=extra))
        (self.inbox / 'second.tfw').write_bytes(firmware((1, 1, 33, 1), extra=extra))
        live = lambda n: self.root / 'content/samples' / (n + '.wav')
        blob = lambda n: self.root / 'xy-forever/blobs' / hashlib.sha256(n.encode() * 9).hexdigest()
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.boot()
        live('kick').rename(live('old'))
        live('snare').rename(live('kick'))
        live('damaged').chmod(0o644)
        live('damaged').write_bytes(b'other' * 9)
        live('damaged').chmod(0o444)
        for name in ('damaged', 'lost'):
            blob(name).unlink()
            blob(name).write_bytes(name.encode() * 9)
            blob(name).chmod(0o444)
        self.assertEqual(self.pick('opxy-1-1-33-1'), ids.S_OK)
        self.written('opxy-1-1-33-1')
        before = self.sim.status()['object_stats']
        self.boot()
        self.assertGreaterEqual(self.sim.status()['object_stats'] - before, 1)  # asked for from the 8th in a row
        for name in names:
            with self.subTest(name):
                self.assertEqual(live(name).read_bytes(), name.encode() * 9)
                self.assertTrue(live(name).samefile(blob(name)))

    def events(self):
        return (self.root / 'xy-forever/log/menu.txt').read_text()

    def test_refused_archives_are_passed_over(self):
        """One start: each archive that can never import is set aside with its status, and the good one is imported."""
        conflicting = firmware((1, 2, 7, 0))
        struct.pack_into('<H', conflicting, 0x114, 5)  # the inner header names another version
        bad = {
            'pack.tfw': (
                firmware((1, 2, 2, 0), extra=[(packs.PREFIX + 'dlc/test/manifest.json', b'no')]),
                ids.S_REFUSED,
            ),
            'user.tfw': (firmware((1, 2, 3, 0), extra=[(packs.PREFIX + 'user/forbidden', b'no')]), ids.S_REFUSED),
            'version.tfw': (conflicting, ids.S_IMAGE),
            'os.tfw': (firmware((1, 2, 4, 0), image=b'bad image' * 100), ids.S_IMAGE),
            'short.tfw': (firmware((1, 2, 5, 0))[:1000], ids.S_IMAGE),
        }
        before = {p.name for p in self.library.iterdir()}
        for name, (data, _) in bad.items():
            (self.inbox / name).write_bytes(data)
        self.restart_menu()
        self.boot()
        events = self.events()
        for name, (data, status) in bad.items():
            self.assertFalse((self.inbox / name).exists(), name)
            self.assertEqual((self.inbox / (name + '.failed')).read_bytes(), data, name)
            self.assertIn('Firmware import failed, file set aside | %s | %d\n' % (name, status), events)
        self.assertEqual({p.name for p in self.library.iterdir()}, before | {'opxy-126'})
        self.assertFalse((self.root / 'content/dlc/test').exists() or (self.root / 'content/user/forbidden').exists())

    def test_low_space_keeps_the_archive_and_a_duplicate_restores_a_missing_blob(self):
        again = firmware(extra=[(packs.PREFIX + 'samples/own.wav', b'only in 1.2.6')])
        self.file.write_bytes(again)
        self.boot()  # migrate the original content first
        original = {p.name: (p.stat().st_ino, p.read_bytes()) for p in self.entry.iterdir()}
        later = self.inbox / 'later.tfw'
        later.write_bytes(firmware((1, 2, 5, 0)))
        self.restart_menu()
        self.sim.set('space', 100000)
        self.boot()
        self.assertIn('Firmware import failed, file kept | later.tfw | %d\n' % ids.S_TOO_LARGE, self.events())
        self.assertTrue(later.exists())
        self.assertFalse((self.library / 'opxy-125').exists())

        self.sim.set('space', -1)
        blob = self.root / 'xy-forever/blobs' / hashlib.sha256(b'only in 1.2.6').hexdigest()
        blob.unlink()
        self.file.write_bytes(again)
        self.restart_menu()
        self.boot()
        self.assertTrue((self.library / 'opxy-125').exists())
        self.assertEqual((blob.read_bytes(), blob.stat().st_mode & 0o777), (b'only in 1.2.6', 0o444))
        self.assertEqual({p.name: (p.stat().st_ino, p.read_bytes()) for p in self.entry.iterdir()}, original)
        self.assertFalse(later.exists() or self.file.exists())
        self.assertFalse(list((self.root / resume.TMP).glob('pkg-r-*')))

    def test_a_refused_startup_stops_the_plan_and_stays_queued(self):
        self.file.write_bytes(firmware(image=b'bad image' * 100))
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.assertIn('Failed: Importing OP-XY 1.2.6', self.stopped())
        self.assertTrue(self.file.exists())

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

    @pytest.mark.gate  # one more boot
    @pytest.mark.uses('host/sim/')
    def test_the_first_import_makes_a_damaged_blob_again(self):
        """Saving the factory files before the first import: a blob with the wrong bytes or size under a live file's
        hash is made again from that file."""
        found = {'op1_factory.json': (self.root / 'content/op1_factory.json').read_bytes(), 'samples/kept.wav': b'kept'}
        rows = []
        for path, data in sorted(found.items()):
            live = self.root / 'content' / path
            live.parent.mkdir(exist_ok=True)
            live.write_bytes(data)
            key = hashlib.sha256(data).hexdigest()
            rows.append(f'{key}  {path}\n')
            blob = self.root / 'xy-forever/blobs' / key
            blob.parent.mkdir(exist_ok=True)
            blob.write_bytes(bytes(len(data)) if path == 'samples/kept.wav' else data[:-1])
            blob.chmod(0o444)
        (self.library / 'opxy-121/content.sha256').write_text(''.join(rows))
        self.restart_menu()
        self.boot()
        self.assertTrue(self.entry.is_dir())
        self.assertEqual((self.root / 'xy-forever/content-official/managed.sha256').read_text(), ''.join(rows))
        for path, data in found.items():
            live = self.root / 'content' / path
            blob = self.root / 'xy-forever/blobs' / hashlib.sha256(data).hexdigest()
            self.assertEqual((live.read_bytes(), blob.stat().st_mode & 0o777), (data, 0o444))
            self.assertTrue(live.samefile(blob))

    @pytest.mark.gate  # three restarts
    def test_a_firmware_to_import_is_not_one_that_stays(self):
        """No default, 1.2.6 picked but still to be imported, the stock copy marked. With 1.2.1's image gone nothing is
        deleted (the import may fail); with it back the plan deletes the copy, imports and starts."""
        for slot in (self.root / 'xy-forever').glob('state-*.json'):
            slot.unlink()
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.save('delete', 'opxy-121-stock', (self.saved()[0], 'opxy-121-stock'))
        image, aside = self.library / 'opxy-121/os.ldr', self.root.parent / 'aside'
        image.rename(aside)
        self.restart_menu()
        self.assertEqual(self.stopped(), "Can't delete the last remaining firmware!")
        self.assertTrue((self.library / 'opxy-121-stock/os.ldr').exists())
        self.assertFalse(self.entry.exists())
        aside.rename(image)
        self.restart_menu()
        self.boot()
        self.assertFalse((self.library / 'opxy-121-stock').exists())
        self.assertTrue((self.entry / 'os.ldr').exists())

    def test_delete_pending_without_import(self):
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.boot()
        self.assertFalse(self.file.exists())
        self.assertFalse(self.entry.exists())

    @pytest.mark.gate  # multiple boots and repeated import of the same release
    @pytest.mark.uses('host/sim/')
    def test_delete_and_reimport_without_startup(self):
        self.assertEqual(self.change('delete', 'opxy-121'), ids.S_REFUSED)
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.boot()
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.converge()
        self.until(lambda: self.report().get('state') == 0, 'no startup')
        self.assertTrue((self.library / 'opxy-121').exists())
        self.assertFalse(self.entry.is_dir())
        self.assertEqual(json.loads((self.root / packs.CONFIG).read_bytes())['desired']['base'], '')
        self.file.write_bytes(firmware())
        self.restart_menu()
        self.converge()
        self.until(lambda: self.report().get('state') == 0, 'no startup after reinstall')
        self.assertEqual((self.entry / 'os.ldr').read_bytes(), GOOD_OS)

    @pytest.mark.gate  # multiple boots and repeated import of the same release
    @pytest.mark.uses('host/sim/')
    def test_reinstall_missing_stock_baseline(self):
        (self.library / 'opxy-121').rename(self.library.parent / 'outside-library')
        self.file.write_bytes(firmware((1, 2, 1, 0)))
        self.restart_menu()
        self.boot()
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
        self.boot()
        self.assertEqual((baseline / 'managed.sha256').read_bytes(), expected)
        self.assertFalse(self.file.exists())
        self.assertFalse((self.root / packs.CONFIG).exists())  # an import alone saves no setting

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
        (next((self.root / resume.TMP).glob('pkg-r-*')) / 'asset.part').write_bytes(b'cut')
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
