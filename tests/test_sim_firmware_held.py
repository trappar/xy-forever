"""An official firmware's .tfw unpacks only what the OP-XY does not hold: its other files are matched by the ZIP
directory (path, size, CRC-32) with the official list or another firmware's, and never read."""

import hashlib
import os
import shutil
import struct
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

import pytest
import test_sim_adopt as adopt
import test_sim_firmware_import as imports
import test_sim_pack_import as packs
from test_sim_firmware_import import FACTORY
from test_sim_stock_recovery import ArchiveSetup, OfficialSetup
from test_sound_pack_archive import package
from test_tfw import container
from test_tfw_os import GOOD_OS, GOOD_VERSION, OS, VERSION

from xy_forever import firmware_tfw
from xy_forever.usb_proto import ids


def sha256(data):
    return hashlib.sha256(data).hexdigest()


LARGE = 'samples/long.wav'


def archive(files, damaged=(), version=(1, 2, 6, 0), others=()):
    """A firmware .tfw of these factory files; the damaged ones' packed bytes are wrong (the directory is not). others:
    rows outside the factory folder."""
    names = {packs.PREFIX + path: data for path, data in files.items()}
    plain = bytearray(package([(OS, GOOD_OS), (VERSION, GOOD_VERSION), *others, *names.items()]))
    for path in damaged:
        name = (packs.PREFIX + path).encode()
        plain[plain.index(name) + len(name)] ^= 0xFF
    data = bytearray(container(bytes(plain)))
    data[0x44] = 1
    for offset in (8, 0x110):
        struct.pack_into('<4H', data, offset, *version)
    return bytes(data)


def next_start():
    """An OP-XY that leaves an upload to the next start, as a refused import does: it stays queued."""
    return patch.object(firmware_tfw, '_unpack', return_value=(False, '', False))


