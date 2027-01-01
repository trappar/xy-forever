"""A .tfw pack's import, the user's way: the .tfw in the inbox, turned on (config.set, as the Sound packs page and
the web app save it), imported by the next boot's plan. Needs clang++ and the private stock 1.2.1 images (skipped
without them). No device access."""

import contextlib
import hashlib
import io
import itertools
import json
import random
import tempfile
import time
import unittest
import zipfile
from pathlib import Path

import pytest
import test_simulator as S
from sim_base import OTP, UNAVAILABLE, Driver
from test_sound_pack_archive import package
from test_tfw import container
from test_tfw_os import signed

from xy_forever import bounds, device_jobs, menu_log, native_json
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host.xyf_host import KEYS

PREFIX = 'firmware/blackfin/content/'
SAMPLE = b'RIFF' + bytes(range(128))
CONFIG = 'xy-forever/config.json'
KNOB1 = 10  # its push (menu key_knob1)
KNOB1_BACK, KNOB1_ON = KEYS['knob1-'], KEYS['knob1+']  # knob 1 one row (injected only)
BOOT_REQUESTS = 2000  # A's requests of a boot's plan and start besides the import's


ROWS = [
    (PREFIX + 'partial_upgrade', b''),
    (PREFIX + 'dlc/fixture/manifest.json', b'{"folder":"fixture"}'),
    (PREFIX + 'dlc/fixture/samples/hand.wav', SAMPLE),
]


def row(n):
    """home's row n from the top, knob 1's push (the rows: home_row)."""
    return [KNOB1_BACK] * 5 + [KNOB1_ON] * n + [KNOB1]


