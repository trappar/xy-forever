"""Taking over a pack, in the simulator: a pack in content/dlc without our records (teenage engineering's updater put it there) is
on until it is turned off. Turned off (the Content page's knob 2, saved in config.json's off list), the next boot's plan
takes it over in place first, then turns it off as any pack: each file sealed into the blob store (blobs/<sha256>,
mode 0444; a blob there already is used) and linked back over its live name, then our records. Deleted, it goes as it
is. A power cut anywhere in the take-over leaves every live file readable with its bytes, and the next start goes on.
Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import json
import shutil
import struct
import time
import unittest

import pytest
import test_sim_pack_import as I
from test_sim_packs_at_boot import row
from test_sim_stop_resume import FINISHED, MARK, PLAN_RUNNING

from xy_forever import bounds, device_jobs, native_json
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import xyf_host

CLICK2 = xyf_host.KEYS['click2']
STOP = xyf_host.KEYS['stop']
THEIRS = {  # its files as the updater left them: several pieces, an empty one, a nested one, one whose blob is there
    'manifest.json': b'{"folder":"theirs","name":"Theirs"}',
    'samples/kick.wav': I.SAMPLE + bytes(range(256)) * 40,
    'samples/snare.wav': I.SAMPLE * 3,
    'samples/empty.wav': b'',
    'samples/deep/hat.wav': b'hat' * 3000,
    'shared.wav': b'the same bytes as a blob already kept',
}
SHARED = hashlib.sha256(THEIRS['shared.wav']).hexdigest()


def sha(data):
    return hashlib.sha256(data).hexdigest()


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class PackTakeOver(I.PackSetup):
    def seeded(self):
        self.theirs = self.root / 'content/dlc/theirs'
        for name, data in THEIRS.items():
            (self.theirs / name).parent.mkdir(parents=True, exist_ok=True)
            (self.theirs / name).write_bytes(data)
        blobs = self.root / 'xy-forever/blobs'
        blobs.mkdir(parents=True, exist_ok=True)
        (blobs / SHARED).write_bytes(THEIRS['shared.wav'])
        (blobs / SHARED).chmod(0o444)
        self.shared_inode = (blobs / SHARED).stat().st_ino

    def off(self):
        """config.json's off list as "a,b", None when it names none."""
        path = self.root / I.CONFIG
        desired = native_json.config_read(path.read_bytes())['desired'] if path.exists() else {}
        return ','.join(desired.get('off', ())) or None

    def turn_off_on_the_content_page(self):
        """Home's Content row, the pack's row once read (on), its knob 2 pressed: off, saved in the off list."""
        (self.inbox / 'test.tfw').unlink()  # the pack alone on the page
        for k in row(1):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 1))[0], ids.S_OK)
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, 0))[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while not [x for x in self.sim.log.read_text(errors='replace').splitlines() if '] pack row: Theirs | 1 |' in x]:
            self.assertLess(time.monotonic(), deadline, 'the row, on')
            self.sim.advance(100)
        for pressed in (1, 0):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', CLICK2, pressed))[0], ids.S_OK)
        while self.off() != 'theirs':
            self.assertLess(time.monotonic(), deadline, self.off())
            self.sim.advance(100)

    def live_as_found(self, folder):
        """Every file of the pack at folder readable, with the bytes the updater left."""
        for name, data in THEIRS.items():
            self.assertEqual((folder / name).read_bytes(), data, name)

    def taken_over(self, folder):
        """As an imported pack: each file its sealed blob's own inode, and our records."""
        self.live_as_found(folder)
        blobs = self.root / 'xy-forever/blobs'
        for name, data in THEIRS.items():
            path, blob = folder / name, blobs / sha(data)
            self.assertEqual(path.stat().st_ino, blob.stat().st_ino, name)
            self.assertEqual(path.stat().st_mode & 0o777, 0o444, name)
        self.assertEqual((blobs / SHARED).stat().st_ino, self.shared_inode)  # the blob there was used
        records = self.root / 'xy-forever/pack-records/theirs'
        refs = (records / 'xyf-pack-v1.sha256').read_bytes()
        self.assertEqual(
            refs, b''.join(b'%s  %s\n' % (sha(THEIRS[n]).encode(), n.encode()) for n in sorted(THEIRS, key=str.encode))
        )
        record = json.loads((records / 'xyf-pack.json').read_bytes())
        self.assertEqual(
            {k: record[k] for k in ('sha256', 'runs_on', 'bytes', 'files')},
            {'sha256': sha(refs), 'runs_on': 'official', 'bytes': sum(map(len, THEIRS.values())), 'files': 6},
        )
        self.assertNotIn('source', record)
        self.assertFalse((self.root / 'xy-forever/tmp/pkg-take').exists())

    def test_turned_off_it_is_taken_over_then_off_and_on_again_as_ours(self):
        self.turn_off_on_the_content_page()
        leftover = self.root / 'xy-forever/tmp/pkg-take/old'  # a cut take-over's, more names than one
        leftover.mkdir(parents=True)
        for i in range(12):
            (leftover / f'{i}').touch()
        self.sim.set('a_slow_ms', 5)  # one a pass
        self.assertEqual(
            self.boot(), [(1, 3, 'Taking over Theirs'), (2, 3, 'Turning off Theirs'), (3, 3, 'Saving settings')]
        )
        self.assertFalse(self.theirs.exists())
        self.taken_over(self.root / 'xy-forever/packs/theirs')
        self.assertIsNone(self.off())  # ours now: the list governs it
        self.assertEqual(self.change('enable', 'theirs'), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while 'theirs' not in (self.saved()[0] or '').split(','):
            self.assertLess(time.monotonic(), deadline, self.saved())
            self.sim.advance(100)
        self.assertEqual(self.boot(shown=False), [(1, 1, 'Turning on Theirs')])
        self.taken_over(self.theirs)

    def test_deleted_it_goes_as_it_is(self):
        self.assertEqual(self.change('delete', 'theirs'), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while self.saved()[1] != 'theirs':
            self.assertLess(time.monotonic(), deadline, self.saved())
            self.sim.advance(100)
        self.assertEqual(self.boot(), [(1, 3, 'Deleting Theirs'), (2, 3, 'Freeing space'), (3, 3, 'Saving settings')])
        self.assertFalse(self.theirs.exists())
        self.assertFalse((self.root / 'xy-forever/pack-records/theirs').exists())
        self.assertFalse((self.root / 'xy-forever/packs/theirs').exists())

    def test_stop_in_the_take_over_then_a_start_holding_play_finishes_it_and_the_menu_stays(self):
        """STOP while files are taken over: the plan stops, the pack works as found; the next start holding PLAY
        goes on (why_resume) and the menu stays."""
        self.assertEqual(self.change('disable', 'theirs'), ids.S_OK)
        self.until(lambda: self.off() == 'theirs', 'the off list saved')
        self.sim.set('a_slow_ms', 10)
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.held(self.stop_in_the_take_over)
        self.live_as_found(self.theirs)
        self.assertFalse((self.root / 'xy-forever/pack-records/theirs').exists())
        self.sim.set('a_slow_ms', 0)
        self.sim.control('power play')
        self.until(lambda: self.sim.status()['listening'], 'the start')
        self.dev = self.connect(startup_ready=True)
        self.until(lambda: self.finished(), 'the plan finished')
        self.until(lambda: device_jobs.converge(self.dev, 0)[1].get('state') == 0, 'the menu')
        self.assertEqual(self.sim.status()['a'], 'running')  # the menu, not the OS
        self.taken_over(self.root / 'xy-forever/packs/theirs')
        self.assertIsNone(self.off())

    def stop_in_the_take_over(self):
        self.converge()
        self.until(lambda: self.taking(), 'the take-over step')
        for pressed in (1, 0):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', STOP, pressed))[0], ids.S_OK)
        self.until(lambda: device_jobs.converge(self.dev, 0)[1].get('state') == 2, 'the plan stopped')
        self.assertEqual(device_jobs.converge(self.dev, 0)[1]['reason'], 'Stopped: the next start goes on from here.')

    def taking(self):
        code, f = device_jobs.job_status(self.dev)
        return code == ids.S_OK and f['plan_label'] == 'Taking over Theirs'

    @pytest.mark.gate  # a start and a cut for each storage operation of the take-over
    def test_a_power_cut_anywhere_in_the_take_over_leaves_it_working_and_the_next_start_goes_on(self):
        """The off list saved; then, from that same disk each time, the plan started and cut after its at-th storage
        operation, for every operation of the take-over step (each file's sealed copy, its blob, its link over its
        name, the records, the scratch's sweep). At each cut every live file reads as found; the start after it (PLAY
        held) goes on and ends as an uninterrupted run would."""
        self.assertEqual(self.change('disable', 'theirs'), ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while self.off() != 'theirs':
            self.assertLess(time.monotonic(), deadline, self.off())
            self.sim.advance(100)
        self.sim.settle()
        seed = self.root.parent / 'seed'
        shutil.copytree(self.root, seed, symlinks=True)
        self.sim.set('hold_clock', 1)  # device time moves by the test's advances alone: each run as the last
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        first, last = self.take_over_window(seed)
        self.assertGreater(last - first, 48)  # every file's copy, blob and link, and the records
        for at in range(first, last + 2):
            with self.subTest(cut_after=at):
                self.restore(seed)
                cuts = self.sim.status()['cuts']
                self.converge(cut_after=at)
                self.until(lambda: self.sim.status()['cuts'] == cuts + 1, 'the cut')
                live = self.theirs if self.theirs.exists() else self.root / 'xy-forever/packs/theirs'
                self.live_as_found(live)  # at the cut
                self.until(lambda: self.sim.status()['listening'], 'the restart')
                self.dev = self.connect(startup_ready=True)
                self.until(lambda: self.finished(), 'the plan finished')
                self.taken_over(self.root / 'xy-forever/packs/theirs')
                self.assertFalse(self.theirs.exists())
                self.assertIsNone(self.off())

    def take_over_window(self, seed):
        """The storage operations, counted from menu.converge, to cut after: (the first, the last). First: the one that
        writes the plan's record, found by cutting (a sample could come many operations later), as a cut from there on
        goes on at the next start. Last: the take-over step's."""
        mark = self.root / MARK
        for first in range(1, 20):
            self.restore(seed)
            cuts = self.sim.status()['cuts']
            self.converge(cut_after=first)
            self.until(lambda: self.sim.status()['cuts'] == cuts + 1, 'the cut')
            if mark.exists() and mark.read_text() == PLAN_RUNNING:
                break
            self.until(lambda: self.sim.status()['listening'], 'the restart')
        else:
            self.fail("the plan's record never written")
        self.until(lambda: self.sim.status()['listening'], 'the restart')
        self.restore(seed)
        ops = self.sim.status()['storage_ops']
        self.converge()
        seen = False
        while not self.finished():
            taking = self.taking()
            done = self.sim.status()['storage_ops'] - ops
            if seen and not taking:
                return first, done
            seen = seen or taking
            self.sim.advance(2)
        self.fail('the take-over step never seen')

    def converge(self, cut_after=0):
        """menu.converge mode 1, as PLAY on the menu's first row; cut_after: a power cut after that many storage
        operations from here."""
        self.sim.set('cut_after', cut_after)
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while (code := device_jobs.converge(self.dev, 1)[0]) == ids.S_BUSY:
            self.assertLess(time.monotonic(), hang_deadline)
            self.sim.advance(10)
        self.assertEqual(code, ids.S_OK)

    def finished(self):
        mark = self.root / MARK
        return mark.exists() and mark.read_text().startswith(FINISHED)

    def until(self, cond, what):
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while not cond():
            self.assertLess(time.monotonic(), hang_deadline, what)
            self.sim.advance(10)

    def restore(self, seed):
        """The disk as saved (the off list, the pack as found), then a start holding PLAY: the menu."""
        self.sim.set('cut_after', 0)
        shutil.rmtree(self.root)
        sim.copy_seed(seed, self.root)
        self.shared_inode = (self.root / 'xy-forever/blobs' / SHARED).stat().st_ino
        self.sim.control('power play')
        self.until(lambda: self.sim.status()['listening'], 'the start')
        self.dev = self.connect(startup_ready=True)
