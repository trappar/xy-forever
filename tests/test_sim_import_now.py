"""A firmware upload unpacked right after it, at the menu (menu.converge mode 4): it stays in the menu, and whatever
stops it leaves the upload for the next start."""

import json
import shutil
import unittest
from unittest import mock

import pytest
import test_sim_adopt as adopt
import test_sim_firmware_held as held
import test_sim_mtp_session as mtp
import test_sim_pack_import as packs
import test_sim_stop_resume as resume
import test_sim_tutorial as tutorial

from xy_forever import device_jobs, firmware_tfw, host_write, transport
from xy_forever.common import Refused
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import xyf_host


@pytest.mark.gate
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class ImportNow(held.Held):
    until, report, key = (getattr(resume.ImportStopResume, name) for name in ('until', 'report', 'key'))
    acts, at, hold_play, open_settings, turn, wait = (
        getattr(tutorial.Tutorial, name) for name in ('acts', 'at', 'hold_play', 'open_settings', 'turn', 'wait')
    )
    shown = adopt.AdoptBase.shown

    def real_key(self, key):
        for pressed in (1, 0):
            self.sim.control('realkey %d %d' % (key, pressed))
        self.sim.advance(100)  # (not until all is quiet: the import runs on)

    def setUp(self):
        super().setUp()
        self.hold()
        listing = self.base / 'content-official/managed.sha256'  # an import saved the factory files before
        listing.parent.mkdir(exist_ok=True)
        listing.write_bytes(adopt.official_list(self.files))
        self.wanted = self.upload_files(6)
        self.queued = self.inbox / 'opxy-126.tfw'

    def upload_files(self, count):
        return {**self.files, **{f'samples/new{i:02}.wav': packs.SAMPLE + bytes([i]) for i in range(count)}}

    def send(self):
        said = []
        firmware_tfw.add_firmware(self.dev, held.archive(self.wanted), out=said.append)
        self.sim.settle()
        return said[-1]

    def begin(self):
        """The upload's import, slowed and seen running, with the clock held: at the host's pace it can end before the
        test acts on it."""
        self.queued.write_bytes(held.archive(self.wanted))
        self.menu_again(startup_ready=True)
        self.sim.set('a_slow_ms', 20)
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.assertEqual(self.held(lambda: self.ask('opxy-126')), ids.S_OK)

        def running():
            code, status = self.held(lambda: device_jobs.job_status(self.dev))
            return code == ids.S_OK and status['detail'] == 'opxy-126.tfw' and status['steps'] >= 3

        self.until(running, 'the import')
        self.assertFalse((self.library / 'opxy-126').exists())

    def ask(self, name):
        return transport.unless_busy(self.dev, lambda: device_jobs.converge(self.dev, device_jobs.IMPORT, name))[0]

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
        """In the middle of a deleted pack's cleanup, which the import shares files with: those stay. The clock is
        held once the cleanup is under way: at the host's pace it can end before the import is asked for."""
        gone = self.deleted_pack()
        self.queued.write_bytes(held.archive(self.wanted))
        self.power_play(startup_ready=True)
        self.sim.set('hold_after', 12)
        self.sim.until(lambda: self.sim.status()['hold_after'] < 0, 'the cleanup', 60000)
        self.sim.set('hold_clock', 1)
        self.sim.set('hold_after', 0)
        self.assertEqual(self.sim.status()['rw_open'], 1)
        self.assertTrue(gone.exists())
        self.assertEqual(self.held(lambda: self.ask('opxy-126')), ids.S_OK)
        self.until(lambda: self.held(self.report).get('state') == 0, 'ended')
        self.assertTrue(gone.exists())
        self.sim.until(lambda: not gone.exists(), 'the rest of the cleanup', 60000)
        self.imported()
        self.assertFalse([i for i in range(8) if self.blob(b'unused %d' % i).exists()])

    def deleted_pack(self):
        """A pack as its delete leaves it: its folder in tmp/, its files stored. The upload brings some of them."""
        gone = self.base / 'tmp/pkg-v1-delete-7'
        gone.mkdir(parents=True)
        for data in {*self.wanted.values(), *(b'unused %d' % i for i in range(8))} - {*self.files.values()}:
            if not self.blob(data).exists():
                self.blob(data).write_bytes(data)
                self.blob(data).chmod(0o444)
            (gone / self.blob(data).name).hardlink_to(self.blob(data))
        return gone

    @pytest.mark.gate  # three starts
    def test_a_deleted_packs_space_is_freed_before_anything_is_too_large(self):
        """Its cleanup runs first, on the screen, for an upload, an import and a plan."""
        # The cleanup must span several turns so the host can report the freed space before the plan checks again.
        self.wanted = self.upload_files(24)
        blocks = lambda n: self.sim.set('statfs_free_blocks', n)
        self.sim.set('statfs_block_bytes', 4096)
        blocks(100000)
        self.sim.set('statfs_override', 1)

        def start():
            gone = self.deleted_pack()
            self.power_play(startup_ready=True)
            self.sim.set('hold_clock', 1)
            self.addCleanup(self.sim.set, 'hold_clock', 0)
            return gone

        def frees(gone, ended):
            shown = lambda: self.sim.log.read_text(errors='replace').count('title=Freeing space')
            before = shown()

            def step():
                if not gone.exists():
                    blocks(100000)
                return self.held(ended)

            self.until(step, 'ended')
            self.assertGreater(shown(), before)
            self.assertFalse(gone.exists())
            self.sim.set('hold_clock', 0)

        gone, sound = start(), b'a sound pack' * 1000
        blocks(100)
        put = lambda: host_write.put(self.dev, sound, '/yaffs2/xy-forever/inbox/other.tfw', say=str)
        frees(gone, lambda: put() == 0)
        self.assertEqual((self.inbox / 'other.tfw').read_bytes(), sound)
        (self.inbox / 'other.tfw').unlink()

        self.queued.write_bytes(held.archive(self.wanted))
        gone = start()
        blocks(1)
        self.assertEqual(self.held(lambda: self.ask('opxy-126')), ids.S_OK)
        frees(gone, lambda: self.report().get('state') == 0)
        self.sim.settle()
        self.imported()

        rows = [*packs.ROWS, (packs.PREFIX + 'dlc/fixture/samples/big.wav', bytes(800 << 10))]
        (self.inbox / 'test.tfw').write_bytes(packs.signed(packs.container(packs.package(rows))))
        gone = start()
        for k in range(12):  # its size and the space read; the requests hold the idle cleanup back
            if k == 2:
                blocks(100)
                self.assertEqual(self.held(lambda: self.change('enable', 'test.tfw')), ids.S_OK)
            self.sim.advance(500)
            self.held(self.dev.hello)
        self.assertTrue(gone.exists())
        self.assertEqual(
            self.held(lambda: transport.unless_busy(self.dev, lambda: device_jobs.converge(self.dev, 1)))[0], 0
        )
        frees(gone, lambda: self.sim.status()['a'] == 'os')
        self.assertTrue((self.root / 'content/dlc/fixture/samples/big.wav').exists())

    @pytest.mark.gate  # three starts and a boot
    def test_the_startup_firmwares_delete_survives_a_cleanup_in_the_middle_of_the_plan(self):
        """The import runs out of space, the deleted pack's cleanup goes before it, and the last steps stay the same."""
        old = self.library / 'opxy-121-stock'
        self.sim.stop()
        for slot in self.base.glob('state-*.json'):
            slot.unlink()
        (self.base / 'state-a.json').write_bytes(sim.slot_text(old.name, 1))
        self.sim.start()
        self.dev = self.connect(startup_ready=True)
        self.assertEqual(self.dev.set_startup('opxy-121'), ids.S_OK)
        self.save('delete', old.name, (self.saved()[0], old.name))
        self.sim.settle()
        self.queued.write_bytes(held.archive(self.wanted))
        gone = self.deleted_pack()
        self.power_play(startup_ready=True)
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.assertTrue(gone.exists())

        def freed():
            self.until(lambda: not gone.exists(), 'the cleanup')
            self.sim.set('statfs_free_blocks', 100000)

        steps = self.boot(during=lambda: self.held(freed))
        last = ['Saving settings', 'Deleting a firmware', 'Freeing space']
        unpack = 'Importing OP-XY 1.2.6'
        self.assertEqual([label for _, _, label in steps], [unpack, 'Freeing space', unpack, *last])
        self.assertFalse(old.exists())
        self.assertEqual(self.saved()[1], None)

    def freeing(self):
        return self.sim.log.read_text(errors='replace').count('title=Freeing space')

    def put_small(self):
        return host_write.put(self.dev, b'x' * 99, '/yaffs2/xy-forever/inbox/other.tfw', say=str)

    def start_low(self):
        """A start with a deleted pack left and less free space than the cleanup keeps."""
        gone = self.deleted_pack()
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 60000), ('statfs_override', 1):
            self.sim.set(name, value)
        self.power_play(startup_ready=True)
        return gone

    def test_the_cleanup_on_the_screen_waits_for_a_gap_in_a_copy(self):
        gone = self.start_low()
        for _ in range(5):
            self.dev.list_dir('/yaffs2/xy-forever/inbox')
            self.sim.advance(500)
        self.assertEqual((self.freeing(), gone.exists()), (0, True))
        computer = mtp.TunnelClient(self.dev, self.sim)
        self.assertEqual(computer.tunnel(0)[0], ids.S_OK)
        self.assertEqual(computer.transaction(0x1002, 1)[0], mtp.R.OK)
        computer.named()
        self.sim.advance(3000)
        self.assertEqual(self.freeing(), 0)
        self.assertIn('xy-forever', computer.named())
        self.sim.until(lambda: not gone.exists(), 'the cleanup', 60000)

    def test_nothing_waits_for_a_cleanup_that_a_content_journal_holds_back(self):
        (self.root / 'xy-forever/job.json').write_bytes(b'{}')
        gone = self.start_low()
        self.sim.set('statfs_free_blocks', 1)
        self.assertEqual(self.put_small(), 0)
        self.sim.advance(3000)
        self.assertEqual((self.freeing(), gone.exists()), (0, True))

    def test_a_failed_cleanup_is_tried_again_after_a_pause(self):
        """An upload does not wait for it meanwhile."""
        gone = self.start_low()
        kept = self.blob(self.wanted['samples/even.wav'])
        self.library.chmod(0)
        self.addCleanup(self.library.chmod, 0o755)
        failed = lambda: self.sim.log.read_text(errors='replace').count('save failed: Freeing space failed')
        self.sim.until(failed, 'its failure', 60000)
        self.sim.set('statfs_free_blocks', 1)
        self.assertEqual(self.put_small(), 0)
        for _ in range(20):
            self.sim.advance(1000)
        self.assertEqual((failed(), gone.exists(), kept.exists()), (1, True, True))
        self.library.chmod(0o755)
        files = len(list(gone.iterdir()))
        self.sim.set('a_slow_ms', 20)  # the next try, on the screen or not, seen between two requests
        self.until(lambda: not any(self.blob(b'unused %d' % i).exists() for i in range(8)), 'the collection')
        tmp = gone.parent  # its files are freed; now the folder can't be found
        tmp.chmod(0)
        self.addCleanup(tmp.chmod, 0o755)
        self.sim.set('a_slow_ms', 0)
        for _ in range(5):
            self.sim.advance(1000)
        tmp.chmod(0o755)
        self.assertEqual(len(list(gone.iterdir())), files)
        self.sim.until(lambda: not gone.exists(), 'the last try', 90000)
        self.assertTrue(kept.exists())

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

        def ask(path):  # busy while the start's own work runs: asked again, as a computer does
            codes = []

            def answered():
                codes.append(self.dev.list_dir('/yaffs2/xy-forever/' + path)[0])
                return codes[-1] != ids.S_BUSY

            self.sim.until(answered, 'an answer')
            return codes[-1]

        for folder in self.library, pack.parent, None:
            self.power_play(startup_ready=True)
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
            self.power_play(startup_ready=True)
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

    def test_the_tutorial_stays_in_front_of_it(self):
        """Drawn, with the keys, the knobs and PLAY's hold; once it is over, the import's progress shows."""
        self.queued.write_bytes(held.archive(self.wanted))
        self.menu_again(startup_ready=True)
        self.open_settings()
        before = self.shown()
        self.assertEqual(before[-1], 'tutorial')
        self.sim.set('a_slow_ms', 800)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        for act in self.acts():
            act()
        self.assertEqual(self.at(), '5 step 10')
        self.sim.advance(1000)
        self.assertEqual((self.report()['state'], self.shown()), (1, before))
        self.real_key(adopt.M4)
        self.until(lambda: self.shown()[-1] == 'progress', 'its progress')
        self.assertEqual(self.report()['state'], 1)
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.sim.settle()
        self.imported()
        self.assertEqual(self.shown()[-1], 'menu')

    def test_play_held_in_the_tutorial_ends_on_time_over_it(self):
        """The import waits seconds for one answer of A: the hold, the logo and the help go on inside that wait."""
        self.queued.write_bytes(held.archive(self.wanted))
        self.menu_again(startup_ready=True)
        self.open_settings()
        self.sim.set('a_slow_ms', 3000)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.sim.set('hold_clock', 1)
        self.sim.control('realkey %d 1' % adopt.PLAY)
        for ms, at in ((850, '3 step 1'), (100, '4 step 1'), (800, '4 step 1'), (150, '2 step 2')):
            self.sim.advance(ms)
            self.assertEqual(self.at(), at)
        self.sim.control('realkey %d 0' % adopt.PLAY)
        self.sim.set('hold_clock', 0)
        self.assertEqual(self.report()['state'], 1)
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.report().get('state') == 0, 'ended')

    def test_stop_leaves_it_for_the_next_start(self):
        self.begin()
        # Meanwhile an OS start, another import and an upload are refused; none of them stops it.
        for mode, name in (1, ''), (2, 'opxy-121'), (4, 'opxy-126'):
            self.assertEqual(self.held(lambda: device_jobs.converge(self.dev, mode, name))[0], ids.S_BUSY)
        self.assertEqual(self.held(lambda: self.dev.call(ids.CONTINUE))[0], ids.S_BUSY)
        self.assertEqual(self.held(lambda: self.dev.call(ids.TFW_PLAN, bytes(4)))[0], ids.S_BUSY)
        self.held(lambda: self.press(resume.STOP))
        self.sim.set('hold_clock', 0)
        self.left('Stopped: the next start imports it.')
        self.boot()
        self.entry('opxy-126', self.wanted)

    def test_the_menu_a_lost_connection_and_other_uploads_do_not_stop_it(self):
        self.begin()
        self.held(lambda: self.press(*range(10, 16)))
        self.dev.t.close()  # the cable
        self.dev = self.connect(hello=False)
        self.assertEqual(self.held(self.dev.hello)[0], ids.S_OK)
        sound = b'a sound pack' * 1000
        self.assertEqual(self.held(lambda: self.dev.list_dir('/yaffs2/xy-forever/inbox'))[0], ids.S_BUSY)
        self.sim.set('hold_clock', 0)
        self.sim.set('a_slow_ms', 0)
        # an upload waits for a job's end, as the website's
        self.assertEqual(host_write.put(self.dev, sound, '/yaffs2/xy-forever/inbox/other.tfw', say=str), 0)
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
        self.sim.set('hold_clock', 0)
        self.until(lambda: self.sim.status()['cuts'] > cuts, 'the cut')
        self.until(lambda: self.sim.status()['listening'], 'the restart')
        self.dev = self.connect(startup_ready=True)
        self.assertTrue(self.queued.exists())
        self.boot()
        self.entry('opxy-126', self.wanted)

    def test_too_little_space_leaves_it(self):
        self.queued.write_bytes(held.archive(self.wanted))
        self.menu_again(startup_ready=True)
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.left('Not enough space for the firmware.')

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
            self.assertRaisesRegex(Refused, "OP-XY 1.2.6 was not added. The .tfw can't be used: it may be damaged."),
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
        self.menu_again(startup_ready=True)
        self.assertEqual(self.dev.set_startup('opxy-127'), ids.S_OK)
        self.kept((self.inbox / 'opxy-127.tfw').read_bytes(), 'opxy-127')

    def kept(self, data, name):
        path = '/yaffs2/xy-forever/inbox/%s.tfw' % name
        with self.assertRaises(Refused) as said:
            firmware_tfw.add_firmware(self.dev, data, out=str)
        self.assertRegex(
            str(said.exception),
            r"^OP-XY 1\.2\.\d was not added\. The \.tfw can't be used: it may be damaged\. To add it again, remove %s first\.$"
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
        self.menu_again(startup_ready=True)
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 100), ('statfs_override', 1):
            self.sim.set(name, value)
        self.save('enable', 'test.tfw', ('pack,test.tfw', None))
        self.sim.advance(5000)  # its size read
        self.assertEqual(transport.unless_busy(self.dev, lambda: device_jobs.converge(self.dev, 1))[0], ids.S_OK)
        ended = self.until(lambda: (r := self.report()).get('state') == 2 and r, 'refused')
        self.assertRegex(ended['reason'], '^Not enough space: free ')
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.sim.settle()
        self.imported()

    def test_a_failure_that_can_pass_is_said_and_stays_queued(self):
        for name, value in ('statfs_block_bytes', 4096), ('statfs_free_blocks', 1), ('statfs_override', 1):
            self.sim.set(name, value)
        self.assertEqual(
            self.send(),
            'OP-XY 1.2.6 (opxy-126): queued (Not enough space for the firmware). The OP-XY unpacks it at the next start.',
        )
        self.assertTrue(self.queued.exists())

    def test_only_the_upload_is_imported(self):
        """Changes waiting for the next start stay waiting, and the uploads it needs a start for are refused."""
        (self.inbox / 'mine.tfw').write_bytes(b'a sound pack' * 9)
        self.queued.write_bytes(held.archive(self.wanted))
        (self.inbox / 'opxy-127.tfw').write_bytes(held.archive(self.wanted, version=(1, 2, 7, 0)))
        (self.library / 'opxy-121').rename(self.base / 'outside-library')
        (self.inbox / 'opxy-121.tfw').write_bytes(held.archive(self.files, version=(1, 2, 1, 0)))
        self.menu_again(startup_ready=True)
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
        self.menu_again(startup_ready=True)
        self.assertEqual(device_jobs.converge(self.dev, device_jobs.IMPORT, 'opxy-126')[0], ids.S_BUSY)

    def first(self, plan=False):
        """No import has saved the factory files yet, and changes wait for the next start. plan: a change applied with
        SHIFT + m4 and the upload sent, all in this menu session."""
        self.listing = self.base / 'content-official/managed.sha256'
        self.listing.unlink()
        (self.inbox / 'mine.tfw').write_bytes(b'a sound pack' * 9)
        if plan:
            (self.inbox / 'old.tfw').write_bytes(b'another sound pack' * 9)
            self.menu_again(startup_ready=True)
            self.save('delete', 'old.tfw', (self.saved()[0], 'old.tfw'))
            for name, pressed in ('shift', 1), ('m4', 1), ('m4', 0), ('shift', 0):
                self.key(xyf_host.KEYS[name], pressed)
            self.until(lambda: self.lines('menu: plan ended, the menu stays'), 'the plan')
            self.sim.settle()
            self.assertFalse((self.inbox / 'old.tfw').exists())
            with held.next_start():
                self.assertIn('queued', self.send())
        else:
            self.queued.write_bytes(held.archive(self.wanted))
            self.menu_again(startup_ready=True)
        self.save('delete', 'mine.tfw', (self.saved()[0], 'mine.tfw'))

    def at_step(self, step, label):
        """The first import asked for, slowed, and seen in this step."""
        self.first()
        self.sim.set('a_slow_ms', 20)
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)

        def there():
            code, now = device_jobs.job_status(self.dev)
            return code == ids.S_OK and (now['plan_step'], now['plan_steps'], now['plan_label']) == (step, 2, label)

        self.until(there, label)
        self.assertEqual(self.listing.exists(), step == 2)  # the factory files before anything of the import
        self.assertFalse((self.library / 'opxy-126').exists())
        self.assertTrue(self.queued.exists())

    def test_the_first_import_saves_the_factory_files_before_it(self):
        """Its steps count from 1, also after another plan."""
        self.first(plan=True)
        logged = len(self.sim.log.read_text(errors='replace').splitlines())
        self.sim.set('a_slow_ms', 20)  # each file's dots seen
        state = [(slot.name, slot.read_bytes()) for slot in sorted(self.base.glob('state-*.json'))]
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.until(lambda: self.report().get('state') == 0, 'ended')
        self.sim.settle()
        self.imported()
        self.assertEqual(self.dots(logged), 'the plan done, its dots never back')
        steps = [x.split(' plan_now=')[1].split(' dots=')[0] for x in self.log()[logged:] if ' plan_now=' in x]
        self.assertEqual([s for s in dict.fromkeys(steps) if s[0] != '0'], ['1 plan_steps=2', '2 plan_steps=2'])
        lit = [int(line.split('dots=')[1].split()[0]) for line in self.lines('bar shown: step=1 ')]
        self.assertTrue(any(0 < dots < 200 for dots in lit), lit)  # they follow the factory files' count
        self.assertEqual(max(lit), 200)
        self.assertTrue(self.lines('progress: the dot moves'))  # at its own pace, by the clock it is drawn by
        self.assertEqual(self.listing.read_bytes(), adopt.official_list(self.files))
        for path, data in self.files.items():
            self.assertTrue((self.root / 'content' / path).samefile(self.blob(data)), path)
        # what waits for the next start still waits
        self.assertTrue((self.inbox / 'mine.tfw').exists())
        self.assertEqual(self.saved()[1], 'mine.tfw')
        self.assertEqual([(slot.name, slot.read_bytes()) for slot in sorted(self.base.glob('state-*.json'))], state)

    def test_the_first_import_without_a_factory_list(self):
        """OP-XY 1.2.1's list is made first; with no 1.2.1 either there are no factory files to save."""
        for stock in True, False:
            with self.subTest(stock=stock):
                for listing in self.base.rglob('content.sha256'):
                    listing.unlink()
                if not stock:
                    shutil.rmtree(self.library)
                    self.library.mkdir()
                self.first()
                self.assertEqual(self.ask('opxy-126'), ids.S_OK)
                self.until(lambda: self.report().get('state') == 0, 'ended')
                self.sim.settle()
                self.imported()
                self.assertEqual(self.listing.exists(), stock)

    def test_stop_while_the_factory_files_are_saved_leaves_the_upload(self):
        """They are saved to the end, as at a start; the import does not begin."""
        self.at_step(1, 'Saving factory content')
        self.assertEqual(self.report()['job'], 0)
        self.press(resume.STOP)
        self.left('Stopped: the next start imports it.')
        self.assertTrue(self.listing.exists())
        self.boot()
        self.entry('opxy-126', self.wanted)

    def cut_then_start(self, step, label):
        self.at_step(step, label)
        cuts = self.sim.status()['cuts']
        self.sim.set('cut_after', 3)
        self.sim.set('a_slow_ms', 0)
        self.until(lambda: self.sim.status()['cuts'] > cuts, 'the cut')
        self.until(lambda: self.sim.status()['listening'], 'the restart')
        self.dev = self.connect(startup_ready=True)
        self.assertTrue(self.queued.exists())
        self.assertEqual(self.listing.exists(), step == 2)
        self.boot()
        self.entry('opxy-126', self.wanted)
        self.assertEqual(self.listing.read_bytes(), adopt.official_list(self.files))

    def test_a_cut_while_the_factory_files_are_saved_leaves_both_to_the_next_start(self):
        self.cut_then_start(1, 'Saving factory content')

    def test_a_cut_in_the_first_import_leaves_it_to_the_next_start(self):
        self.cut_then_start(2, 'Importing OP-XY 1.2.6')

    def test_factory_files_that_cannot_be_saved_leave_the_upload(self):
        """A folder at a blob's name (test_sim_firmware_held.py)."""
        self.first()
        for data in set(self.files.values()):
            self.blob(data).unlink()
            self.blob(data).mkdir()
        self.menu_again(startup_ready=True)
        said = []
        firmware_tfw.add_firmware(self.dev, self.queued.read_bytes(), out=said.append)
        self.assertEqual(
            said[-1],
            "OP-XY 1.2.6 (opxy-126): already queued (Can't save the factory content). "
            'The OP-XY unpacks it at the next start.',
        )
        self.assertEqual(self.report()['job'], 0)  # no job of the import's: its file is not to blame
        self.assertTrue(self.queued.exists())
        self.assertFalse(self.listing.exists())


for name in [n for n in dir(held.Held) if n.startswith('test_')]:
    setattr(ImportNow, name, None)  # Held's own