def fixture():
    return signed(container(package(ROWS)))


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PackSetup(Driver, unittest.TestCase):
    """A simulator with test.tfw in the inbox and the helpers to turn packs on and boot (no tests of its own)."""

    content_listed = True  # sim.seed's listed; False: the menu's start makes the list, from the test's own files

    connect = S.SimulatorTest.connect
    wait = S.SimulatorTest.wait

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xyf-pack-import-')
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name)
        self.root = sim.seed(path / 'yaffs2', listed=self.content_listed)
        self.inbox = self.root / 'xy-forever/inbox'
        self.inbox.mkdir(exist_ok=True)
        self.data = fixture()
        (self.inbox / 'test.tfw').write_bytes(self.data)
        getattr(self, 'seeded', lambda: None)()  # a subclass's test adds to the seed
        self.log_path = path / 'log.txt'
        self.sim = machine = sim.Simulator(self.root, path / 'bootpart.bin', otp=OTP, log=self.log_path).start()
        self.addCleanup(machine.stop)
        self.links = []
        self.addCleanup(lambda: [link.t.close() for link in self.links])
        self.dev = self.connect()
        for folder, name in (('/yaffs2', b'xy-forever'), ('/yaffs2/xy-forever', b'inbox'), (packs.INBOX, b'test.tfw')):
            code, entries = self.dev.list_dir(folder)
            self.assertEqual(code, 0, folder)
            self.assertIn(
                (0 if name.endswith(b'.tfw') else 1, name), [(kind, raw) for kind, _, raw in entries], (folder, entries)
            )
        self.retained = self.root / 'xy-forever/packs/fixture'
        self.live = self.root / 'content/dlc/fixture'
        self.records = self.root / 'xy-forever/pack-records/fixture'

    def change(self, action, name):
        """A pack change saved (packs.edit: config.set version 2), sent again while the device answers busy; its
        status."""
        return self.taken(lambda: packs.edit(self.dev, action, name, timeout=0)[0])

    def saved(self):
        """The saved pack inputs: (packs on, delete marks), from config.json's text view."""
        path = self.root / CONFIG
        if not path.exists():
            return None, None
        desired = native_json.config_read(path.read_bytes())['desired']
        on = ','.join(desired['packs']) if 'packs' in desired else None
        return on, ','.join(desired.get('deleted', ())) or None

    def save(self, action, name, want):
        """A pack change saved, then config.json once written (its quiet moment)."""
        self.assertEqual(self.change(action, name), ids.S_OK)
        self.sim.until(lambda: self.saved() == want, '%s, %s' % want, most=100)

    def listed(self, pack_id):
        """packs list's rows for pack_id."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):  # right after a toggle: its window close is still out (busy)
            self.assertEqual(packs.list_packs(self.dev), 0, out.getvalue())
        return [row for row in json.loads(out.getvalue()) if row['id'] == pack_id]

    def plan_lines(self):
        stored = (self.root / 'xy-forever/log/menu.txt').read_text()
        return [line.split(' ', 2)[2] for line in stored.splitlines() if ' plan: ' in line]

    def dots(self, logged):
        """The progress screen's dots (of 400) at each redraw the simulator logged after line `logged`: lit
        whole by the time the plan boots, never fewer than before."""
        lines = self.sim.log.read_text(errors='replace').splitlines()[logged:]
        dots = [int(x.split(' dots=', 1)[1].split()[0]) for x in lines if ' dots=' in x]
        if not dots or dots[-1] != 400:
            return 'not all lit at the end: %s' % dots[-12:]
        back = [(a, b) for a, b in itertools.pairwise(dots) if b < a]
        return 'back: %s in %s' % (back, dots) if back else 'the plan done, its dots never back'

    def home_row(self, name):
        """Home's row name as row's keys, from the rows the menu shows now (firmware, sound packs, mods for
        an Open-XY, settings)."""
        names = lambda: (self.lines('] menu: rows ') or [''])[-1].split(' | ', 1)[0].split(', ')
        self.until(lambda: name in names(), 'the row ' + name, 100)
        return row(names().index(name))

    def pick_on_home(self, base, turn):
        """Home's firmware row: knob 2 (turn) picks a base, saved once config.get says so."""
        self.press(*[KNOB1_BACK] * 5, KEYS[turn])
        self.until(lambda: (f := packs.saved(self.dev))[0] == 0 and f[1]['base'] == base, base + ' picked', 100)

    def plan_ended(self):
        """menu.converge's report once no plan runs."""

        def ended():
            code, f = self.held(lambda: device_jobs.converge(self.dev, device_jobs.REPORT))
            return code == ids.S_OK and f['state'] != 1 and f

        return self.until(ended, 'the end of the plan', 50)

    def boot(self, filed=None, shown=True, during=None):
        """menu.converge mode 1, as PLAY on the menu's first row, until the OS runs; then back to the menu (a power-on
        holding PLAY). The plan's steps as the menu log has them, (step, steps, label); job.status showed some of them
        while they ran (a short step may run between two polls). filed: a set, of the steps job.status showed running
        while the menu log's file already had their line. during: called once the plan started (the clock
        held), with the plan running."""
        hang_deadline = time.monotonic() + bounds.WAIT_S
        self.counts = []  # job.status while it ran: (step, done, total, steps)
        logged = len(self.sim.log.read_text(errors='replace').splitlines())
        # The plan runs on by itself: held, the clock moves only by the test's advances, so every poll sees the plan
        # the same way however slowly the host comes back.
        self.sim.set('hold_clock', 1)
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.held(self.converge)
        if during:
            during()
        if shown:  # a short plan is over in less than two polls: the first comes as its first step starts
            began = lambda: any(' plan_now=1 ' in x for x in self.log()[logged:])
            self.until(lambda: began() or self.sim.status()['a'] == 'os', 'the first step', 5)
        steps = []
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            if time.monotonic() > hang_deadline:
                self.sim.set('hold_clock', 0)  # the menu log's read needs the clock
                tail = open(self.sim.log, errors='replace').read().splitlines()[-120:]
                self.fail('%s\n%s\n%s' % (steps, menu_log.live(self.dev)[3][-30:], '\n'.join(tail)))
            try:
                code, f = self.held(lambda: device_jobs.job_status(self.dev))
            except TimeoutError, OSError, ConnectionError:
                code, f = None, None
            if code == ids.S_OK and f['plan_steps']:
                step = (f['plan_step'], f['plan_steps'], f['plan_label'])
                self.counts.append((step, f['done'], f['total'], f['steps']))
                if not steps or steps[-1] != step:
                    steps.append(step)
                try:
                    if filed is not None and 'plan: step | %d/%d | %s' % step in self.plan_lines():
                        filed.add(step)
                except FileNotFoundError:  # between its unlink and the .part's rename
                    pass
            self.sim.advance(20)
        self.sim.set('hold_clock', 0)
        self.assertEqual(self.dots(logged), 'the plan done, its dots never back')
        self.menu_again()  # the menu writes its log at its start (the old file removed, then the .part renamed)
        plan, lines = [], self.plan_lines()
        starts = [i for i, line in enumerate(lines) if line.startswith('plan: steps | ')]  # this plan's from its first
        for line in lines[starts[-1] if starts else 0 :]:
            if line.startswith('plan: step | '):
                at, label = line[len('plan: step | ') :].split(' | ', 1)
                plan.append(tuple(int(n) for n in at.split('/')) + (label,))
        self.assertTrue(steps or not shown)  # shown: job.status showed a step (a short plan may end between polls)
        self.assertEqual([step for step in plan if step in steps], steps)
        return plan

    def stopped(self, importing=None):
        """menu.converge mode 1, until the plan ends without booting: its reason (the menu stays). importing: called
        once the import step starts (a fault armed for the import, not the plan's saves before it). Seen in the
        simulator's log with the clock held: a USB request moves it, on a slow host past the step."""
        if importing:
            self.sim.set('hold_clock', 1)
            self.addCleanup(self.sim.set, 'hold_clock', 0)
            shown = lambda: len(self.lines(' title=Importing '))
            before = shown()
            self.held(self.converge)
            self.until(lambda: shown() > before, 'the import step', 1)
            importing()
            self.sim.set('hold_clock', 0)
        else:
            self.converge()

        f = self.plan_ended()
        self.assertEqual(f['state'], 2, f)
        return f['reason']

    def stopped_at(self):
        """The menu log's last import failure: (site, detail) as numbers (the step << 8 | the call, flags; the
        member << 16 | A's errno or outcome)."""
        lines = [x for x in menu_log.live(self.dev)[3] if ' pack: stopped at | ' in x]
        self.assertTrue(lines)
        site, detail = lines[-1].split(' pack: stopped at | ', 1)[1].split(' | ')
        return int(site), int(detail)


