"""An official firmware's .tfw is sent in parts: the OP-XY names the bytes it needs (tfw.plan), and imports the parts as
it does the whole package."""

import contextlib
import io
import random
import struct
import unittest
from unittest.mock import patch

import pytest
import test_ble_staging as bluetooth
import test_sim_firmware_held as held
import test_sim_firmware_import as imports
import test_sim_pack_import as packs
from test_sim_stock_recovery import ArchiveSetup, OfficialSetup

from xy_forever import firmware_tfw, host_write, package_store, tfw_parts
from xy_forever.usb_proto import ids
from xyf_dev.host import xyf_host

HUGE = 'samples/huge.wav'


def custom_entry(library):
    (library / 'mine').mkdir()
    (library / 'mine/os.ldr').write_bytes(held.GOOD_OS)
    document = imports.firmware_document('Mine', '60358afdaa9b', 'custom', held.GOOD_OS)
    (library / 'mine/manifest.json').write_bytes(document)


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class Parts(held.Held):
    pick, written, failed = imports.FirmwareInbox.pick, imports.FirmwareInbox.written, ArchiveSetup.failed
    files = {**OfficialSetup.files, HUGE: random.Random(1).randbytes(60_000)}

    def setUp(self):
        change = patch.object(tfw_parts, 'TAIL', 8192)  # these packages are small
        change.start()
        self.addCleanup(change.stop)
        super().setUp()
        self.hold()
        self.wanted = {**self.files, 'samples/new.wav': b'new' * 99}
        self.package = held.archive(self.wanted)
        self.queued = self.inbox / 'opxy-126.tfw'

    def send(self, data=None):
        said = []
        firmware_tfw.add_firmware(self.dev, data or self.package, out=said.append)
        self.sim.settle()
        return said[-1]

    def queue(self, data=None):
        """send, on an OP-XY that leaves the import to the next start."""
        with held.next_start():
            return self.send(data)

    def start(self):
        self.menu_again(startup_ready=True)
        self.boot()

    @unittest.skipUnless(bluetooth.IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate  # two imports plus the installed firmware check
    def test_partial_upload_includes_the_pinned_bluetooth_member_only_when_needed(self):
        image = bluetooth.IMAGE.read_bytes()
        self.package = held.archive(self.wanted, others=[(bluetooth.MEMBER, image)])
        self.assertIn('queued', self.queue())
        self.assertGreater(self.queued.stat().st_size, 100_000)
        self.start()
        target = self.root / bluetooth.CANDIDATE
        self.assertEqual(target.read_bytes(), image)
        self.assertIn('already installed', self.send())
        target.unlink()
        self.assertIn('missing or damaged', self.send())
        self.start()
        self.assertEqual(target.read_bytes(), image)

    @unittest.skipUnless(bluetooth.IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate  # a first install, then the host command on its clean menu
    def test_rehearsal_imports_only_the_installed_release_and_stays_in_the_menu(self):
        self.wanted[HUGE] = random.Random(2).randbytes(512 << 10)  # the requested parts fit in half
        self.package = held.archive(self.wanted)
        self.queue()
        self.assertEqual(self.pick('opxy-121'), ids.S_OK)
        self.written('opxy-121')
        self.start()
        self.menu_again(startup_ready=True)
        self.sim.set('ble_trial', 1)
        target = self.root / bluetooth.CANDIDATE
        self.assertFalse(target.exists())
        self.assertFalse(self.queued.exists())
        config = (self.base / 'config.json').read_bytes()
        before = self.sim.status()['boot_writes']
        path = self.root.parent / 'duplicate.tfw'
        image = bluetooth.IMAGE.read_bytes()
        path.write_bytes(held.archive(self.wanted, others=[(bluetooth.MEMBER, image)]))
        self.dev.t.close()
        args = ['--sim', self.sim.address, 'library-import', str(path), '--yes-write', '--ble-rehearsal']
        with contextlib.redirect_stdout(io.StringIO()) as out:
            result = xyf_host.main(args)
        self.assertEqual(result, 0, out.getvalue())
        self.sim.settle()
        self.assertIn('candidate staged', out.getvalue())
        self.assertEqual(self.sim.status()['a'], 'running')
        self.assertTrue(self.sim.status()['listening'])
        self.assertEqual(self.sim.status()['boot_writes'], before)
        self.assertFalse(self.sim.status()['rw_open'])
        self.assertEqual((self.base / 'config.json').read_bytes(), config)
        self.entry('opxy-126', self.wanted)
        self.assertEqual(target.read_bytes(), image)
        self.assertFalse(self.queued.exists())
        self.assertFalse((self.base / 'bluetooth.job').exists())
        self.assertFalse((self.root.parent / 'bootpart.bin.ble-chip').exists())

    @unittest.skipUnless(bluetooth.IMAGE.is_file(), 'private Bluetooth application absent')
    @pytest.mark.gate
    def test_rehearsal_refuses_a_baseline_save_or_a_factory_repair_before_upload(self):
        self.running()
        self.sim.set('ble_trial', 1)
        baseline = self.base / 'content-official/managed.sha256'
        saved = baseline.read_bytes()
        baseline.unlink()
        package = held.archive(self.wanted, others=[(bluetooth.MEMBER, bluetooth.IMAGE.read_bytes())])
        self.assertEqual(tfw_parts.planned(self.dev, package), (None, None))
        baseline.write_bytes(saved)
        self.damage('samples/new.wav')
        self.assertEqual(tfw_parts.planned(self.dev, package), (None, None))
        self.assertFalse(self.queued.exists())
        self.assertFalse((self.root / bluetooth.CANDIDATE).exists())

    def test_only_the_parts_it_needs_are_sent(self):
        self.assertIn('queued', self.queue())
        parts = self.queued.read_bytes()
        self.assertLess(len(parts), 30_000)
        self.assertEqual(parts[:0x480], self.package[:0x480])
        self.assertEqual(
            tfw_parts.stored(self.dev, str(firmware_tfw.INBOX) + '/opxy-126.tfw', len(parts), self.package), parts
        )
        self.assertIn('already queued', self.queue())
        self.blob(self.files['display/synth.svg']).unlink()  # it needs this one too by now
        self.assertNotIn('already', self.queue())
        self.assertGreater(self.queued.stat().st_size, len(parts))
        self.start()
        self.entry('opxy-126', self.wanted)

    def test_a_file_gone_before_the_import_refuses_it_and_the_next_upload_has_it(self):
        self.queue()
        for path in self.files:
            if path == 'display/synth.svg':
                (self.root / 'content' / path).unlink()
                self.blob(self.files[path]).unlink()
        self.start()
        self.assertFalse((self.library / 'opxy-126').exists())
        self.assertRegex(self.events(), r'file set aside \| opxy-126.tfw \| %d\n' % ids.S_IMAGE)
        self.assertIn('ready', self.send())  # imported at once
        self.entry('opxy-126', self.wanted)

    def damage(self, path, data=None):
        """A stored file gone, or with these bytes."""
        blob = self.blob(self.wanted[path])
        blob.unlink()
        if data is not None:
            blob.write_bytes(data)
            blob.chmod(0o444)

    def spoil(self, path, data=b'short'):
        """A stored file with these bytes under both its names, as storage damages it."""
        blob, live = self.blob(self.wanted[path]), self.root / 'content' / path
        self.assertTrue(live.samefile(blob))
        blob.chmod(0o644)
        blob.write_bytes(data)
        blob.chmod(0o444)

    def linked(self, *paths):
        for path in paths:
            blob, live = self.blob(self.wanted[path]), self.root / 'content' / path
            self.assertEqual((live.read_bytes(), live.samefile(blob)), (self.wanted[path], True), path)

    def running(self):
        """1.2.6 installed and started, the menu again."""
        self.send()
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.start()
        self.menu_again(startup_ready=True)

    @pytest.mark.gate  # a start for each cut
    def test_added_again_an_installed_firmware_gets_its_stored_files_back(self):
        self.queue()
        self.assertEqual(self.pick('opxy-121'), ids.S_OK)
        self.written('opxy-121')
        self.start()
        mine = self.root / 'content/user.wav'
        mine.write_bytes(b'mine')
        config = (self.base / 'config.json').read_bytes()
        self.assertIn('already installed', self.send())
        self.assertFalse(self.queued.exists())
        self.damage('samples/new.wav')
        self.spoil('samples/even.wav')  # 1.2.1, the startup firmware, has it too
        self.assertIn('missing or damaged files. The next start repairs it.', self.send())
        self.assertLess(self.queued.stat().st_size, 30_000)
        self.assertIn('already queued', self.send())
        # Cut after one more write at each start: the next one goes on, and the upload stays until all is back.
        for writes in range(1, 40):
            self.menu_again(startup_ready=True)
            cuts = self.sim.status()['cuts']
            self.sim.set('cut_after', writes)
            with contextlib.suppress(OSError):
                self.converge()
            ended = lambda: (status := self.sim.status())['cuts'] != cuts or status['a'] == 'os'
            self.sim.until(ended, 'the cut or the OS', 60000)
            self.sim.set('cut_after', 0)
            if self.sim.status()['cuts'] == cuts:
                break
            live = self.root / 'content/samples/even.wav'
            whole = live.read_bytes() == self.wanted['samples/even.wav'] and all(
                self.blob(data).exists() and self.blob(data).read_bytes() == data for data in self.wanted.values()
            )
            self.assertTrue(whole or self.queued.exists(), writes)
        self.assertGreater(writes, 3)
        self.menu_again(startup_ready=True)
        self.entry('opxy-126', self.wanted)
        self.linked('samples/even.wav')
        self.assertEqual(self.failed(), {})
        self.assertEqual((mine.read_bytes(), (self.base / 'config.json').read_bytes()), (b'mine', config))
        self.assertIn('already installed', self.send())

    @pytest.mark.gate  # several starts
    def test_a_start_that_fails_on_a_stored_file_says_what_helps(self):
        self.queue()
        self.start()
        self.menu_again(startup_ready=True)
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        why = 'OP-XY 1.2.6 is incomplete: add its .tfw again.'
        path = 'samples/even.wav'  # one with an official mark: nothing else reads it
        new = self.wanted[path]
        for damage in bytes(len(new)), None:  # of the right size: only its bytes tell
            with self.subTest(damage=damage and len(damage)):
                self.damage(path, damage)
                if damage:  # no start has failed on it yet: the quick look does not see it
                    self.assertIn('already installed', self.send())
                self.assertEqual(self.stopped(), why)
                self.assertIn('repairs it', self.send())
                self.start()
                self.entry('opxy-126', self.wanted)
                self.assertEqual((self.root / 'content' / path).read_bytes(), new)
                (self.root / 'content' / path).unlink()
                (self.base / 'content-state.json').unlink()  # so the next start puts the files in place again
                self.menu_again(startup_ready=True)
        # Its .tfw is there already, but not the space for it.
        self.damage(path)
        self.assertIn('repairs it', self.send())
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.assertEqual(self.stopped(), 'Importing OP-XY 1.2.6 failed: not enough space.')
        self.sim.set('statfs_override', 0)
        # One that is no use is set aside, so adding it again is what helps.
        self.queued.write_bytes(held.archive(self.wanted, damaged=[path]))
        self.assertEqual(self.stopped(), why)
        self.assertEqual(list(self.failed()), ['opxy-126.tfw.failed'])
        self.blob(new).write_bytes(new)
        self.blob(new).chmod(0o644)  # not one the OP-XY links
        self.assertEqual(self.stopped(), why)
        self.blob(new).chmod(0o444)
        self.sim.set('read_fault_kind', 1)
        self.sim.set('read_fault', 5)  # after the journal's own two and the record's
        self.assertEqual(self.stopped(), why)

    @pytest.mark.gate  # several starts
    def test_the_running_firmware_s_damaged_file_is_replaced_in_place_too(self):
        """Cut short under both its names. An owner's file stays, and a live one whose stored file was fine. The idle
        menu cleans up a deleted pack between the upload and the start. Also: a menu that cannot look sends nothing."""
        self.running()
        self.spoil('samples/new.wav')
        self.blob(self.wanted['samples/even.wav']).unlink()
        mine, other = (self.root / 'content/samples' / name for name in ('even.wav', 'huge.wav'))
        for live, mode in (mine, 0o644), (other, 0o444):
            live.unlink()
            live.write_bytes(b'mine')
            live.chmod(mode)
        gone, lost = self.base / 'tmp/pkg-v1-delete-7', self.blob(b'lost')
        gone.mkdir(parents=True)
        lost.write_bytes(b'lost')
        self.power_play(startup_ready=True)
        with patch.object(self.dev, 'call', self.before_repairs(self.dev.call)):
            self.assertIn('already installed', self.send())
        self.assertIn('repairs it', self.send())
        parts = self.queued.read_bytes()
        self.assertTrue(gone.exists())
        self.sim.until(lambda: not gone.exists(), 'the cleanup', 60000)
        self.assertFalse(lost.exists())
        self.assertEqual(self.queued.read_bytes(), parts)
        self.start()
        self.entry('opxy-126', self.wanted)
        self.linked('samples/new.wav')
        self.assertEqual((mine.read_bytes(), other.read_bytes()), (b'mine', b'mine'))

    @pytest.mark.gate  # three starts
    def test_a_custom_firmware_s_files_are_left_alone(self):
        """No list says whose files are live: the content record is gone, or its switch did not finish."""
        self.running()
        custom_entry(self.library)
        self.menu_again(startup_ready=True)
        self.assertEqual(self.pick('mine'), ids.S_OK)
        self.written('mine')
        self.start()
        record, path = self.base / 'content-state.json', 'samples/even.wav'
        text, live = record.read_text(), self.root / 'content' / path
        for left in text.replace('"installed"', '"switching"'), None:
            with self.subTest(record=left and 'switching'):
                self.menu_again(startup_ready=True)
                record.unlink()
                if left:
                    record.write_text(left)
                live.unlink()
                live.write_bytes(b'its own')
                live.chmod(0o444)
                self.damage(path)
                self.assertIn('repairs it', self.send())
                self.start()
                self.entry('opxy-126', self.wanted)
                self.assertEqual(live.read_bytes(), b'its own')

    @pytest.mark.gate  # four starts
    def test_a_repair_that_fails_leaves_the_running_firmware_starting(self):
        self.running()
        self.spoil('samples/new.wav')
        self.assertIn('repairs it', self.send())
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.start()  # the OS starts
        self.assertIn('Firmware import failed, file kept | opxy-126.tfw | %d\n' % ids.S_TOO_LARGE, self.events())
        self.assertTrue(self.queued.exists())
        self.sim.set('statfs_override', 0)
        self.start()
        self.linked('samples/new.wav')
        # What came back before a file the .tfw cannot give goes live; the other stays as it was.
        self.menu_again(startup_ready=True)
        self.spoil('samples/even.wav')
        self.spoil('samples/new.wav')
        self.queued.write_bytes(held.archive(self.wanted, damaged=['samples/new.wav']))
        self.start()
        self.assertEqual(list(self.failed()), ['opxy-126.tfw.failed'])
        self.linked('samples/even.wav')
        self.assertEqual((self.root / 'content/samples/new.wav').read_bytes(), b'short')

    @pytest.mark.gate  # a start and nine looks
    def test_nothing_is_sent_that_the_import_would_refuse(self):
        self.running()
        image, new = self.library / 'opxy-126/os.ldr', self.blob(self.wanted['samples/new.wav'])
        other = {**self.wanted, 'samples/even.wav': bytes(len(self.wanted['samples/even.wav']))}
        longer = {**self.wanted, 'samples/even.wav': b'longer' + self.wanted['samples/even.wav']}
        good, kept = image.read_bytes(), new.read_bytes()
        # Its content is installed: a stored file with other bytes of its size is not looked for.
        self.spoil('samples/new.wav', bytes(len(kept)))
        self.assertIn('already installed', self.send())
        # After a content switch that did not finish, it is; also when a cut left only the record's .old.
        record = self.base / 'content-state.json'
        record.rename(record.with_name(record.name + '.old'))
        self.assertIn('repairs it', self.send())
        record.with_name(record.name + '.old').rename(record)
        self.queued.unlink()
        self.damage('samples/new.wav')
        for what, package in ('files', held.archive(other)), ('sizes', held.archive(longer)), ('image', self.package):
            with self.subTest(what):
                if what == 'image':
                    image.write_bytes(good[:-1] + bytes([good[-1] ^ 1]))
                self.assertIn('already installed', self.send(package))
                self.assertFalse(self.queued.exists())
        image.write_bytes(good)
        self.assertIn('repairs it', self.send())
        self.queued.unlink()
        # An entry of that name which is not an official firmware is not looked at.
        manifest = self.library / 'opxy-126/manifest.json'
        manifest.write_text(manifest.read_text().replace('"official"', '"custom"'))
        self.menu_again(startup_ready=True)
        self.assertEqual(self.dev.stage(self.package), 0)
        self.assertEqual(self.dev.call(ids.TFW_PLAN, struct.pack('<I', 2))[0], ids.S_NOT_FOUND)

    @staticmethod
    def before_repairs(call):
        """A menu whose tfw.plan does not know mode 2."""

        def answer(command, payload=b'', **options):
            if command == ids.TFW_PLAN and payload == struct.pack('<I', 2):
                payload = struct.pack('<I', 3)
            return call(command, payload, **options)

        return answer

    def test_a_list_that_does_not_name_every_file_changes_nothing(self):
        self.queue()
        self.start()
        listing = self.library / 'opxy-126/content.sha256'
        listing.write_bytes(b''.join(listing.read_bytes().splitlines(True)[:-1]))
        self.assertIn('already installed', self.send())
        self.assertFalse(self.queued.exists())

    def test_a_staging_cut_short_ends_by_itself(self):
        self.assertEqual(self.dev.call(ids.PUT_BEGIN, host_write.Upload(self.package).header)[0], ids.S_OK)
        self.assertEqual(self.dev.call(ids.PUT_DATA, bytes(1000))[0], ids.S_OK)
        begin = struct.pack('<II', 1, 0) + bytes(32)
        self.sim.advance(20_000)
        self.assertEqual(self.dev.call(ids.PACKAGE_SESSION, begin)[0], ids.S_BUSY)
        self.sim.advance(11_000)
        self.assertEqual(self.dev.call(ids.PUT_DATA, struct.pack('<I', 996) + b'late')[0], ids.S_STATE)
        pack = self.inbox / 'test.tfw'
        self.assertEqual(host_write.put(self.dev, b'a sound pack', '/yaffs2/xy-forever/inbox/test.tfw', say=str), 0)
        self.assertEqual(pack.read_bytes(), b'a sound pack')
        with package_store.Session(self.dev, sweep=False):
            pass

    def test_a_busy_moment_does_not_send_it_whole(self):
        answers = iter([ids.S_BUSY])
        stage = self.dev.stage
        with patch.object(self.dev, 'stage', lambda data: next(answers, None) or stage(data)):
            self.queue()
        self.assertLess(self.queued.stat().st_size, 30_000)

    def test_a_package_it_cannot_plan_is_sent_whole(self):
        damaged = bytearray(self.package)
        damaged[-20] ^= 1  # the end of the ZIP directory
        self.queue(bytes(damaged))
        self.assertEqual(self.queued.read_bytes(), damaged)
        stock = held.archive(self.wanted, version=(1, 2, 1, 0))
        self.assertEqual(self.dev.stage(stock), 0)
        self.assertEqual(self.dev.call(ids.TFW_PLAN, struct.pack('<I', 1))[0], ids.S_UNSUPPORTED)


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class Original(ArchiveSetup):
    def installed(self, *others):
        """The original 1.2.1 installed: its package, how it is added again, and the stored file it then lost."""
        rest = [('firmware/other.bin', random.Random(2).randbytes(20_000))]  # not a factory file
        package = bytes(imports.firmware((1, 2, 1, 0), self.image, rest))
        self.archive.unlink()
        for name, data in ('opxy-121.tfw', package), *others:
            (self.inbox / name).write_bytes(data)
        self.menu_again(startup_ready=True)
        self.boot()
        for change in (
            patch.object(tfw_parts, 'TAIL', 1024),
            patch.object(firmware_tfw.recovery, 'ARCHIVE_SHA256', held.sha256(package)),
            patch.object(firmware_tfw.dev_entry, 'STOCK_SHA256', held.sha256(self.image)),
            patch.object(firmware_tfw.dev_entry, 'STOCK_BYTES', len(self.image)),
            patch.object(
                firmware_tfw.recovery, 'LIST_SHA256', held.sha256((self.stock / 'content.sha256').read_bytes())
            ),
        ):
            change.start()
            self.addCleanup(change.stop)
        self.said = []
        add = lambda: firmware_tfw.add_firmware(self.dev, package, out=self.said.append)
        return package, add, self.base / 'blobs' / held.sha256(packs.SAMPLE)

    def test_the_original_121_brings_back_its_stored_files_whole(self):
        package, add, blob = self.installed()
        blob.unlink()
        add()
        self.assertEqual((self.inbox / 'opxy-121.tfw').read_bytes(), package)
        self.sim.settle()
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.menu_again(startup_ready=True)
        self.boot()  # too little space: it starts as it did before, with nothing switched
        self.assertFalse(blob.exists())
        self.sim.set('statfs_override', 0)
        self.menu_again(startup_ready=True)
        self.boot()
        self.assertEqual(blob.read_bytes(), packs.SAMPLE)
        add()
        self.assertEqual(
            self.said,
            [
                'OP-XY 1.2.1 (opxy-121): missing or damaged files. The next start repairs it.',
                'OP-XY 1.2.1 (opxy-121): already installed.',
            ],
        )
        self.assertEqual(self.failed(), {})

    @pytest.mark.gate  # four starts
    def test_the_original_121_repairs_the_live_files_when_another_firmware_starts(self):
        """A custom one, for which 1.2.1's files stay live, then 1.2.6, which has the same file."""
        _, add, blob = self.installed(('opxy-126.tfw', bytes(imports.firmware())))
        custom_entry(self.stock.parent)
        self.menu_again(startup_ready=True)
        live = self.root / 'content/samples/hat2.wav'
        for startup in 'mine', 'opxy-126':
            with self.subTest(startup):
                self.assertEqual(imports.FirmwareInbox.pick(self, startup), ids.S_OK)
                imports.FirmwareInbox.written(self, startup)
                if startup != 'mine':
                    self.boot()
                    self.menu_again(startup_ready=True)
                self.assertTrue(live.samefile(blob))
                blob.chmod(0o644)
                blob.write_bytes(b'short')
                blob.chmod(0o444)
                add()
                self.sim.settle()
                self.menu_again(startup_ready=True)
                self.boot()
                self.menu_again(startup_ready=True)
                self.assertEqual((live.read_bytes(), live.samefile(blob)), (packs.SAMPLE, True))
                self.assertEqual(self.failed(), {})


for name in [n for n in dir(held.Held) if n.startswith('test_')]:
    setattr(Parts, name, None)  # Held's own