@pytest.mark.gate
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class Held(OfficialSetup):
    events = imports.FirmwareInbox.events

    def setUp(self):
        marks = sorted(
            (sha256(path.encode())[:8], zlib.crc32(data) ^ int(sha256(data)[:8], 16))
            for path, data in self.files.items()
        )  # target/content/official_marks.hpp
        change = patch.dict(os.environ, {'XYF_SIM_OFFICIAL_MARKS': ''.join('%08x ' % mark for _, mark in marks)})
        change.start()
        self.addCleanup(change.stop)
        super().setUp()
        (self.inbox / 'test.tfw').unlink()

    def blob(self, data):
        return self.base / 'blobs' / sha256(data)

    def hold(self):
        """The recovery copy's list and blobs, as a stock check leaves them."""
        self.recovery.mkdir(exist_ok=True)
        (self.recovery / 'content.sha256').write_bytes(adopt.official_list(self.files))
        (self.base / 'blobs').mkdir(exist_ok=True)
        for data in set(self.files.values()):
            self.blob(data).write_bytes(data)
            self.blob(data).chmod(0o444)

    def add(self, data):
        (self.inbox / 'new.tfw').write_bytes(data)
        self.menu_again(startup_ready=True)
        self.boot()

    def entry(self, name, files):
        entry = self.library / name
        self.assertEqual((entry / 'os.ldr').read_bytes(), GOOD_OS)
        self.assertEqual((entry / 'content.sha256').read_bytes(), adopt.official_list(files))
        for path, data in files.items():
            blob = self.blob(data)
            self.assertEqual((blob.read_bytes(), blob.stat().st_mode & 0o777), (data, 0o444), path)
        self.assertFalse((self.inbox / 'new.tfw').exists())

    def test_only_what_is_not_held_is_unpacked(self):
        self.hold()
        missing, writable = self.files['samples/even.wav'], self.files['display/synth.svg']
        for data in missing, writable:  # nor in content/, which the first import adopts
            for path in self.files:
                if self.files[path] == data:
                    (self.root / 'content' / path).unlink()
        self.blob(missing).unlink()
        self.blob(writable).chmod(0o644)
        # As a cut leaves the first import between the catalog's two links: the saved one made, the live one not.
        catalog, saved = self.blob(self.files['op1_factory.json']), self.base / 'content-official/op1_factory.json'
        saved.parent.mkdir(exist_ok=True)
        saved.unlink(missing_ok=True)
        names = [str(path.relative_to(self.root)) for path in (catalog, saved)]
        self.assertTrue(self.sim.control('hardlink ' + ' '.join(names))['ok'])
        wanted = {**self.files, 'presets/synth/init.json': b'{"synth": 2}', 'samples/new.wav': b'new'}
        alike = {'samples/aed.wav': b'one', 'samples/gbh.wav': b'two'}  # the same firmware_name_key
        wanted.update(alike)
        short = [('firmware/', b''), ('a.txt', b'not a factory file')]  # shorter than the factory folder's name
        self.add(archive(wanted, damaged=[LARGE, 'op1_factory.json'], others=short))
        self.entry('opxy-126', wanted)
        self.assertTrue(saved.samefile(catalog))
        self.assertTrue((self.root / 'content/op1_factory.json').samefile(catalog))
        # A later release: the file only 1.2.6 brought is held too; one with its path and size but other bytes is not.
        # Damaged stored files, one listed and cut short, one left over with other bytes, get the archive's.
        later = {**wanted, 'presets/synth/init.json': b'{"synth": 3}'}
        for path, damage in ('samples/even.wav', b''), ('presets/synth/init.json', b'{"synth": 0}'):
            blob = self.blob(later[path])
            if blob.exists():
                blob.chmod(0o644)
            blob.write_bytes(damage)
            blob.chmod(0o444)
        self.add(archive(later, damaged=[LARGE, 'samples/new.wav', *alike], version=(1, 2, 7, 0)))
        self.entry('opxy-127', later)

    def test_an_unreadable_file_is_replaced_and_a_wrong_copy_is_not_stored(self):
        self.hold()
        new = b'new' * 99
        wanted = {**self.files, 'samples/new.wav': new}
        blob = self.blob(new)  # in no list, so read only when its member's turn comes
        blob.write_bytes(new)
        blob.chmod(0o444)
        before = blob.stat().st_ino
        self.sim.set('read_fault_kind', 3)
        self.sim.set('read_fault', 1)
        self.add(archive(wanted))
        self.entry('opxy-126', wanted)
        self.assertNotEqual(blob.stat().st_ino, before)
        # The copy reads back wrong: the import ends, the stored file stays as it was, and the next start imports.
        newer = {**wanted, 'samples/newer.wav': b'newer' * 99}
        blob = self.blob(newer['samples/newer.wav'])
        blob.write_bytes(b'damaged')
        blob.chmod(0o444)
        self.sim.set('read_fault_kind', 4)
        self.sim.set('read_fault', 1)
        self.add(archive(newer, version=(1, 2, 7, 0)))
        self.assertFalse((self.library / 'opxy-127').exists())
        self.assertEqual(blob.read_bytes(), b'damaged')
        self.assertTrue((self.inbox / 'new.tfw').exists())
        self.menu_again(startup_ready=True)
        self.boot()
        self.entry('opxy-127', newer)

    def test_a_blob_that_is_a_link_to_its_file_is_used(self):
        """Its file is the live one (an import leaves a pack's files so): A links to that file."""
        (self.base / 'blobs').mkdir(exist_ok=True)
        for name, path in {sha256(data): path for path, data in self.files.items()}.items():
            self.assertEqual(self.sim.control('hardlink content/%s xy-forever/blobs/%s' % (path, name)), {'ok': True})
            (self.root / 'content' / path).chmod(0o444)
        self.add(archive(self.files))
        self.entry('opxy-126', self.files)

    def test_a_folder_at_a_blob_s_name_is_refused(self):
        """The factory files are not saved and the archive waits."""
        for data in self.files.values():
            (self.base / 'blobs' / sha256(data)).mkdir(parents=True, exist_ok=True)
        (self.inbox / 'new.tfw').write_bytes(archive(self.files))
        self.menu_again(startup_ready=True)
        self.boot(shown=False)  # no step ran
        self.assertIn('Factory content not saved: | firmware uploads stay queued', self.events())
        self.assertTrue((self.inbox / 'new.tfw').exists())

    def test_an_owner_s_edited_file_costs_only_itself(self):
        """No official list then: the first import's adoption lists the files as found."""
        (self.root / 'content/samples/even.wav').write_bytes(b'mine')
        self.add(archive(self.files, damaged=[LARGE, 'op1_factory.json']))
        self.entry('opxy-126', self.files)
        self.assertEqual(self.blob(b'mine').read_bytes(), b'mine')

    def test_without_any_list_every_file_is_unpacked(self):
        self.hold()
        for listing in self.base.rglob('*.sha256'):
            listing.unlink()
        self.add(archive(self.files))
        self.entry('opxy-126', self.files)

    def test_a_damaged_file_that_is_needed_is_refused(self):
        self.add(archive({**self.files, 'samples/new.wav': b'new' * 99}, damaged=['samples/new.wav']))
        self.assertFalse((self.library / 'opxy-126').exists())
        self.assertTrue((self.inbox / 'new.tfw.failed').exists())
        self.assertRegex(self.events(), r'file set aside \| new.tfw \| (%d|%d)\n' % (ids.S_CRC, ids.S_IMAGE))