@pytest.mark.sim
@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class PackImport(PackSetup):
    def test_a_refused_archive_publishes_nothing(self):
        """Kept: an archive or member the import refuses publishes nothing and stops the plan with its status (the .tfw
        cut short: image; a member damaged: its CRC-32 or its deflate stream)."""
        (self.inbox / 'test.tfw').write_bytes(self.data[:-32] + bytes(32))  # its padding
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        self.assertEqual(self.stopped(), "Importing a sound pack failed: the .tfw can't be used.")
        sample = zipfile.ZipFile(io.BytesIO(package(ROWS))).getinfo(ROWS[2][0])
        at = 0x380 + 256 + sample.header_offset + 30 + len(ROWS[2][0]) + 16  # in the sample's data, past its header
        damaged = bytearray(self.data)
        damaged[at] ^= 1
        (self.inbox / 'test.tfw').write_bytes(bytes(damaged))
        self.assertIn(self.stopped(), ["Importing a sound pack failed: the .tfw can't be used."])
        self.assertFalse(self.retained.exists())
        self.assertFalse(self.live.exists())

    def test_failed_member_open_names_its_site_and_removes_scratch(self):
        """Kept: a member A fails to create names its step and member (the device's storage error 7) in the menu log
        (the failure's site, without the serial import's trace); nothing is left in tmp/."""
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        self.assertEqual(
            self.stopped(lambda: self.sim.set('fail_write_open', 2)),  # a member's sealed file: A's create fails, and
            'Importing a sound pack failed: storage error.',  # again after mkdir -p
        )
        site, detail = self.stopped_at()
        self.assertEqual(site & 0xFFFF, 2 << 8 | 1)  # extract step, the member's open
        self.assertEqual(site & 0x30000, 0)  # the source closed, the link held
        self.assertEqual(detail, 1 << 16 | 0x4000 | ids.S_STORAGE)  # member 1 (manifest.json), A's status
        self.assertFalse(self.retained.exists())
        self.assertEqual(list((self.root / 'xy-forever/tmp').glob('pkg-v1-*')), [])

    def test_a_failed_piece_stops_the_import(self):
        """Kept: A's answer to a member's piece comes after B went on. A piece that A can't write stops the import with
        storage, whether another piece follows (its answer: before the next one is sent) or it is the last one (its
        answer: at the close). Nothing is published, nothing left in tmp/, and the next import goes through."""
        rows = ROWS[:2] + [(PREFIX + 'dlc/fixture/samples/hand.wav', random.Random(1).randbytes(10000))]  # 3 pieces
        (self.inbox / 'test.tfw').write_bytes(container(package(rows)))
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        for piece in (1, 2, 4):  # the manifest's only one, the sample's first and last
            with self.subTest(piece=piece):
                reason = self.stopped(lambda piece=piece: self.sim.set('fail_write', piece))
                self.assertEqual(self.sim.status()['fail_write'], 0)
                self.assertEqual(reason, 'Importing a sound pack failed: storage error.')
                member = 1 if piece == 1 else 2  # the write's step and its answer, not the close that fails after it
                self.assertEqual(self.stopped_at(), (2 << 8 | 3, member << 16 | 0x4000 | ids.S_STORAGE))
                self.assertFalse(self.retained.exists())
                self.assertFalse(self.live.exists())
                self.assertEqual(list((self.root / 'xy-forever/tmp').glob('pkg-v1-*')), [])
        self.assertEqual(self.boot()[0], (1, 2, 'Importing a sound pack'))
        self.assertEqual((self.live / 'samples/hand.wav').read_bytes(), rows[2][1])

    def test_a_member_costs_one_search_of_the_stored_files(self):
        """Kept: the import's speed with many files. yaffs looks a name up by walking its folder; blobs/ holds every
        stored file, so a member may cost one walk of it (the look for its name before it is linked) and no more."""
        count = 60
        samples = [(PREFIX + 'dlc/fixture/samples/%03d.wav' % i, b'%d' % i) for i in range(count)]
        (self.inbox / 'test.tfw').write_bytes(container(package(ROWS[:2] + samples)))
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        before = self.sim.status()['blob_steps']
        self.assertEqual(self.boot()[0], (1, 2, 'Importing a sound pack'))
        self.assertEqual((self.live / 'samples/059.wav').read_bytes(), b'59')
        steps = self.sim.status()['blob_steps'] - before
        walks = count * (count + 1) // 2  # one a member, along those before it
        self.assertGreaterEqual(steps, walks)
        self.assertLess(steps, walks * 3 // 2, steps)

    def test_blob_already_there_and_a_stale_link_name(self):
        """Kept: the shorter blob step falls back where it must: a member whose blob is there (the same bytes twice
        in one pack) is read back and linked; a link's scratch name left by a cut import is removed, then linked.
        The .tfw signature is not checked, so an unsigned pack imports."""
        rows = ROWS + [(PREFIX + 'dlc/fixture/samples/copy.wav', SAMPLE)]
        (self.inbox / 'test.tfw').write_bytes(container(package(rows)))  # unsigned
        tmp = self.root / 'xy-forever/tmp'
        tmp.mkdir(exist_ok=True)
        (tmp / ('put-%08x-b10b1a5e' % len(SAMPLE))).write_bytes(b'left by a cut import')
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])
        blob = self.root / 'xy-forever/blobs' / hashlib.sha256(SAMPLE).hexdigest()
        for name in ('hand.wav', 'copy.wav'):
            sample = self.live / 'samples' / name
            self.assertEqual((sample.read_bytes(), sample.stat().st_ino), (SAMPLE, blob.stat().st_ino))
            self.assertEqual(sample.stat().st_mode & 0o777, 0o444)
        self.assertEqual(list(tmp.glob('put-*')), [])

    def test_deleting_a_pack_leaves_the_file_another_pack_shares(self):
        """The stored name of a file two packs share links to the first one's: that pack deleted and its space freed,
        the second's file and the stored name stay, whole."""
        own = SAMPLE + b'the first one only'
        files = {'manifest.json': b'{"folder":"second"}', 'samples/hand.wav': SAMPLE, 'samples/own.wav': SAMPLE * 2}
        pack = ROWS[:1] + [(PREFIX + 'dlc/second/' + name, data) for name, data in files.items()]
        (self.inbox / 'second.tfw').write_bytes(signed(container(package(pack))))
        (self.inbox / 'test.tfw').write_bytes(
            signed(container(package([*ROWS, (PREFIX + 'dlc/fixture/samples/own.wav', own)])))
        )
        for name in 'test.tfw', 'second.tfw':  # one after the other: the stored name is the first one's
            self.assertEqual(self.change('enable', name), ids.S_OK)
            self.boot(shown=False)
        blobs = self.root / 'xy-forever/blobs'
        stored = lambda data: blobs / hashlib.sha256(data).hexdigest()
        self.assertEqual(stored(SAMPLE).stat().st_ino, (self.live / 'samples/hand.wav').stat().st_ino)
        self.assertEqual(stored(own).read_bytes(), own)

        self.assertEqual(self.change('delete', 'fixture'), ids.S_OK)
        self.boot(shown=False)
        self.sim.until(lambda: not stored(own).exists(), 'the cleanup')
        self.menu_again()
        self.assertFalse(self.live.exists())
        for name, data in files.items():
            self.assertEqual((self.root / 'content/dlc/second' / name).read_bytes(), data, name)
            self.assertEqual(stored(data).read_bytes(), data, name)

    def test_an_unreadable_pack_folder_is_never_installed(self):
        """A listing that fails while the import checks whether the pack is installed already stops the plan with
        storage and keeps the .tfw. (Before, the failure read as installed, and the plan deleted the .tfw as used up.)"""
        (self.root / 'content/dlc/other').mkdir(parents=True)  # content/dlc there: its listing is read
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        reason = self.stopped(lambda: self.sim.set('fail_dlc_list', 1))  # A's opendir answers EMFILE
        self.sim.set('fail_dlc_list', 0)
        self.assertEqual(reason, 'Importing a sound pack failed: storage error.')
        self.assertTrue((self.inbox / 'test.tfw').exists())
        self.assertFalse(self.live.exists())

    def test_too_little_space_writes_nothing(self):
        """Kept: an import that cannot fit is refused before any write."""
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        self.sim.set('statfs_block_bytes', 4096)
        self.sim.set('statfs_free_blocks', 1)
        self.sim.set('statfs_override', 1)
        self.assertTrue(self.stopped())
        self.assertFalse(self.retained.parent.exists())
        self.assertFalse(self.live.exists())
        self.assertFalse((self.root / 'xy-forever/blobs').exists())

    def test_requests_per_mib_of_members_stay_bounded(self):
        """Kept: the import's speed. Each 4 KiB of member data costs one write to A and half a source read (8 KiB
        each), and nothing else: each member goes straight into its sealed blob file (no copy on A, no read-back). The
        old seal path took about 1,150 requests per MiB, 4 KiB reads about 580; this bound fails both."""
        mib = 1  # the counts below are per 4 and 8 KiB: one MiB shows them as well as four
        noise = random.Random(5).randbytes(mib << 19)  # random bytes: stored as they are, so reads match writes
        data = signed(
            container(
                package(
                    [
                        (PREFIX + 'partial_upgrade', b''),
                        (PREFIX + 'dlc/fixture/manifest.json', b'{"folder":"fixture"}'),
                        (PREFIX + 'dlc/fixture/samples/a.wav', noise),
                        (PREFIX + 'dlc/fixture/samples/b.wav', noise[::-1]),
                    ]
                )
            )
        )
        (self.inbox / 'test.tfw').write_bytes(data)
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        before = self.sim.status()['to_a']
        self.assertEqual(self.boot(), [(1, 2, 'Importing a sound pack'), (2, 2, 'Saving settings')])
        requests = self.sim.status()['to_a'] - before
        # 256 writes and 128 source reads per MiB (8 KiB each, read ahead), plus the fixed steps and the plan's
        # own (its record, the boot); 4 KiB reads add 128 a MiB, a read-back 256, the seal path's copy more
        self.assertLessEqual(requests, 384 * mib + BOOT_REQUESTS, requests)
        self.assertEqual((self.live / 'samples/b.wav').read_bytes(), noise[::-1])
        self.assertIn('plan: done | Importing a sound pack | 3', self.plan_lines())  # the members it extracted
        # The import's count is its files from the first member on (seven eighths each when extracted, whole when
        # linked): it rises while they are extracted (it read 0 until linking began) and never goes back
        counts = [
            (d, t, n) for step, d, t, n in self.counts if step[2] == 'Importing a sound pack' and t
        ]  # (its end: 0)
        self.assertTrue(any(0 < done < 3 for done, _, _ in counts), counts)
        self.assertTrue(all(done >= (steps - 1) * 7 // 8 and total == 3 for done, total, steps in counts), counts)
        self.assertEqual([done for done, _, _ in counts], sorted(done for done, _, _ in counts))
