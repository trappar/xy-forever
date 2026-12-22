"""STOP and a power cut in the boot plan, in the simulator. STOP stops the running step at once (a pack import)
and the menu stays; what is done stays done, and the plan's record (xy-forever/converged.json,
converge.hpp plan_running_text) says the plan did not finish. The next start goes on before anything else: a
start holding PLAY (the menu's why_resume, the menu stays after it) or a plain power-on (A doubts the record, the plan
runs, then the OS). Finished steps do not run again: an import goes on from its progress record (or, in the blob
phase, from the members already linked). Each ends as an uninterrupted run would.
Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import struct
import time
import unittest

import pytest
import test_sim_pack_import as I
from sim_base import STOP

from xy_forever import bounds, device_jobs, menu_log, native_json
from xy_forever.usb_proto import ids

MARK = 'xy-forever/converged.json'
TMP = 'xy-forever/tmp'
PLAN_RUNNING = native_json.record(native_json.CONVERGED_SCHEMA, {'plan': 'running'}).decode()
FINISHED = PLAN_RUNNING.split('"plan"')[0] + '"inputs":'  # a fingerprint: the plan finished
STOPPED = 'Stopped: the next start goes on from here.'
MEMBERS = 300  # past one progress record (usb_menu_pack_import.cpp progress_members: every 256 members)
RECORDED = 256
ENTRIES = MEMBERS + 2  # the archive's members: the samples, the manifest and the marker (partial_upgrade)
SMALL = 20  # a pack for the phases after the extraction (no progress record needed)
BLOB_RENAMES = SMALL + 1  # its blob phase: each member's file into its blob (its link is made in the same request)

PLAN_RENAMES = 2  # before a plan's first step: its record


def rows(folder='fixture', count=MEMBERS):
    out = [
        (I.PREFIX + 'partial_upgrade', b''),
        (I.PREFIX + 'dlc/%s/manifest.json' % folder, b'{"folder":"%s"}' % folder.encode()),
    ]
    out += [
        (I.PREFIX + 'dlc/%s/samples/%03d.wav' % (folder, i), I.SAMPLE + folder.encode() + struct.pack('<I', i) * 4)
        for i in range(count)
    ]
    return out


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class ImportStopResume(unittest.TestCase):
    """A pack import in the boot plan, stopped or cut in each of its phases."""

    sim_setup, content_listed = I.PackSetup.setUp, I.PackSetup.content_listed
    connect = I.PackSetup.connect
    wait = I.PackSetup.wait
    change = I.PackSetup.change
    saved = I.PackSetup.saved
    save = I.PackSetup.save
    held = I.PackSetup.held

    def setUp(self):
        self.sim_setup()
        self.rows = rows()
        (self.inbox / 'test.tfw').write_bytes(I.signed(I.container(I.package(self.rows))))
        self.save('enable', 'test.tfw', ('test.tfw', None))

    def small(self):
        """The pack turned on is a small one (the phases after the extraction)."""
        self.rows = rows(count=SMALL)
        (self.inbox / 'test.tfw').write_bytes(I.signed(I.container(I.package(self.rows))))

    def key(self, k):
        for pressed in (1, 0):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, pressed))[0], ids.S_OK)

    def converge(self):
        """menu.converge mode 1, as PLAY on the menu's first row."""
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while (code := device_jobs.converge(self.dev, 1)[0]) == ids.S_BUSY:
            self.assertLess(time.monotonic(), hang_deadline)
            self.sim.advance(50)
        self.assertEqual(code, ids.S_OK)

    def report(self):
        """menu.converge's report ({} while an import answers busy)."""
        code, f = device_jobs.converge(self.dev, 0)
        self.assertIn(code, (ids.S_OK, ids.S_BUSY))
        return f if code == ids.S_OK else {}

    def until(self, cond, what):
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while not (got := cond()):
            if time.monotonic() > hang_deadline:
                tail = self.sim.log.read_text(errors='replace').splitlines()[-80:]
                self.fail('%s\n%s' % (what, '\n'.join(tail)))
            self.sim.advance(20)
        return got

    def pack_step(self):
        """job.status of test.tfw's import step (its detail: the .tfw, then the folder): (linked: members linked to
        their blobs while it runs, at least, steps: members extracted this run), (0, 0) while another job is the latest.
        Its done counts a file seven eighths when extracted, whole when linked: done * 8 - total * 7 linked."""
        code, f = device_jobs.job_status(self.dev)
        if code != ids.S_OK or f['detail'] not in ('test.tfw', 'fixture'):
            return 0, 0
        return max(0, f['done'] * 8 - f['total'] * 7), f['steps']

    def extracted(self):
        """Members the running import extracted so far (job.status steps)."""
        return self.pack_step()[1]

    def extracting(self, at_least):
        """The plan started, and at_least members extracted (A slowed: each about 30 ms of device time). The clock is
        held from before the start, and stays so: the import goes no further than the test's advances, however slow
        the host."""
        self.sim.set('a_slow_ms', 20)
        self.sim.set('hold_clock', 1)
        self.held(self.converge)
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while (n := self.held(self.extracted)) < at_least:
            self.assertLess(time.monotonic(), hang_deadline, n)
            self.sim.advance(max(20, (at_least - n) * 25))
        self.assertLess(n, len(self.rows) - 1)
        return n

    def linked(self):
        """Members the running import linked to their blobs (job.status done)."""
        return self.pack_step()[0]

    def blobs_linked(self):
        """The pack's files on the disk that are their blob and a link to it, wherever the pack's folder is."""
        blobs = {self.root / 'xy-forever/blobs' / hashlib.sha256(d).hexdigest() for n, d in self.rows if '/dlc/' in n}
        return sum(blob.exists() and blob.stat().st_nlink == 2 for blob in blobs)

    def mark(self):
        path = self.root / MARK
        return path.read_text() if path.exists() else None

    def resumable(self):
        return sorted(p.name for p in (self.root / TMP).glob('pkg-r-*'))

    def stop_in_the_extraction(self):
        """STOP past the first progress record: the plan stops, its record and the import's progress kept. The
        members extracted by then."""
        self.extracting(RECORDED + 10)
        self.held(lambda: self.key(STOP))
        self.sim.set('hold_clock', 0)
        self.sim.set('a_slow_ms', 0)
        f = self.until(lambda: (r := self.report()).get('state') == 2 and r, 'stopped')
        self.assertEqual(f['reason'], STOPPED)
        stopped_at = self.extracted()
        self.assertLess(stopped_at, MEMBERS + 1)  # in the extraction
        self.assertEqual(self.mark(), PLAN_RUNNING)
        kept = self.resumable()
        self.assertEqual([name[-3:] for name in kept[1:]], ['.p0', '.p1'], kept)
        self.assertFalse(self.retained.exists() or self.live.exists())
        self.assertTrue((self.inbox / 'test.tfw').exists())
        return stopped_at

    def cut_plan(self, rename, disk, want):
        """A plan, the power cut after its rename-th rename (disk() is want then); the next start finishes it."""
        cuts = self.sim.status()['cuts']
        self.sim.set('hold_clock', 1)
        self.sim.set('rename_fault_kind', 2)
        self.sim.set('rename_fault', rename)
        self.held(self.converge)
        self.until(lambda: self.sim.status()['cuts'] == cuts + 1, 'the cut')
        self.assertEqual(disk(), want)
        self.sim.set('hold_clock', 0)
        self.until(lambda: self.sim.status()['listening'], 'the restart')
        self.dev = self.connect(startup_ready=True)
        self.until(lambda: (self.mark() or '').startswith(FINISHED), 'the plan finished')

    def cut_replacement(self, blobs=False):
        """The imported pack marked for deletion and its .tfw put in again, turned on: the power cut once the new copy
        is in and its .tfw gone, before the marks are cleared; or (blobs) in its blob phase, a member's file its blob,
        not linked back. The next start keeps the new copy."""
        tfw = self.inbox / 'test.tfw'
        self.save('delete', 'fixture', ('fixture', 'fixture'))
        tfw.write_bytes(I.signed(I.container(I.package(self.rows))))
        self.save('enable', 'test.tfw', ('fixture,test.tfw', 'fixture'))
        # the delete's two, the import's blobs, its records, its pack, its link; then the settings
        rename = PLAN_RENAMES + 2 + (BLOB_RENAMES // 2 if blobs else BLOB_RENAMES + 3) + 1
        self.cut_plan(rename, lambda: (self.live.exists(), tfw.exists()), (not blobs, blobs))
        self.imported()

    def cut_delete(self):
        """The imported pack deleted, the power cut after its folder's rename, before its records': the next start ends
        the delete, and nothing keeps the pack's files."""
        self.save('delete', 'fixture', ('fixture', 'fixture'))
        blobs = self.root / 'xy-forever/blobs'
        own = {line.split()[0] for line in (self.records / 'xyf-pack-v1.sha256').read_text().splitlines()}
        self.assertLessEqual(own, {p.name for p in blobs.iterdir()})
        self.cut_plan(PLAN_RENAMES + 1, lambda: (self.live.exists(), self.records.exists()), (False, True))
        self.assertFalse(self.records.exists())
        self.assertFalse(own & {p.name for p in blobs.iterdir()})
        self.assertIsNone(self.saved()[1])
        # its folder in tmp/, for the next start's sweep
        self.assertEqual([name[:14] for name in self.leftovers()], ['pkg-v1-delete-'])

    def failed_delete(self):
        """The imported pack deleted, its records' rename refused: the mark stays, and PLAY again ends the delete."""
        self.save('delete', 'fixture', ('fixture', 'fixture'))
        self.sim.set('rename_fault_kind', 1)
        self.sim.set('rename_fault', PLAN_RENAMES + 2)
        self.held(self.converge)
        self.assertIn(
            'Deleting', self.until(lambda: (r := self.report()).get('state') == 2 and r, 'the failure')['reason']
        )
        self.assertEqual((self.live.exists(), self.records.exists()), (False, True))
        self.sim.advance(3000)  # the packs read again
        self.sim.settle()
        self.assertEqual(self.saved()[1], 'fixture')
        self.held(self.converge)
        self.until(lambda: self.sim.status()['b'] == 'os', 'the OS')
        self.assertFalse(self.records.exists())
        self.assertIsNone(self.saved()[1])

    def cut(self, armed, at_least=1):
        """A power cut armed by armed() once at_least members are extracted; the start after it holds PLAY (the
        simulator's). Returns the disk at the cut (resumable names, records, retained, live; self.linked_at_cut:
        blobs_linked). Until then the clock is held and A slow, so nothing gets past its next request to A but by the
        test's advances: the restarted plan goes on by itself and would clear them if the host were slow to look."""
        self.extracting(at_least)
        cuts = self.sim.status()['cuts']
        armed()
        self.until(lambda: self.sim.status()['cuts'] == cuts + 1, 'the cut')
        at_cut = self.resumable(), self.records.exists(), self.retained.exists(), self.live.exists()
        self.linked_at_cut = self.blobs_linked()
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.until(lambda: self.sim.status()['listening'], 'the restart')
        self.dev = self.connect(startup_ready=True)
        return at_cut

    def goes_on(self, tfw_left=False):
        """The start after: the menu's why_resume finishes the plan; the menu stays."""
        self.until(lambda: (self.mark() or '').startswith(FINISHED), 'the plan finished')
        self.until(lambda: self.report().get('state') == 0, 'the menu')
        self.assertEqual(self.sim.status()['a'], 'running')  # the menu, not the OS
        self.imported(tfw_left)
        done = [line for line in menu_log.live(self.dev)[3] if ' plan: done | Importing a content pack | ' in line]
        return int(done[-1].rsplit(' | ', 1)[1]) if done else 0  # the members this run extracted

    def imported(self, tfw_left=False):
        """As an uninterrupted run leaves it: the pack on, its records, its .tfw gone, nothing left in tmp/. tfw_left: a
        cut before the .tfw's delete leaves it to the menu (test_sim_packs_at_boot's three packs)."""
        unpacked = 0
        refs = []
        for name, data in self.rows:
            if '/dlc/' not in name:
                continue
            relative = name.split('/dlc/fixture/', 1)[1]
            sample = self.live / relative
            digest = hashlib.sha256(data).hexdigest()
            self.assertEqual(sample.read_bytes(), data, relative)
            self.assertEqual(sample.stat().st_ino, (self.root / 'xy-forever/blobs' / digest).stat().st_ino, relative)
            unpacked += len(data)
            refs.append('%s  %s' % (digest, relative))
        self.assertEqual((self.records / 'xyf-pack-v1.sha256').read_text().splitlines(), refs)
        record = native_json.parse((self.records / 'xyf-pack.json').read_bytes(), native_json.PACK_SCHEMA)
        self.assertEqual((record['source'], record['runs_on'], record['bytes']), ('test.tfw', 'official', unpacked))
        self.assertIn('fixture', self.saved()[0].split(','))
        self.assertIsNone(self.saved()[1])
        self.assertEqual((self.inbox / 'test.tfw').exists(), tfw_left)
        self.assertEqual(self.leftovers(), [])

    def leftovers(self):
        """tmp/ but what the next start's sweep removes: records an import replaced (moved aside), the progress
        records of an import a cut stopped after its pack was published."""
        return sorted(p.name for p in (self.root / TMP).iterdir() if not p.name.endswith(('-stale', '.p0', '.p1')))

    def test_stop_in_the_blob_phase_then_a_start_holding_play_goes_on(self):
        """STOP while members become blobs: the next start extracts nothing again, links the rest."""
        self.small()
        self.sim.set('a_slow_ms', 20)
        self.sim.set('hold_clock', 1)  # as in extracting
        self.held(self.converge)
        hang_deadline = time.monotonic() + bounds.WAIT_S
        while (linked := self.held(self.linked)) < SMALL // 3:
            self.assertLess(time.monotonic(), hang_deadline, linked)
            self.sim.advance(100 if not linked else 20)  # a member is one request, 20 ms: 500 ms would link them all
        self.held(lambda: self.key(STOP))
        self.sim.set('hold_clock', 0)
        self.sim.set('a_slow_ms', 0)
        self.assertEqual(self.until(lambda: (r := self.report()).get('state') == 2 and r, 'stopped')['reason'], STOPPED)
        self.assertIn(self.blobs_linked(), range(SMALL // 3, SMALL + 1))  # some of the pack's SMALL + 1 files
        self.assertEqual(self.mark(), PLAN_RUNNING)
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.assertEqual(self.goes_on(), 0)

    @pytest.mark.gate  # 300 members: past a progress record
    def test_stop_in_the_second_import_then_a_start_holding_play_goes_on_from_it(self):
        """STOP while the second pack's members are extracted. The next start (PLAY held) does not import the first
        pack again (a finished step) and extracts only the members after the STOP (the one it cut short again)."""
        small = [(I.PREFIX + 'partial_upgrade', b''), (I.PREFIX + 'dlc/first/manifest.json', b'{"folder":"first"}')]
        (self.inbox / 'a.tfw').write_bytes(I.signed(I.container(I.package(small))))
        self.assertEqual(self.change('enable', 'a.tfw'), ids.S_OK)
        self.until(lambda: 'a.tfw' in (self.saved()[0] or '').split(','), 'a.tfw saved on')
        stopped_at = self.stop_in_the_extraction()
        self.assertTrue((self.root / 'content/dlc/first').exists())
        self.assertEqual(self.steps(), ['1/3 | Importing first', '2/3 | Importing a content pack'])
        self.sim.control('power play')
        self.sim.wait_listening(30.0)
        self.dev = self.connect()
        self.assertIn(self.goes_on(), (MEMBERS + 1 - stopped_at, MEMBERS + 2 - stopped_at))
        self.assertEqual(self.steps(), ['1/2 | Importing a content pack', '2/2 | Saving settings'])
        self.assertEqual(sorted(self.saved()[0].split(',')), ['first', 'fixture'])

    def steps(self):
        """This boot's plan steps (the menu log's lines from B)."""
        marker = ' plan: step | '
        return [line.split(marker, 1)[1] for line in menu_log.live(self.dev)[3] if marker in line]

    @pytest.mark.gate  # 300 members: past a progress record
    def test_a_cut_in_the_extraction_goes_on_from_the_record(self):
        self.cut(lambda: self.sim.set('cut_after', 3), RECORDED + 5)
        self.assertEqual(self.goes_on(), ENTRIES - RECORDED)  # from the record's member on (an archive index)

    def test_a_cut_in_the_blob_phase_goes_on(self):
        self.small()
        # the cut right after a member's file became its blob, before its link: the resume links it
        (staging, *records), *_ = self.cut(
            lambda: (self.sim.set('rename_fault_kind', 2), self.sim.set('rename_fault', BLOB_RENAMES // 2 + 1))
        )
        self.assertEqual(records, [staging + '.p0'])  # its record at the extraction's end
        self.assertEqual(self.goes_on(), 0)  # nothing extracted again
        self.cut_replacement()

    def test_a_cut_after_a_members_link_goes_on(self):
        """The other half of that request: the member's link is made, its answer never comes."""
        self.small()
        self.cut(lambda: (self.sim.set('link_fault_kind', 2), self.sim.set('link_fault', BLOB_RENAMES // 2 + 1)))
        self.assertEqual(self.linked_at_cut, BLOB_RENAMES // 2 + 1)
        self.assertEqual(self.goes_on(), 0)

    def test_a_refused_link_stops_the_import_and_the_next_one_works(self):
        """A member's file is its blob already when its link is refused: the import fails, no pack; the blob is whole
        and the next import uses it."""
        self.small()
        self.converge()
        self.sim.set('link_fault_kind', 1)
        self.sim.set('link_fault', BLOB_RENAMES // 2 + 1)
        reason = self.until(lambda: (r := self.report()).get('state') == 2 and r, 'failed')['reason']
        self.assertEqual(reason, 'Failed: Importing a content pack (%d).' % ids.S_STORAGE)
        self.assertFalse(self.live.exists() or self.retained.exists() or self.records.exists())
        blobs = list((self.root / 'xy-forever/blobs').iterdir())
        self.assertGreater(len(blobs), BLOB_RENAMES // 2)
        for blob in blobs:
            self.assertEqual(hashlib.sha256(blob.read_bytes()).hexdigest(), blob.name)
        self.converge()
        self.until(lambda: set(map(self.sim.status().get, 'ab')) == {'os'}, 'the OS')
        self.imported()

    def test_a_cut_between_the_records_and_the_pack_goes_on(self):
        """Publishing: the records' rename, then the pack's; a cut after the first redoes the records alone. Then the
        pack deleted, cut between the same two."""
        self.small()
        _, records, retained, _ = self.cut(
            lambda: (self.sim.set('rename_fault_kind', 2), self.sim.set('rename_fault', BLOB_RENAMES + 1))
        )
        self.assertTrue(records)
        self.assertFalse(retained)
        self.assertEqual(self.goes_on(), 0)
        self.cut_delete()

    @pytest.mark.gate  # two restarts
    def test_a_cut_after_the_import_goes_on_with_the_next_step(self):
        """Between steps: the pack published, its link and the .tfw's delete not done yet."""
        self.small()
        _, _, retained, live = self.cut(
            lambda: (self.sim.set('rename_fault_kind', 2), self.sim.set('rename_fault', BLOB_RENAMES + 2))
        )
        self.assertTrue(retained)
        self.assertFalse(live)
        self.goes_on(tfw_left=True)
        self.sim.control('power play')  # the next start's sweep: nothing left
        self.sim.wait_listening(30.0)
        self.dev = self.connect(startup_ready=True)
        self.until(lambda: not any((self.root / TMP).iterdir()), 'the sweep')
        self.cut_replacement(blobs=True)
        self.failed_delete()


if __name__ == '__main__':
    unittest.main()