@pytest.mark.gate
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class SameSizeEdit(ArchiveSetup):
    """The original 1.2.1 while the only content list names an owner's edit of the original's size: its blob is held
    and intact, but it is not the archive's file."""

    pick = imports.FirmwareInbox.pick
    written = imports.FirmwareInbox.written

    def seeded(self):
        super().seeded()
        self.edit = bytes(len(packs.SAMPLE))
        self.edited.write_bytes(self.edit)
        self.aside = self.base / 'edited-121/samples'

    def add(self, name):
        self.archive.rename(self.inbox / name)
        self.menu_again(startup_ready=True)
        self.boot()
        self.assertEqual(self.failed(), {})
        self.assertFalse((self.inbox / name).exists())
        self.assertEqual((self.recovery / 'content.sha256').read_bytes(), adopt.official_list(FACTORY))

    def kept_aside(self):
        self.assertEqual(self.edited.read_bytes(), FACTORY['samples/hat.wav'])
        self.assertEqual((self.aside / 'hat.wav').read_bytes(), b'there before')
        self.assertEqual((self.aside / 'hat.wav.2').read_bytes(), self.edit)
        self.assertEqual(len(list(self.aside.iterdir())), 2)

    def original(self):
        for listing in self.stock / 'content.sha256', self.base / 'content-official/managed.sha256':
            self.assertEqual(listing.read_bytes(), adopt.official_list(FACTORY))
        self.assertEqual((self.stock / 'os.ldr').read_bytes(), GOOD_OS)

    @pytest.mark.gate  # two imports, a switch each way and a boot after deletion
    def test_a_new_entry_lists_the_original(self):
        self.stock.rename(self.base / 'outside-library')
        self.aside.mkdir(parents=True)
        (self.aside / 'hat.wav').write_bytes(b'there before')
        self.add('opxy-121.tfw')
        self.original()
        # Nothing tells an owner's edit from an earlier release's file: 1.2.1 starts with its own, the other is aside,
        # also through a switch each way and the clean-up after a delete. A file already there stays.
        self.kept_aside()
        (self.inbox / 'newer.tfw').write_bytes(imports.firmware())
        self.menu_again(startup_ready=True)
        self.boot()
        for name in 'opxy-126', 'opxy-121':
            self.menu_again(startup_ready=True)
            self.assertEqual(self.pick(name), ids.S_OK)
            self.written(name)
            self.boot()
            self.kept_aside()
        self.menu_again(startup_ready=True)
        self.save('delete', 'opxy-126', (self.saved()[0], 'opxy-126'))
        self.boot()
        self.assertFalse((self.base / 'firmware/opxy-126').exists())
        self.kept_aside()

    @pytest.mark.gate  # two cut, resume and boot sequences, with and without the entry
    def test_a_cut_while_an_edit_is_kept_leaves_one_copy(self):
        """A cut between the edits kept and the new entry: right after the old one left the library, or without one
        right after the last edit is kept."""
        self.stop_and_copy(self.root, self.root.parent / 'before')
        for gone in False, True:
            with self.subTest(no_entry=gone):
                self.stop_and_copy(self.root.parent / 'before', self.root)
                if gone:
                    self.stock.rename(self.base / 'outside-library')
                self.archive.rename(self.inbox / 'opxy-121.tfw')
                self.menu_again(startup_ready=True)
                cuts = self.sim.status()['cuts']
                self.sim.set('hold_clock', 1)
                self.addCleanup(self.sim.set, 'hold_clock', 0)
                self.held(self.converge)
                now = (lambda: (self.aside / 'hat.wav').exists()) if gone else (lambda: not self.stock.exists())
                step = 50  # well before it, then one storage operation of A at a time
                while not now():
                    self.sim.set('hold_after', step)
                    step = 1
                    self.sim.set('hold_clock', 0)
                    self.sim.until(lambda: self.sim.status()['hold_after'] < 0, 'the next operation', 10000)
                self.assertTrue((self.inbox / 'opxy-121.tfw').exists() and not self.stock.exists())
                self.sim.set('cut_after', 1)
                self.sim.set('hold_after', 0)
                self.sim.until(lambda: self.sim.status()['cuts'] > cuts, 'the cut', 10000)
                self.sim.set('cut_after', 0)
                self.menu_again(startup_ready=True)
                # After a cut the progress dots can start over once: not checked here.
                # The menu's start goes on with the cut plan by itself; the boot after it finds nothing left to do.
                self.sim.until(lambda: not (self.inbox / 'opxy-121.tfw').exists(), 'the import', 30000)
                with patch.object(self, 'dots', return_value='the plan done, its dots never back'):
                    self.boot(shown=False)
                self.original()
                copies = {f.name for f in self.base.glob('edited-121/**/*') if f.is_file()}
                self.assertEqual(copies, {'op1_factory.json', 'hat.wav'} if gone else {'op1_factory.json'})
                if gone:
                    self.assertEqual(self.edited.read_bytes(), FACTORY['samples/hat.wav'])
                else:
                    self.assertEqual((self.edited.read_bytes(), self.edited.stat().st_nlink), (self.edit, 1))

    def stop_and_copy(self, source, target):
        """A copy that keeps two names of one file one file."""
        shutil.rmtree(target, ignore_errors=True)
        seen = {}
        for folder, _, names in os.walk(source):
            to = target / Path(folder).relative_to(source)
            to.mkdir(parents=True)
            for name in names:
                file = Path(folder) / name
                first = seen.setdefault(file.stat().st_ino, to / name)
                if first == to / name:
                    shutil.copy2(file, first)
                else:
                    os.link(first, to / name)

    def test_a_changed_entry_is_replaced(self):
        self.add('opxy-121.tfw')
        self.assertEqual(self.edited.read_bytes(), self.edit)
        self.original()

    def test_an_edit_is_kept_whole_while_the_menu_answers(self):
        """The menu log is read all through the copy: its replies never land in the bytes being copied."""
        answered = []

        def ask():
            for _ in range(3000):
                if self.aside.exists():
                    break
                self.sim.advance(1)
            self.sim.set('a_slow_ms', 20)  # so each step of the copy has its answer
            while not (self.aside / 'hat.wav').exists():
                answered.append(self.held(lambda: self.dev.menu_log(0))[0])
                self.assertLess(len(answered), 200)
            self.sim.set('a_slow_ms', 0)

        self.stock.rename(self.base / 'outside-library')
        self.archive.rename(self.inbox / 'opxy-121.tfw')
        self.menu_again(startup_ready=True)
        self.sim.set('a_slow_ms', 1)
        self.boot(during=ask)
        self.assertEqual(set(answered), {ids.S_OK})
        self.assertGreater(len(answered), 5)
        self.assertEqual((self.aside / 'hat.wav').read_bytes(), self.edit)

    def test_a_recovery_upload_is_kept(self):
        self.add('recovery-121.tfw')
        self.assertEqual((self.stock / 'os.ldr').read_bytes(), self.os)
        self.assertEqual(self.edited.read_bytes(), self.edit)
