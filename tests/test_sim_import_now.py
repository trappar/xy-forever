"""A firmware upload unpacked right after it, at the menu (menu.converge mode 4): it stays in the menu, and whatever
stops it leaves the upload for the next start."""

import unittest

import pytest
import test_sim_adopt as adopt
import test_sim_firmware_held as held
import test_sim_pack_import as packs
import test_sim_stop_resume as resume

from xy_forever import device_jobs, firmware_tfw, host_write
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
        self.assertEqual(self.send(), 'OP-XY 1.2.6 (opxy-126): ready.')
        self.imported()
        self.assertEqual(self.ask('opxy-126'), ids.S_STATE)
        self.assertEqual(self.ask('opxy-127'), ids.S_NOT_FOUND)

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

    def test_a_damaged_upload_says_so(self):
        self.queued.write_bytes(held.archive(self.wanted, damaged=['samples/new00.wav']))
        self.restart_menu()
        self.assertEqual(self.ask('opxy-126'), ids.S_OK)
        self.left('Failed: the .tfw is not usable.')

    def test_the_first_import_waits_for_a_start(self):
        """It saves the factory files first: the start's plan does that."""
        (self.base / 'content-official/managed.sha256').unlink()
        self.assertIn('at the next start', self.send())
        self.boot()
        self.entry('opxy-126', self.wanted)


for name in [n for n in dir(held.Held) if n.startswith('test_')]:
    setattr(ImportNow, name, None)  # Held's own
