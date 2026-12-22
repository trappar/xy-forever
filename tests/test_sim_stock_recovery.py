"""Stock OS and factory data are verified and retained independently."""

import hashlib
import json
import os
import shutil
import struct
import unittest
from unittest.mock import patch

import pytest
import test_sim_adopt as adopt
import test_sim_pack_import as packs
from test_ldr import image
from test_sim_firmware_import import FACTORY, GOOD_OS, firmware

from xy_forever import device_jobs, menu_log, native_json
from xy_forever.usb_proto import ids


class OfficialSetup(packs.PackSetup):
    """OP-XY 1.2.1 in the library and its (synthetic) factory files in content/, two of them read in several pieces."""

    content_listed = False
    files = {
        **adopt.OFFICIAL,
        'samples/even.wav': bytes(reversed(range(256))) * 64,
        'samples/long.wav': bytes(range(256)) * 80 + b'end',
    }

    def setUp(self):
        for change in (
            patch.dict(adopt.OFFICIAL, self.files),
            patch.dict(os.environ, {adopt.ENV: adopt.official_env(self.files)}),
        ):
            change.start()
            self.addCleanup(change.stop)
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

    def restart(self):
        self.sim.control('power play')
        self.sim.wait_listening(30)
        self.dev = self.connect(startup_ready=True)
        self.sim.settle()


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class StockRecovery(OfficialSetup):
    @pytest.mark.gate  # two checks of the image and factory set in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_every_byte_of_a_large_file_is_checked_in_few_requests(self):
        self.assertEqual(self.check(), (1, 1))
        before = self.sim.status()['to_a']
        self.assertEqual(self.check(), (1, 1))
        # A read per 8 KiB, and a few requests per file and candidate (1 KiB reads: over 2,300 for the OS alone).
        size = len(self.os.read_bytes()) + sum(map(len, self.files.values()))
        checked = self.sim.status()['to_a'] - before
        self.assertLess(checked, size // 8192 + 100)
        self.assertGreater(device_jobs.job_status(self.dev)[1]['steps'], size // 8192)  # a waiting host sees it work
        data = self.files['samples/long.wav']
        blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
        # A missing blob is copied from the live file in 8 KiB reads and 4 KiB writes (at 1 KiB: 33 requests more).
        blob.unlink()
        self.assertEqual(self.check(), (1, 1))
        self.assertLess(self.sim.status()['to_a'] - before - 2 * checked, 105)
        self.assertEqual(blob.read_bytes(), data)
        kept = blob.stat()
        blob.chmod(0o644)
        with blob.open('r+b') as file:
            file.seek(8192)
            file.write(bytes([data[8192] ^ 1]))
        blob.chmod(0o444)
        os.utime(blob, ns=(kept.st_atime_ns, kept.st_mtime_ns))
        self.assertEqual(self.check(), (1, 0))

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

    @pytest.mark.gate  # two checks of the image and factory set in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_a_bad_blob_is_made_again_from_the_live_file(self):
        """Wrong bytes, the wrong size, writable, a mode links refuse: each is a sealed file with the right bytes again.
        A good one stays the file it is."""
        self.assertEqual(self.check(), (1, 1))
        paths = sorted(self.files)
        good, *bad = [self.base / 'blobs' / hashlib.sha256(self.files[p]).hexdigest() for p in paths]
        kept = good.stat().st_ino
        for number, (path, blob) in enumerate(zip(paths[1:], bad)):
            data = self.files[path]
            live = self.root / 'content' / path
            live.unlink()  # the blob's other name
            live.write_bytes(data)
            blob.chmod(0o644)
            if number % 4 < 2:
                blob.write_bytes(bytes(len(data)) if number % 4 else data[:-1])
            blob.chmod((0o444, 0o444, 0o644, 0o555)[number % 4])
        self.assertGreaterEqual(len(bad), 4)
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual(good.stat().st_ino, kept)
        for path, blob in zip(paths[1:], bad):
            self.assertEqual((blob.read_bytes(), blob.stat().st_mode & 0o777), (self.files[path], 0o444), path)
            self.assertEqual((self.root / 'content' / path).read_bytes(), self.files[path])

    @pytest.mark.gate  # five checks of the image and factory set in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_a_copy_that_goes_wrong_never_replaces_a_stored_file(self):
        """A byte changed on its way to the card, or a failed rename: the check ends as failed, no scratch is left, and
        the next check makes the blob again. A blob with the right bytes may be the only copy, so it keeps its name."""
        self.assertEqual(self.check(), (1, 1))
        path = 'samples/long.wav'
        data, live = self.files[path], self.root / 'content' / path
        blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
        wrong = bytes(len(data))
        live.unlink()  # the blob's other name
        live.write_bytes(data)

        def store(found, mode):
            blob.unlink(missing_ok=True)
            blob.write_bytes(found)
            blob.chmod(mode)

        def failed(fault, value=1):
            self.sim.set(fault, value)
            self.assertEqual(self.dev.call(ids.RECOVERY, struct.pack('<I', 1))[0], 0)
            for _ in range(200):
                self.sim.advance(50)
                code, job = device_jobs.job_status(self.dev)
                if code == 0 and job['phase'] >= 8:
                    break
            self.assertEqual(job['phase'], 9, fault)  # failed
            self.sim.settle()
            self.assertEqual(live.read_bytes(), after)
            self.assertEqual(list((self.base / 'tmp').glob('put-*')), [])

        after = data
        store(wrong, 0o444)
        failed('write_flip', 3)
        self.assertEqual(blob.read_bytes(), wrong)
        self.sim.set('rename_fault_kind', 1)
        failed('rename_fault')
        self.assertFalse(blob.exists())  # unlinked first: a bad blob's other names keep their file
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual(blob.read_bytes(), data)
        after = b'an edit'
        live.unlink()
        live.write_bytes(after)
        store(data, 0o644)
        failed('rename_fault')
        self.assertEqual(blob.read_bytes(), data)
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual((blob.read_bytes(), blob.stat().st_mode & 0o777), (data, 0o444))

    @pytest.mark.gate  # two checks of the image and factory set in one simulator session
    @pytest.mark.uses('host/sim/')
    def test_the_saved_catalog_makes_a_missing_blob_again(self):
        """Open-XY adds to the live catalog: the saved official copy is then the only one with the right bytes."""
        self.assertEqual(self.check(), (1, 1))
        name = 'op1_factory.json'
        live, saved = self.root / 'content' / name, self.base / 'content-official' / name
        data = live.read_bytes()
        blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
        for file in (live, blob, saved):
            file.unlink(missing_ok=True)
        live.write_bytes(b'{}')
        saved.parent.mkdir(exist_ok=True)
        saved.write_bytes(data)
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual((blob.read_bytes(), live.read_bytes()), (data, b'{}'))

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


def pieces(size):
    """size bytes, no two 4 KiB pieces alike."""
    return b''.join(struct.pack('<I', at * 2654435761 & 0xFFFFFFFF) for at in range(size // 4 + 1))[:size]


READ, BODY = 0x8000, 0x1000  # file_client.hpp stream_max, and the bodies A sends it in


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class LargeReads(OfficialSetup):
    """Files hashed in 32 KiB reads, each of eight 4 KiB bodies, the next one read while one is hashed."""

    LONG = 'a/long.wav'  # first in the list: its bodies are the check's first
    files = {
        **adopt.OFFICIAL,
        LONG: pieces(2 * READ + BODY + 1),
        **{'sizes/%06d' % size: pieces(size) for edge in (BODY, READ, 2 * READ) for size in (edge - 1, edge, edge + 1)},
        'sizes/0': b'',
        'sizes/1': b'x',
    }

    def faults(self):
        return self.sim.log.read_text(errors='replace').count('fault: read failed')

    @pytest.mark.gate  # one check of the factory set per body of a file
    @pytest.mark.uses('host/sim/')
    def test_every_size_and_every_piece_counts(self):
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual(self.check(), (1, 1))  # the blobs, now all made
        data = self.files[self.LONG]
        blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
        for body in range(1, len(data) // BODY + 3):  # each one, and the empty read at the end
            before, faults = blob.stat().st_ino, self.faults()
            self.sim.set('read_fault_kind', 3)
            self.sim.set('read_fault', body)
            self.assertEqual(self.check(), (1, 1), body)
            self.assertEqual(self.faults(), faults + 1)
            self.assertNotEqual(blob.stat().st_ino, before, body)  # not taken for good: made again
            self.assertEqual(blob.read_bytes(), data)
        for at in range(BODY - 1, len(data), BODY):  # one bit, in the blob and its live name
            for bit in 1, 0:
                blob.chmod(0o644)
                with blob.open('r+b') as file:
                    file.seek(at)
                    file.write(bytes([data[at] ^ bit]))
                blob.chmod(0o444)
                self.assertEqual(self.check(), (1, 1 - bit), at)

    @pytest.mark.gate  # a lost link needs a restart each time
    @pytest.mark.uses('host/sim/')
    def test_a_link_lost_within_a_read_ends_the_check(self):
        self.assertEqual(self.check(), (1, 1))
        data = self.files[self.LONG]
        blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
        for cut in 100, BODY - 1:
            self.assertEqual(self.dev.call(ids.RECOVERY, struct.pack('<I', 1))[0], 0)
            self.sim.set('cut_body', cut)
            for _ in range(200):
                self.sim.advance(50)
                code, job = device_jobs.job_status(self.dev)
                if code == 0 and job['phase'] >= 8:
                    break
            self.assertEqual(job['phase'], 9)  # failed, and the menu answers
            self.assertEqual(self.sim.status()['cut_body'], 0)
            self.assertEqual(blob.read_bytes(), data)
            self.restart()
            self.assertEqual(self.check(), (1, 1))


@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class Upgrade(OfficialSetup):
    """An OP-XY set up before stock recovery existed: saved settings, a content list and the saved official
    copy, no recovery folder."""

    def seeded(self):
        super().seeded()
        shutil.rmtree(self.recovery)
        saved = self.base / 'content-official'
        saved.mkdir(exist_ok=True)
        (saved / 'op1_factory.json').write_bytes((self.root / 'content/op1_factory.json').read_bytes())
        for file in (self.os.parent / 'content.sha256', saved / 'content.sha256', saved / 'managed.sha256'):
            file.write_bytes(adopt.official_list())
        (self.root / packs.CONFIG).write_bytes(native_json.config_document({'base': 'opxy-121'}))
        if 'cannot_succeed' in self.id():
            (self.root / 'content/display/synth.svg').unlink()
        if 'cannot_be_read' in self.id():
            unread = self.root / 'content/display/synth.svg'
            unread.chmod(0)
            self.addCleanup(unread.chmod, 0o644)
        if 'error' in self.id():
            (self.base / 'blobs').write_bytes(b'')  # no blob can be saved

    def check_ended(self, name):
        """This start's checks, once one left this file or folder in recovery/."""
        for _ in range(200):
            if (self.recovery / name).exists():
                self.sim.settle()
                return self.checks()
            self.sim.advance(50)
        self.fail('no check at the first menu')

    def checks(self):
        """The stock checks this start ran, from the menu log."""
        return len([x for x in menu_log.live(self.dev)[3] if '| stock recovery' in x])

    @pytest.mark.gate  # the first menu, then the next one
    @pytest.mark.uses('host/sim/')
    def test_the_first_menu_keeps_the_originals_once(self):
        self.assertEqual(self.check_ended('content.sha256'), 1)
        self.assertEqual((self.recovery / 'content.sha256').read_bytes(), adopt.official_list())
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), self.os.read_bytes())
        self.assertFalse((self.recovery / 'checked').exists())
        self.restart()
        self.assertEqual(self.checks(), 0)

    @pytest.mark.gate  # the first menu, the next one, then a boot
    @pytest.mark.uses('host/sim/')
    def test_a_check_that_cannot_succeed_never_repeats_or_stops_a_boot(self):
        self.assertEqual(self.check_ended('checked'), 1)
        self.assertFalse((self.recovery / 'content.sha256').exists())
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), self.os.read_bytes())
        self.restart()
        self.assertEqual(self.checks(), 0)
        self.assertEqual(self.screen(), [])  # no error: no line
        self.boot(shown=False)

    def screen(self):
        """Home's status lines about the copy, every start."""
        log = self.sim.log.read_text(errors='replace').splitlines()
        return [x.split('] menu: line: ', 1)[1] for x in log if '] menu: line: Recovery files' in x]

    def said(self):
        return [x.split(' | ', 1)[1] for x in menu_log.live(self.dev)[3] if 'stock recovery files not saved' in x]

    @pytest.mark.gate  # two starts with the check, one without
    @pytest.mark.uses('host/sim/')
    def test_an_error_is_tried_once_more_then_never_again(self):
        self.assertEqual(self.check_ended('retry'), 1)
        self.assertEqual(self.said(), ['error | 18 | the next start tries again'])
        self.assertEqual(self.screen(), adopt.UNSAVED[:1])
        self.restart()
        self.assertEqual(self.check_ended('checked'), 1)
        self.assertEqual(self.said(), ['error | 18 | not tried again'])
        self.assertEqual(self.screen(), adopt.UNSAVED)
        self.assertFalse((self.recovery / 'retry').exists())
        self.restart()
        self.assertEqual(self.checks(), 0)
        self.client_check_changes_nothing('checked')

    def client_check_changes_nothing(self, mark):
        """A client's check that an error ends (boot.recovery): the same mark, no line, no promise in the log."""
        marks = lambda: [name for name in ('retry', 'checked') if (self.recovery / name).exists()]
        screen, said = self.screen(), self.said()
        self.assertEqual((marks(), self.dev.call(ids.RECOVERY, struct.pack('<I', 1))[0]), ([mark], 0))
        self.sim.until(lambda: self.said() != said, 'the check ended')
        self.sim.settle()
        self.assertEqual((marks(), self.screen()), ([mark], screen))
        self.assertEqual(self.said(), [*said, 'error | 18'])

    @pytest.mark.gate  # two starts with the check
    @pytest.mark.uses('host/sim/')
    def test_a_factory_file_that_cannot_be_read_is_tried_once_more(self):
        self.assertEqual(self.check_ended('retry'), 1)
        self.assertEqual(self.said(), ['error | 5 | the next start tries again'])
        (self.root / 'content/display/synth.svg').chmod(0o644)
        self.restart()
        self.assertEqual(self.check_ended('content.sha256'), 1)
        self.assertFalse((self.recovery / 'retry').exists() or (self.recovery / 'checked').exists())
        self.assertEqual(self.screen(), adopt.UNSAVED[:1])

    @pytest.mark.gate  # two starts with the check
    @pytest.mark.uses('host/sim/')
    def test_an_error_gone_at_the_next_start_leaves_the_copy(self):
        self.assertEqual(self.check_ended('retry'), 1)
        self.client_check_changes_nothing('retry')
        (self.base / 'blobs').unlink()
        self.restart()
        self.assertEqual(self.check_ended('content.sha256'), 1)
        self.assertEqual((self.recovery / 'content.sha256').read_bytes(), adopt.official_list())
        self.assertFalse((self.recovery / 'retry').exists() or (self.recovery / 'checked').exists())
        self.assertEqual(self.screen(), adopt.UNSAVED[:1])


class ArchiveSetup(packs.PackSetup):
    """An original 1.2.1 archive (synthetic: OS image, FACTORY) waits in the inbox beside a library entry opxy-121
    that is not the original."""

    check, restart = OfficialSetup.check, OfficialSetup.restart
    image = GOOD_OS
    content_listed = False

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

    def failed(self):
        return {file.name: file.read_bytes() for file in self.inbox.glob('*.failed')}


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
        self.assertEqual(self.failed(), {'recovery-121.tfw.failed': wrong})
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

    @pytest.mark.gate  # two boots that cannot import it, then the same upload imported
    @pytest.mark.uses('host/sim/')
    def test_low_space_keeps_a_good_upload_for_the_next_start(self):
        self.restart()
        self.edited.chmod(0)
        self.boot(shown=False)  # the factory content cannot be saved, so nothing is imported yet
        self.assertFalse((self.base / 'content-official/managed.sha256').exists())
        self.assertTrue(self.archive.exists())
        self.edited.chmod(0o644)
        self.restart()
        self.sim.set('statfs_block_bytes', 4096)
        self.sim.set('statfs_free_blocks', 8)
        self.sim.set('statfs_override', 1)
        self.boot()  # its firmware is the startup one: the installed entry starts all the same
        self.assertTrue(self.archive.exists())
        self.assertEqual(self.failed(), {})
        self.sim.set('statfs_override', 0)
        self.restart()
        self.boot()
        self.assertFalse(self.archive.exists())
        self.assertEqual(self.check(), (1, 1))

    @pytest.mark.gate  # a changed list, then a damaged record, then nothing left to repair
    @pytest.mark.uses('host/sim/')
    def test_adding_the_original_as_firmware_replaces_a_damaged_or_changed_entry(self):
        added = self.inbox / 'opxy-121.tfw'
        self.archive.rename(added)
        archive = added.read_bytes()

        def add():
            if not added.exists():
                added.write_bytes(archive)
            self.restart()
            self.boot()
            self.assertFalse(added.exists())
            self.assertEqual((self.stock / 'os.ldr').read_bytes(), GOOD_OS)
            self.assertEqual((self.stock / 'content.sha256').read_bytes(), adopt.official_list(FACTORY))
            return self.stock.stat().st_ino

        self.assertNotEqual(self.os, GOOD_OS)
        first = add()
        # The owner's edit was in the entry's list. It stays in place, now an ordinary file no switch replaces.
        self.assertEqual((self.edited.read_bytes(), self.edited.stat().st_nlink), (b'owner edit', 1))
        self.assertTrue(self.edited.stat().st_mode & 0o200)
        listing = self.stock / 'content.sha256'
        baseline = self.base / 'content-official/managed.sha256'
        # An edit another firmware's file replaced: only its blob is left.
        older = b'older edit'
        name = hashlib.sha256(older).hexdigest()
        blob = self.base / 'blobs' / name
        blob.write_bytes(older)
        blob.chmod(0o444)
        changed = ''.join(
            f'{name}  samples/hat2.wav\n' if line.endswith('hat2.wav\n') else line
            for line in listing.read_text().splitlines(True)
        )
        listing.write_text(changed)
        baseline.write_text(changed)
        second = add()
        self.assertNotEqual(first, second)
        self.assertEqual((self.base / 'edited-121/samples/hat2.wav').read_bytes(), older)
        self.assertEqual((self.root / 'content/samples/hat2.wav').read_bytes(), packs.SAMPLE)
        self.assertEqual(self.edited.read_bytes(), b'owner edit')
        baseline.write_bytes(b'stale')  # a cut after the entry was published, before its baseline
        self.assertEqual(add(), second)  # intact: left as it is
        self.assertEqual(baseline.read_bytes(), listing.read_bytes())

    @pytest.mark.gate  # a start whose only 1.2.1 has an unreadable record
    @pytest.mark.uses('host/sim/')
    def test_adding_the_original_as_firmware_replaces_an_unreadable_record(self):
        self.archive.rename(self.inbox / 'opxy-121.tfw')
        shutil.rmtree(self.base / 'firmware/opxy-121-stock', ignore_errors=True)
        (self.stock / 'os.ldr').write_bytes(GOOD_OS)
        (self.stock / 'content.sha256').write_bytes(adopt.official_list(FACTORY))
        record = self.stock / 'manifest.json'
        record.write_bytes(b'{')
        self.restart()
        while (code := device_jobs.converge(self.dev, 1)[0]) == ids.S_BUSY:
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)
        for _ in range(200):
            if record.read_bytes() != b'{':
                break
            self.sim.advance(50)
        self.assertEqual(json.loads(record.read_bytes())['kind'], 'official')

    @pytest.mark.gate  # one import stopped between the two renames, one resumed
    @pytest.mark.uses('host/sim/')
    def test_a_replacement_cut_after_the_old_entry_left_ends_at_the_next_start(self):
        self.archive.rename(self.inbox / 'opxy-121.tfw')
        self.stock.rename(self.base / 'tmp/pkg-v1-delete-7')
        self.restart()
        self.boot()
        self.assertEqual((self.stock / 'os.ldr').read_bytes(), GOOD_OS)
        self.sim.until(lambda: not list((self.base / 'tmp').glob('pkg-v1-delete-*')), 'the cleanup', 60000)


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
