"""A firmware upload unpacked right after it, at the menu (menu.converge mode 4): it stays in the menu, and whatever
stops it leaves the upload for the next start."""

import json
import unittest
from unittest import mock

import pytest
import test_sim_adopt as adopt
import test_sim_firmware_held as held
import test_sim_pack_import as packs
import test_sim_stop_resume as resume

from xy_forever import device_jobs, firmware_tfw, host_write
from xy_forever.common import Refused
from xy_forever.usb_proto import ids


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class ImportNow(held.Held):
    until, report, key = (getattr(resume.ImportStopResume, name) for name in ('until', 'report', 'key'))

    def setUp(self):
        super().setUp()
        self.hold()
        listing = self.base / 'content-official/managed.sha256'  # an import saved the factory files before
        listing.parent.mkdir(exist_ok=True)
        listing.write_bytes(adopt.official_list(self.files))
        self.wanted = {**self.files, **{f'samples/new{i:02}.wav': packs.SAMPLE + bytes([i]) for i in range(24)}}
        self.queued = self.inbox / 'opxy-126.tfw'

    def send(self):
        said = []
        firmware_tfw.add_firmware(self.dev, held.archive(self.wanted), out=said.append)
        self.sim.settle()
        return said[-1]

    def begin(self):
        """The upload's import, slowed and seen running."""
        self.queued.write_bytes(held.archive(self.wanted))
        self.restart_menu()
        self.sim.set('a_slow_ms', 20)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)

        def running():
            code, status = device_jobs.job_status(self.dev)
            return code == ids.S_OK and status['detail'] == 'opxy-126.tfw' and status['steps'] >= 3

        self.until(running, 'the import')
        self.assertFalse((self.library / 'opxy-126').exists())

    def ask(self, name):
        return device_jobs.patient(self.dev, lambda: device_jobs.converge(self.dev, device_jobs.IMPORT, name))[0]

    def left(self, reason):
        """The menu says why, the upload waits, and the next start imports it."""
        self.sim.set('a_slow_ms', 0)
        self.assertEqual(self.until(lambda: (r := self.report()).get('state') == 2 and r, 'ended')['reason'], reason)
        self.assertFalse((self.library / 'opxy-126').exists())
        self.assertTrue(self.queued.exists())

    def imported(self):
        self.entry('opxy-126', self.wanted)
        self.assertFalse(self.queued.exists())
        self.assertEqual(self.sim.status()['a'], 'running')  # the menu, not the OS

    def test_an_upload_is_ready_at_once(self):
        """Also when stored files it needs are damaged: one listed and cut short, one left over with other bytes."""
        for path, damage in ('samples/even.wav', b''), ('samples/new00.wav', b'other'):
            blob = self.blob(self.wanted[path])
            if blob.exists():
                blob.chmod(0o644)
            blob.write_bytes(damage)
            blob.chmod(0o444)
        self.assertEqual(self.send(), 'OP-XY 1.2.6 (opxy-126): ready.')
        self.imported()
        self.assertEqual(self.ask('opxy-126'), ids.S_STATE)
        self.assertEqual(self.ask('opxy-127'), ids.S_NOT_FOUND)

    def test_asked_while_storage_is_open_it_stays_in_the_menu(self):
        for i in range(8):
            self.blob(b'unused %d' % i).write_bytes(b'')
        self.queued.write_bytes(held.archive(self.wanted))
        self.restart_menu()
        self.sim.set('hold_after', 2)  # within the idle menu's removal of those
        self.sim.until(lambda: self.sim.status()['hold_after'] < 0, 'the cleanup', 60000)
        self.sim.set('hold_after', 0)
        self.assertEqual(self.sim.status()['rw_open'], 1)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.sim.settle()
        self.imported()

    @pytest.mark.uses('host/sim/')
    def test_the_cleanup_frees_nothing_while_it_cannot_read_what_is_used(self):
        """Nor does the device tell a computer, which frees files too, that an unreadable folder or file is not there."""
        firmware, sound, unused = b'only this firmware', b'only this pack', b'unused'
        entry, pack = self.library / 'opxy-126', self.base / 'pack-records/fixture'
        for folder, name, data in (entry, 'content.sha256', firmware), (pack, 'xyf-pack-v1.sha256', sound):
            folder.mkdir(parents=True)
            (folder / name).write_text('%s  samples/a.wav\n' % held.sha256(data))
        for data in firmware, sound, unused:
            self.blob(data).write_bytes(data)
            self.blob(data).chmod(0o444)
        answers = ids.S_NOT_FOUND, ids.S_NOT_FOUND, ids.S_STORAGE  # a file is no folder
        ask = lambda path: self.dev.list_dir('/yaffs2/xy-forever/' + path)[0]
        for folder in self.library, pack.parent, None:
            self.sim.control('power play')
            self.sim.wait_listening(30)
            self.dev = self.connect(startup_ready=True)
            if folder:
                folder.chmod(0)
                self.addCleanup(folder.chmod, 0o755)
                self.assertEqual(ask(folder.name), ids.S_STORAGE)
                for _ in range(15):
                    self.sim.advance(1000)
                folder.chmod(0o755)
                self.assertTrue(self.blob(unused).exists())
            self.assertEqual((ask('none'), ask('none/below'), ask('blobs/' + self.blob(sound).name)), answers)
        self.sim.until(lambda: not self.blob(unused).exists(), 'the cleanup', 60000)
        self.assertTrue(self.blob(firmware).exists() and self.blob(sound).exists())
        self.blob(unused).write_bytes(unused)
        count = json.dumps(dict(schema='xy-forever.pack', schema_version=1, sha256='0' * 64, files=2, bytes=2))
        faults = [
            (self.library, lambda path: path.write_text('a file')),
            (self.library, lambda path: path.symlink_to('nothing')),
            (entry / 'content.sha256', lambda path: path.symlink_to('nothing')),
            (pack / 'xyf-pack.json', lambda path: path.write_text(count)),  # a file more than the list has
        ]
        for path, damage in faults:
            aside = path.with_name('aside')
            if path.exists():
                path.rename(aside)
            damage(path)
            self.sim.control('power play')
            self.sim.wait_listening(30)
            self.dev = self.connect(startup_ready=True)
            if path == self.library:
                self.assertEqual(ask('firmware'), ids.S_STORAGE)
            for _ in range(15):
                self.sim.advance(1000)
            self.assertTrue(self.blob(firmware).exists() and self.blob(sound).exists() and self.blob(unused).exists())
            path.unlink()
            if aside.exists():
                aside.rename(path)
        (entry / 'content.sha256').chmod(0)
        self.addCleanup((entry / 'content.sha256').chmod, 0o644)
        self.assertEqual(self.dev.read_all('/yaffs2/xy-forever/firmware/opxy-126/content.sha256')[0], ids.S_STORAGE)

    def test_stop_leaves_it_for_the_next_start(self):
        self.begin()
        # Meanwhile an OS start, another import and an upload are refused; none of them stops it.
        for mode, name in (1, ''), (2, 'opxy-121'), (4, 'opxy-126'):
            self.assertEqual(device_jobs.converge(self.dev, mode, name)[0], ids.S_BUSY)
        self.assertEqual(self.dev.call(ids.CONTINUE)[0], ids.S_BUSY)
        self.assertEqual(self.dev.call(ids.TFW_PLAN, bytes(4))[0], ids.S_BUSY)
        self.key(resume.STOP)
        self.left('Stopped: the next start imports it.')
        self.boot()
        self.entry('opxy-126', self.wanted)

    def test_the_menu_a_lost_connection_and_other_uploads_do_not_stop_it(self):
        self.begin()
        for k in range(10, 16):
            self.key(k)
        self.dev.t.close()  # the cable
        self.dev = self.connect()
        self.sim.set('a_slow_ms', 2)
        sound = b'a sound pack' * 1000
        put = lambda: (host_write.put(self.dev, sound, '/yaffs2/xy-forever/inbox/other.tfw', say=str),)
        self.assertEqual(put()[0], ids.S_BUSY)
        self.sim.set('a_slow_ms', 0)
        self.assertEqual(device_jobs.patient(self.dev, put)[0], 0)  # the website waits for a job's end too
        self.assertEqual((self.inbox / 'other.tfw').read_bytes(), sound)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.imported()
        later = held.archive(self.wanted, version=(1, 2, 7, 0))  # straight after
        said = []
        firmware_tfw.add_firmware(self.dev, later, out=said.append)
        self.assertEqual(said[-1], 'OP-XY 1.2.7 (opxy-127): ready.')
        self.entry('opxy-127', self.wanted)

    def test_a_cut_leaves_it_for_the_next_start(self):
        self.begin()
        cuts = self.sim.status()['cuts']
        self.sim.set('cut_after', 3)
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.sim.status()['cuts'] > cuts, 'the cut')
        self.until(lambda: self.sim.status()['listening'], 'the restart')
        self.dev = self.connect(startup_ready=True)
        self.assertTrue(self.queued.exists())
        self.boot()
        self.entry('opxy-126', self.wanted)

    def test_too_little_space_leaves_it(self):
        self.queued.write_bytes(held.archive(self.wanted))
        self.restart_menu()
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.left('Failed: not enough space.')

    def test_a_damaged_upload_is_set_aside_and_a_good_one_follows(self):
        bad = held.archive(self.wanted, damaged=['samples/new00.wav'])
        converge = device_jobs.converge

        def saved_since(dev, mode, *rest):  # a startup choice's save runs before the client asks why
            code, report = converge(dev, mode, *rest)
            if not mode and report and report['state'] == device_jobs.ENDED:
                self.assertEqual(dev.set_startup('opxy-121'), ids.S_OK)
                self.until(lambda: (device_jobs.job_status(dev)[1] or {}).get('job', 0) > report['job'], 'saved')
            return code, report

        with (
            mock.patch.object(device_jobs, 'converge', saved_since),
            self.assertRaisesRegex(Refused, 'OP-XY 1.2.6 was not added. Failed: the .tfw is not usable.'),
        ):
            firmware_tfw.add_firmware(self.dev, bad, startup=True, out=str)
        self.sim.settle()
        self.assertFalse(self.queued.exists())
        self.assertTrue((self.inbox / 'opxy-126.tfw.failed').exists())
        self.assertEqual(self.ask('opxy-126'), ids.S_NOT_FOUND)  # nor does the menu list it
        self.assertEqual(self.send(), 'OP-XY 1.2.6 (opxy-126): ready.')
        self.imported()
        # The startup firmware's own upload stays, as at a start.
        (self.inbox / 'opxy-127.tfw').write_bytes(
            held.archive(self.wanted | {'samples/x.wav': b'x'}, ['samples/x.wav'], (1, 2, 7, 0))
        )
        self.restart_menu()
        self.assertEqual(self.dev.set_startup('opxy-127'), ids.S_OK)
        self.kept((self.inbox / 'opxy-127.tfw').read_bytes(), 'opxy-127')

    def kept(self, data, name):
        path = '/yaffs2/xy-forever/inbox/%s.tfw' % name
        with self.assertRaises(Refused) as said:
            firmware_tfw.add_firmware(self.dev, data, out=str)
        self.assertRegex(
            str(said.exception),
            r'^OP-XY 1\.2\.\d was not added\. Failed: the \.tfw is not usable\. To add it again, remove %s first\.$'
            % path,
        )
        self.assertTrue((self.inbox / (name + '.tfw')).exists())

    def test_a_damaged_upload_that_cannot_be_set_aside_is_named(self):
        (self.inbox / 'opxy-126.tfw.failed/in/the/way').mkdir(parents=True)
        self.kept(held.archive(self.wanted, damaged=['samples/new00.wav']), 'opxy-126')

    def test_packs_that_do_not_fit_do_not_stop_it(self):
        rows = [*packs.ROWS, (packs.PREFIX + 'dlc/fixture/samples/big.wav', bytes(800 << 10))]
        (self.inbox / 'test.tfw').write_bytes(packs.signed(packs.container(packs.package(rows))))
        self.queued.write_bytes(held.archive(self.wanted))
        self.restart_menu()
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 100), ('statfs_override', 1):
            self.sim.set(name, value)
        self.save('enable', 'test.tfw', ('pack,test.tfw', None))
        self.sim.advance(5000)  # its size read
        self.assertEqual(device_jobs.patient(self.dev, lambda: device_jobs.converge(self.dev, 1))[0], ids.S_OK)
        ended = self.until(lambda: (r := self.report()).get('state') == 2 and r, 'refused')
        self.assertRegex(ended['reason'], '^Too little space for the packs')
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.sim.settle()
        self.imported()

    def test_a_failure_that_can_pass_is_said_and_stays_queued(self):
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.assertEqual(
            self.send(),
            'OP-XY 1.2.6 (opxy-126): queued (Failed: not enough space). The OP-XY unpacks it at the next start.',
        )
        self.assertTrue(self.queued.exists())

    def test_only_the_upload_is_imported(self):
        """Changes waiting for the next start stay waiting, and the uploads it needs a start for are refused."""
        (self.inbox / 'mine.tfw').write_bytes(b'a sound pack' * 9)
        self.queued.write_bytes(held.archive(self.wanted))
        (self.inbox / 'opxy-127.tfw').write_bytes(held.archive(self.wanted, version=(1, 2, 7, 0)))
        (self.library / 'opxy-121').rename(self.base / 'outside-library')
        (self.inbox / 'opxy-121.tfw').write_bytes(held.archive(self.files, version=(1, 2, 1, 0)))
        self.restart_menu()
        self.assertEqual(self.ask('opxy-121'), ids.S_STATE)
        self.save('delete', 'mine.tfw', (self.saved()[0], 'mine.tfw'))
        self.save('delete', 'opxy-127', (self.saved()[0], 'mine.tfw,opxy-127'))
        self.assertEqual(self.ask('opxy-127'), ids.S_STATE)
        for _ in range(24):  # 12 s later the storage is closed
            self.sim.advance(500)
            self.dev.hello()
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.sim.settle()
        self.imported()
        self.save('keep', 'opxy-127', (self.saved()[0], 'mine.tfw'))
        self.assertTrue((self.inbox / 'mine.tfw').exists())
        self.assertTrue((self.inbox / 'opxy-127.tfw').exists())
        (self.root / 'xy-forever/job.json').write_bytes(b'{}')  # a content change the menu could not finish
        self.restart_menu()
        self.assertEqual(device_jobs.converge(self.dev, device_jobs.IMPORT, 'opxy-126')[0], ids.S_BUSY)

    def test_the_first_import_waits_for_a_start(self):
        """It saves the factory files first: the start's plan does that."""
        (self.base / 'content-official/managed.sha256').unlink()
        self.assertIn('at the next start', self.send())
        self.boot()
        self.entry('opxy-126', self.wanted)


for name in [n for n in dir(held.Held) if n.startswith('test_')]:
    setattr(ImportNow, name, None)  # Held's own
