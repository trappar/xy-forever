"""In the simulator: the first start after Track 5 wrote XY Forever onto a stock OP-XY, as the first start's
setup (onboarding). The library has no official firmware, so the menu opens, PLAY held or not, and the setup runs
there with USB up, each step in job.status (step i of 6, its label) and the menu log: its record
(xy-forever/onboarding.json) says it is running; the stock updater's own os.ldr (/yaffs2/upgrade/firmware/blackfin/bin/
os.ldr) is hashed (the exact stock 1.2.1 image, else it writes nothing), copied into tmp/, read back, given manifest.json
and files.sha256 (as `uv run xyf-host library-add` and a package publish), renamed in as library entry opxy-121 and made
the default; its content set (content.sha256, firmware.version) is written from the live official content; the content
packs are read; the base is saved in the record with the fingerprint. It ends with the record "done", asking nothing
(power-on stays PLAY held for the menu: no settings.json written), and the menu stays. An OP-XY updated from an earlier XY Forever starts
as it did. A power cut mid-setup resumes at the next start. A missing or wrong file refuses with a plain reason. Needs
clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import os
import shutil
import struct
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

import pytest
from sim_base import CATALOG, UNAVAILABLE, Driver, mark_text

from xy_forever import bounds, menu_log, native_json
from xy_forever import device_jobs as MS
from xy_forever import usb_proto as P
from xyf_dev import sim
from xyf_dev.host import xyf_host as host

ENV = 'XYF_SIM_OFFICIAL_CONTENT'


def official_env(files, catalog=CATALOG, lists='engine_types=1,fx_types=1,seq_types=1'):
    """XYF_SIM_OFFICIAL_CONTENT for the official content files ({path: bytes}, dlc/ aside) with catalog: the list's
    and the catalog's SHA-256, its lists' official counts, each path's hash (target/content/official_content.hpp)."""
    listed = ''.join('%s  %s\n' % (hashlib.sha256(files[p]).hexdigest(), p) for p in sorted(files)).encode()
    hashes = sorted(hashlib.sha256(p.encode()).hexdigest()[:8] for p in files)
    digests = hashlib.sha256(listed).hexdigest(), hashlib.sha256(catalog).hexdigest()
    return '%s %s %s %s' % (*digests, lists, ' '.join(hashes))


ENTRY = 'xy-forever/firmware/opxy-121'
STATE_FILE = '/yaffs2/xy-forever/state-a.json'
SETUP_RUNNING = native_json.record(native_json.ONBOARDING_SCHEMA, {'state': 'running'})
SETUP_DONE = native_json.record(native_json.ONBOARDING_SCHEMA, {'state': 'done'})
SETUP = 'xy-forever/onboarding.json'  # the setup's record (target/boot/converge.hpp setup_path)
M1, M4, STOP, PLAY = (host.KEYS[k] for k in ('m1', 'm4', 'stop', 'play'))
KNOB1_FORWARD = 57  # diag.key: knob 1 turned forward (56 + 2 (n - 1) + 1)
STEPS = [  # the menu log's lines (the parts joined with " | ")
    'setup: step | 1/6 | Checking the OS',
    'setup: step | 2/6 | Adding firmware to the library',
    'setup: step | 3/6 | Reading content',
    'setup: step | 4/6 | Saving stock recovery files',
    'setup: step | 5/6 | Reading sound packs',
    'setup: step | 6/6 | Saving settings',
]
OFFICIAL = {  # the simulator's official content (XYF_SIM_OFFICIAL_CONTENT: test_sim_content_set)
    'op1_factory.json': CATALOG,
    'display/synth.svg': b'<svg id="synth"/>',
    'presets/synth/init.json': b'{"synth": 1}',
    'samples/kick/one.wav': bytes(range(200)),
}
KEPT = {'user/mine.json': b'{"mine": 1}', 'dlc/pack/sound.wav': b'pack'}  # the owner's, a sound pack
EMPTY = 'projects/empty'  # a folder that was empty: never removed


# The status line of a stock recovery copy an error ended: the first time, the second.
UNSAVED = ['Recovery files not saved: the next start tries again.', 'Recovery files not saved: storage error.']


def seeder(extras, catalog=CATALOG):
    def seed(root):
        for path, data in {**OFFICIAL, **KEPT, **extras, 'op1_factory.json': catalog}.items():
            (root / 'content' / path).parent.mkdir(parents=True, exist_ok=True)
            (root / 'content' / path).write_bytes(data)
        (root / 'content' / EMPTY).mkdir(parents=True, exist_ok=True)

    return seed


def official_list(files=OFFICIAL):
    """content.sha256 of the official files (dlc/ and user/ aside), as the device writes it."""
    return ''.join('%s  %s\n' % (hashlib.sha256(files[p]).hexdigest(), p) for p in sorted(files)).encode()


def expected_entry(image):
    info = native_json.package_document(
        {
            'type': 'firmware',
            'name': 'OP-XY',
            'version': '1.2.1',
            'kind': 'official',
            'bytes': str(len(image)),
            'crc32': '%08x' % (zlib.crc32(image) & 0xFFFFFFFF),
            'sha256': hashlib.sha256(image).hexdigest(),
        }
    )
    files = (
        '%s  manifest.json\n%s  os.ldr\n' % (hashlib.sha256(info).hexdigest(), hashlib.sha256(image).hexdigest())
    ).encode()
    return {'os.ldr': image, 'manifest.json': info, 'files.sha256': files}


class AdoptBase(Driver, unittest.TestCase):
    """A fresh simulator per test (a stock OP-XY just after Track 5) and the checks on it; no tests of its own."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-adopt-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.image = sim.STOCK_OS.read_bytes()
        cls.binary = sim.build()
        cls.runs = 0

    def setUp(self):
        type(self).runs += 1
        self.dir = self.work / ('run-%d' % self.runs)
        self.root = self.dir / 'yaffs2'
        self.dev = self.sim = None

    def tearDown(self):
        if self.dev:
            self.dev.t.close()
        if self.sim:
            self.sim.stop()
        shutil.rmtree(self.dir, ignore_errors=True)

    # -- helpers ---------------------------------------------------------------------------------
    def start(self, stock='stock', play=True, slow_ms=0, seed=None, faults=None, ask=False, otp=None):
        """slow_ms: A slowed from the first step on (the start's own job left to run while the test watches). seed:
        called with the fresh root before the start (more content). faults: more armed before the power-on. ask: the Ask before USB control
        question as on the device (as settings.json says; none: off)."""
        sim.seed_fresh(self.root, stock, self.image)
        if seed:
            seed(self.root)
        self.power_on(otp, play, faults={**({'a_slow_ms': slow_ms} if slow_ms else {}), **(faults or {})}, ask=ask)

    def power_on(self, otp, play=True, faults=None, ask=False):
        """A simulator on self.root as it is, connected when PLAY is held (faults with a_slow_ms: not settled)."""
        self.sim = sim.Simulator(
            self.root,
            self.dir / 'bootpart.bin',
            binary=self.binary,
            otp=otp,
            play=play,
            log=self.dir / 'log.txt',
            faults=faults,
            ask=ask,
        ).start(settle=not (faults or {}).get('a_slow_ms'))
        if play:
            self.connect()

    def connect(self, held=False):
        """held: with the clock held (hold_clock)."""
        if self.dev:
            self.dev.t.close()
        self.sim.wait_listening(bounds.WAIT_S)
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual((self.held(self.dev.hello) if held else self.dev.hello())[0], 0)
        return self.dev

    wait = Driver.until

    def bar_frames(self):
        """The progress screen's frames, as they changed: (step, dots lit, done, total, title)."""
        for line in self.lines('bar shown: '):
            head, _, title = line.partition(' title=')
            yield (*(int(f.partition('=')[2]) for f in head.split(' ')), title)

    def in_os(self):
        return set(map(self.sim.status().get, 'ab')) == {'os'}

    def entry(self):
        folder = self.root / ENTRY
        return {p.name: p.read_bytes() for p in folder.iterdir()} if folder.is_dir() else {}

    def snapshot(self):
        return {
            p.relative_to(self.root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in self.root.rglob('*')
            if p.is_file() and not p.relative_to(self.root).as_posix().startswith('xy-forever/log')
        }

    def default(self):
        code, data = self.dev.read_file(STATE_FILE)
        self.assertEqual(code, 0)
        return native_json.parse_state_slot(data)['default']

    def settled(self):
        """The default once no job runs and storage answers (None before)."""
        code, f = self.job()
        if code == 0 and f['phase'] < 8:
            return None
        code, data = self.dev.read_file(STATE_FILE)
        return native_json.parse_state_slot(data)['default'] if code == 0 else None

    def adopted(self, content=None):
        """The entry, byte-exact, nothing else; content: its content.sha256 (with firmware.version), or none."""
        expected = expected_entry(self.image)
        if content is not None:
            expected.update({'content.sha256': content, 'firmware.version': b'1.2.1+0\n'})
        self.assertEqual(self.entry(), expected)
        tmp = self.root / 'xy-forever/tmp'
        self.assertEqual(sorted(p.name for p in tmp.iterdir()) if tmp.exists() else [], [])  # no leftovers
        self.assertEqual((self.root / sim.STOCK_UPGRADE).read_bytes(), self.image)  # the source stays
        self.assertEqual(self.sim.status()['rw_open'], 0)

    def quiet(self, still=1.5):
        """Storage at rest: A's write window closed and no mutating storage operation for `still` seconds (the
        converge sequence after an adoption writes its fingerprint; a cut fingerprint is not written again), in
        device time."""
        ops = None
        for _ in range(int(120 / still)):
            s = self.sim.status()
            if s['rw_open'] == 0 and s['storage_ops'] == ops:
                return
            ops = s['storage_ops'] if s['rw_open'] == 0 else None
            self.sim.advance(int(still * 1000))
        self.fail('storage never came to rest')

    def job(self):
        code, f = MS.job_status(self.dev, 0)
        return (code, f)

    def plan(self):
        code, f = self.job()
        self.assertEqual(code, 0)
        return f['plan_step'], f['plan_steps'], f['plan_label']

    def menu_log(self):
        """This boot's menu log, its lines without their boot and time."""
        return [line.split(' ', 2)[2] for line in menu_log.live(self.dev)[3] if line.count(' ') > 1]

    def setup_record(self):
        path = self.root / SETUP
        return path.read_bytes() if path.exists() else None

    def shown(self):
        """The screens drawn, in order."""
        return [line.split(' at ')[0] for line in self.lines('frame: ') if ' at ' in line]

    def real_key(self, key):
        """The key pressed on the OP-XY: a host's (KEY) would greet the menu first."""
        for pressed in (1, 0):
            self.sim.control('realkey %d %d' % (key, pressed))
        self.sim.settle()

    def skip_tutorial(self):
        """The tutorial, offered once a first setup ended: STOP."""
        self.wait(lambda: self.shown()[-1:] == ['tutorial'], 'the tutorial offered')
        self.real_key(STOP)
        self.assertEqual(self.shown()[-1], 'menu')
        self.sim.advance(500)  # home read: a press that boots counts (key_ui_keys.ipp home_gate)

    def finished(self, seen=0, settings=None):
        """The setup ended (after seen ends), asking nothing: its record "done", no plan in job.status, and no
        settings.json written (power-on: PLAY held for the menu), or the one there before (settings) as it was."""
        self.wait(lambda: len(self.lines('setup: ended')) > seen, 'the setup ended')
        self.connect()
        # The rename publishes the record before setup_finish observes job completion
        # and logs it. Require all three observations within the same deadline.
        self.wait(
            lambda: (
                self.setup_record() == SETUP_DONE and self.plan() == (0, 0, '') and 'setup: done' in self.menu_log()
            ),
            'the setup done and logged',
        )
        path = self.root / 'xy-forever/settings.json'
        self.assertEqual(path.read_bytes() if path.exists() else None, settings)
        self.skip_tutorial()

    def refused(self, stock, error, line):
        self.start(stock, play=False)
        self.wait(lambda: self.lines('menu: save failed: '), 'the refusal')
        self.assertEqual(self.lines('menu: save failed: '), [line])
        self.connect()  # the menu stays, with USB
        code, f = self.job()
        self.assertEqual(
            (code, MS.PHASES[f['phase']], f['error'], f['detail']), (0, 'failed', error, 'adopt opxy-121'), f
        )
        self.assertFalse((self.root / 'xy-forever/firmware').exists())
        self.assertFalse((self.root / 'xy-forever/tmp').exists())  # nothing written before the hash matched
        self.assertFalse((self.root / 'xy-forever/state-a.json').exists())
        self.assertFalse(self.in_os())


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Onboarding(AdoptBase):
    def setUp(self):
        super().setUp()
        before = os.environ.get(ENV)
        os.environ[ENV] = official_env(OFFICIAL)  # the seeded content (seeder) is the official set
        self.addCleanup(lambda: os.environ.pop(ENV) if before is None else os.environ.update({ENV: before}))

    def set_up(self, settings=None):
        """The whole setup ran (its steps in order, once each) and ended with no question; the menu stays."""
        self.finished(settings=settings)
        self.assertEqual([line for line in self.menu_log() if 'setup: step' in line], STEPS)
        self.adopted(official_list())
        config = native_json.config_read((self.root / 'xy-forever/config.json').read_bytes())
        self.assertEqual(config['desired']['base'], 'opxy-121')  # the base, an input of the plan
        slot = native_json.parse_state_slot((self.root / 'xy-forever/state-a.json').read_bytes())
        self.assertEqual(slot['default'], 'opxy-121')
        mark = native_json.parse((self.root / 'xy-forever/converged.json').read_bytes(), native_json.CONVERGED_SCHEMA)
        self.assertEqual(mark['default'], 'opxy-121')
        self.assertFalse(self.in_os())
        self.assertEqual(self.lines('menu: save failed: '), [])

    def bar_moves_on(self, total):
        """The dots never went back, and the stock recovery copy (step 4) lit its part of them by its bytes done."""
        frames = [f for f in self.bar_frames() if f[0]]
        dots = [f[1] for f in frames]
        self.assertEqual(dots, sorted(dots))
        saving = [f for f in frames if f[0] == 4]
        self.assertEqual({f[4] for f in saving}, {'Saving stock recovery files'})
        start = saving[0][1]
        self.assertLess(start, 95)  # its own part, from its start
        self.assertGreater(next(f[1] for f in frames if f[0] == 5), 390)  # and most of the bar
        counted = {(done, lit) for _, lit, done, size, _ in saving if size == total}
        self.assertGreater(len(counted), 3)
        for done, lit in counted:
            self.assertAlmostEqual(lit, start + 400 * 77_200 / 90_200 * done / total, delta=2)

    @pytest.mark.gate  # setup now runs a second, full stock verification job
    def test_a_fresh_first_start_runs_the_setup_in_the_menu_and_trusts_its_computer(self):
        """Kept: every fresh install starts this way, PLAY held or not. With Ask before USB control on (a settings.json
        that says so), the computer connected at the first start finishes it without "Let this computer control your OP-XY?"; once its cable is out,
        the next connection is asked as before. The screen's bar never goes back, and the stock recovery copy moves it
        by its bytes, within its own step."""
        large = {'samples/%d.wav' % i: bytes([i]) * 0x80000 for i in range(4)}
        size = sum(map(len, {**OFFICIAL, **large}.values()))
        self.enterContext(patch.dict(OFFICIAL, large))
        self.enterContext(patch.dict(os.environ, {ENV: official_env(OFFICIAL), 'XYF_SIM_OFFICIAL_BYTES': str(size)}))
        asking = sim.settings_text(confirm=True)

        def seed(root):
            seeder({})(root)
            (root / 'xy-forever').mkdir(exist_ok=True)
            (root / 'xy-forever/settings.json').write_bytes(asking)

        self.start(play=False, slow_ms=2, seed=seed, ask=True)
        self.connect()  # the installing computer, there from the start
        self.sim.set('a_slow_ms', 0)
        self.set_up(asking)  # job.status and the reads answered at once
        # The menu log, the setup's record, the OS, A's own for the default; then all the rest in one, up to "done".
        self.assertEqual((self.sim.status()['rw_mounts'], self.sim.status()['rw_open']), (5, 0))
        self.bar_moves_on(len(self.image) + size)
        self.assertIn("boot: the menu: the first start's setup is due", self.menu_log())
        self.assertEqual(self.lines('trust: asks'), [])
        self.assertEqual(self.lines('trust: the first start: allowed'), [''])
        self.assertTrue(self.sim.control('unplug').get('ok'))
        self.connect()
        code, _ = self.dev.once(P.ids.JOB_STATUS, struct.pack('<I', 0))
        self.assertEqual((code, self.lines('trust: asks')), (P.ids.S_WAITING, ['']))

    def copying(self):
        """A first start until A has made the recovery copy of a file read in three parts and B's request for the first
        part is on its way to A; whether it still writes that copy. Only the test moves the clock up to there
        (hold_clock), so which request comes next never depends on how fast the test looks."""
        long = bytes(range(256)) * 320
        self.enterContext(patch.dict(OFFICIAL, {'samples/long.wav': long}))
        self.enterContext(patch.dict(os.environ, {ENV: official_env(OFFICIAL)}))
        self.start(play=False, slow_ms=2, seed=seeder({}), faults={'hold_clock': 1})
        self.connect(held=True)
        there = lambda: list((self.root / 'xy-forever/tmp').glob('put-%08x-*' % len(long)))
        self.sim.until(there, 'the copy', most=1)
        return there

    @pytest.mark.gate  # a whole first start
    def test_slow_answers_do_not_end_the_recovery_copy(self):
        """The card can take a second for one request: the next part of a file, read ahead, is then still on its way
        when the part before it is to be written. The menu log's write waits until no copy is open."""
        copying = self.copying()
        self.sim.set('a_slow_ms', 700)
        self.sim.set('hold_clock', 0)
        self.sim.until(lambda: not copying(), 'the copy done')
        self.sim.set('a_slow_ms', 0)
        self.set_up()
        self.assertEqual((self.root / 'xy-forever/recovery/content.sha256').read_bytes(), official_list())
        self.assertNotIn('log: menu.txt not written, status | 7', self.menu_log())

    @pytest.mark.gate  # a whole first start
    def test_a_recovery_copy_that_storage_ends_leaves_the_setup_going(self):
        """No answer within a read's 5 s, then storage answers again."""
        self.copying()
        self.sim.set('a_stall_now', 5200)
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.finished()
        self.assertEqual([line for line in self.menu_log() if 'setup: step' in line], STEPS)
        self.wait(lambda: self.lines('menu: line: ')[-1:] == UNSAVED[:1], 'the line, last')
        self.sim.control('power play')
        recovery = self.root / 'xy-forever/recovery/content.sha256'
        self.sim.until(recovery.exists, 'the next start saves them')
        self.assertEqual(recovery.read_bytes(), official_list())
        self.sim.until(lambda: not list((self.root / 'xy-forever/tmp').iterdir()), 'no leftovers')

    @pytest.mark.gate  # a whole first start and the next one
    def test_a_setup_that_storage_stops_says_so_and_goes_on_at_the_next_start(self):
        self.copying()
        self.sim.set('a_stall_now', 7000)
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.wait(lambda: self.lines('menu: save failed: '), 'the setup stopped')
        self.sim.advance(5000)
        said = [line for line in self.lines('menu: line: ') if line.strip()]
        self.assertEqual(said[-1], "Storage doesn't answer.")
        self.assertEqual(self.setup_record(), SETUP_RUNNING)
        self.sim.control('power play')
        self.finished()
        self.assertEqual((self.root / 'xy-forever/recovery/content.sha256').read_bytes(), official_list())

    @pytest.mark.gate  # the setup, then a start with the check
    def test_a_setup_that_cannot_save_the_recovery_files_says_so_when_it_ends(self):
        def seed(root):
            seeder({})(root)
            (root / 'xy-forever').mkdir(exist_ok=True)
            (root / 'xy-forever/blobs').write_bytes(b'')  # no blob can be saved

        self.start(play=False, seed=seed)
        self.connect()
        self.finished()
        self.wait(lambda: self.lines('menu: line: ')[-1:] == UNSAVED[:1], 'the line, last')
        self.sim.control('power play')
        self.wait(lambda: self.lines('menu: line: ')[-1:] == UNSAVED[1:], 'the second line, last')
        self.assertEqual([x for x in self.lines('menu: line: ') if 'Recovery' in x], UNSAVED)

    def waits_set_up(self):
        """A first start nobody connects to: the setup done behind the waiting screen."""
        self.start(play=False, seed=seeder({}))
        self.wait(lambda: self.lines('setup: ended'), 'the setup ended')
        self.sim.settle()
        self.assertEqual(self.setup_record(), SETUP_DONE)
        self.assertEqual((self.shown()[-1], 'progress' in self.shown()), ('waiting', False))

    @pytest.mark.gate
    def test_the_waiting_screen_gives_way_to_the_progress_once_a_computer_connects(self):
        self.start(play=False, slow_ms=2, seed=seeder({}))
        self.wait(lambda: self.lines('frame: waiting'), 'the waiting screen')
        self.wait((self.root / ENTRY / 'files.sha256').exists, 'the setup works meanwhile', most=5)
        self.assertEqual(self.shown()[-1], 'waiting')
        self.connect()
        # The simulator logs the screen change just before its first bar.
        first = self.wait(
            lambda: self.shown()[-1] == 'progress' and next(self.bar_frames(), None), 'the progress bar', most=5
        )
        self.assertGreaterEqual(first[0], 2)  # wherever it has got to
        self.sim.set('a_slow_ms', 0)
        self.set_up()
        self.assertEqual(self.shown().count('waiting'), 1)
        self.assertEqual(self.shown()[-1], 'menu')

    @pytest.mark.gate
    def test_a_computer_that_connects_after_the_setup_finds_the_menu(self):
        self.waits_set_up()
        self.sim.advance(61_000)
        self.assertEqual(self.shown()[-1], 'waiting')  # the setup's page too: no screen saver
        self.connect()
        self.wait(lambda: self.shown()[-1] == 'tutorial', 'the tutorial offered')
        self.sim.advance(61_000)
        self.assertEqual(self.shown()[-1], 'tutorial')  # no screen saver on the offer either
        self.skip_tutorial()
        note = 'OP-XY 1.2.1 is in the library and starts next.'
        self.assertEqual(self.lines('menu: line gone: '), [])  # home's line starts its time only now
        self.wait(lambda: [x for x in self.lines('menu: line gone: ') if x.startswith(note)], 'the line gone', most=500)
        self.assertNotIn('progress', self.shown())

    @pytest.mark.gate
    def test_without_a_computer_m4_alone_goes_on(self):
        self.waits_set_up()
        self.sim.control('unplug')  # a cable is no computer
        for key in (M1, STOP, PLAY):
            self.real_key(key)
        self.assertEqual(self.shown()[-1], 'waiting')
        self.assertFalse(self.in_os())
        self.real_key(M4)
        self.assertEqual(self.shown()[-1], 'tutorial')
        self.real_key(M1)  # skip
        self.assertEqual(self.shown()[-1], 'menu')
        self.sim.advance(500)  # home read (key_ui_keys.ipp home_gate)
        self.real_key(M4)  # home's: the startup firmware
        self.wait(self.in_os, 'both in the OS')

    @pytest.mark.gate
    def test_m4_during_the_setup_shows_its_progress(self):
        self.start(play=False, slow_ms=2, seed=seeder({}))
        self.wait(lambda: self.lines('frame: waiting'), 'the waiting screen')
        for pressed in (1, 0):
            self.sim.control('realkey %d %d' % (M4, pressed))
        self.wait(lambda: self.shown()[-1] == 'progress', 'the progress', most=5)
        for key in (M1, STOP):  # nothing cancels it
            for pressed in (1, 0):
                self.sim.control('realkey %d %d' % (key, pressed))
        self.wait(lambda: self.lines('progress: key %d pressed: ' % STOP) == ['nothing'], 'the keys taken', most=5)
        self.assertEqual(self.lines('progress: key %d pressed: ' % M1), ['nothing'])
        self.sim.set('a_slow_ms', 0)
        self.set_up()

    @pytest.mark.gate
    def test_a_power_cut_while_waiting_resumes_and_waits_again(self):
        self.start(play=False, slow_ms=2, seed=seeder({}))
        self.wait(lambda: (self.root / ENTRY / 'files.sha256').exists(), 'the entry renamed in')
        self.assertEqual((self.shown()[-1], self.setup_record()), ('waiting', SETUP_RUNNING))
        cuts = self.sim.status()['power_ons']
        self.sim.set('a_slow_ms', 0)
        self.sim.control('power plain')
        self.wait(lambda: self.sim.status()['power_ons'] > cuts, 'the restart')
        self.wait(lambda: self.lines('setup: ended'), 'the setup ended')
        self.assertEqual((self.shown()[-1], 'progress' in self.shown()), ('waiting', False))
        self.set_up()
        self.sim.control('power plain')  # set up: a start like any other
        self.wait(self.in_os, 'both in the OS')
        self.assertEqual(self.lines('frame: waiting')[2:], [])

    @pytest.mark.gate
    def test_what_needs_attention_ends_the_wait(self):
        """A failure while it waits, and a setup that found no OS: home says so at once, with no computer."""
        for stock, faults, line in (
            ('stock', {'fail_write': 3}, 'menu: save failed: '),
            ('missing', None, 'menu: line: Add firmware anytime: '),
        ):
            with self.subTest(stock=stock):
                if self.sim:
                    self.tearDown()
                    self.setUp()
                self.start(stock, play=False, seed=seeder({}), faults=faults)
                self.wait(lambda line=line: self.lines(line), 'the line')
                self.sim.settle()
                self.assertIn('waiting', self.shown())
                if stock == 'missing':
                    self.skip_tutorial()
                self.assertEqual(self.shown()[-1], 'menu')

    @pytest.mark.gate  # the sweep cuts the setup everywhere
    def test_a_power_cut_mid_setup_resumes_at_the_next_start(self):
        """A cut after the entry is in (its content set not yet) resumes there: the OS is not copied again."""
        self.start(play=False, slow_ms=2, seed=seeder({}))
        self.wait(lambda: (self.root / ENTRY / 'files.sha256').exists(), 'the entry renamed in')
        self.assertIsNone(self.entry().get('content.sha256'))
        self.assertEqual(self.setup_record(), SETUP_RUNNING)
        cuts = self.sim.status()['power_ons']
        self.sim.set('a_slow_ms', 0)
        self.sim.control('power plain')  # the power lost mid-setup
        self.wait(lambda: self.sim.status()['power_ons'] > cuts, 'the restart')
        shown = len(self.lines('progress: job='))
        self.set_up()
        self.assertIn('setup: due: | it was not finished', self.menu_log())
        self.assertFalse([p for p in self.lines('progress: job=')[shown:] if ' phase=5 ' in p])  # no copy

    @pytest.mark.gate  # the simulator core keeps the plain power-on (test_sim_power_on) and the setup
    def test_an_updated_op_xy_starts_as_it_did(self):
        """An OP-XY updated from an earlier XY Forever never runs the setup; its entry gets its content set."""

        def updated(root):  # its entry as the earlier first start left it: no content set
            sim.seed(root, self.image, listed=False)
            seeder({})(root)
            (root / 'xy-forever/converged.json').write_text(mark_text(root, 'opxy-121'))

        self.start(play=False, seed=updated)
        self.wait(self.in_os, 'both in the OS')
        # the content set written on the way (no upload), then the default booted, as before
        self.assertEqual(self.lines('menu: power-on converge: doubt '), ['640'])  # doubt_content_set | doubt_workspace
        self.assertEqual((self.root / ENTRY / 'content.sha256').read_bytes(), official_list())
        self.assertEqual((self.root / ENTRY / 'firmware.version').read_bytes(), b'1.2.1+0\n')
        self.assertEqual(self.lines('menu: boots the default '), ['opxy-121'])
        self.assertIsNone(self.setup_record())
        ons = self.sim.status()['power_ons']
        self.sim.control('power play')  # the menu: it says why there is no setup
        self.wait(lambda: self.sim.status()['power_ons'] > ons, 'the restart')
        self.connect()
        self.wait(lambda: 'setup: not due: | opxy-121 | is in the library' in self.menu_log(), 'the menu log line')
        self.assertIsNone(self.setup_record())

    def due(self):
        """This boot's word on the setup (the menu log): True due, False not due, None not looked yet."""
        said = [line for line in self.menu_log() if line.startswith(('setup: due:', 'setup: not due:'))]
        return said[0].startswith('setup: due:') if said else None

    @pytest.mark.sweep  # parked: a serial chain of simulator restarts, the run's critical path
    def test_power_cut_anywhere_in_the_setup_resumes_at_the_next_start(self):
        """A cut before the setup's record says done resumes the setup at the next start. A cut after it (the last
        cut point: the record's rename) finds the setup done, and the next start runs nothing."""
        self.start(seed=seeder({}))
        self.finished()
        total = self.sim.status()['storage_ops']  # every mutating storage operation
        self.assertGreater(total, 6)
        for at in sorted({1, 2, 3, 5, total // 4, total // 2, 3 * total // 4, total - 1, total}):
            with self.subTest(cut_after=at):
                shutil.rmtree(self.root)  # a just-installed device again
                sim.seed_fresh(self.root, 'stock', self.image)
                seeder({})(self.root)
                cuts = self.sim.status()['cuts']
                self.sim.set('cut_after', at)  # the next start's at-th change: a cut
                self.sim.control('power play')
                self.wait(lambda: self.sim.status()['cuts'] > cuts, 'the cut')
                self.sim.set('cut_after', 0)
                self.connect()
                self.wait(lambda: self.due() is not None, 'the start after the cut looked at the setup')
                if self.due():
                    log = (self.dir / 'log.txt').read_text(errors='replace').splitlines()
                    cut = max(i for i, line in enumerate(log) if 'power cut after storage operation' in line)
                    self.finished(sum('setup: ended' in line for line in log[:cut]))  # ended after the cut
                else:
                    self.assertEqual(self.setup_record(), SETUP_DONE)
                    self.assertFalse([line for line in self.menu_log() if line.startswith('setup: step')])
                    self.assertFalse((self.root / 'xy-forever/settings.json').exists())
                self.assertEqual(at == total, not self.due())
                self.adopted(official_list())
                self.assertEqual(self.lines('menu: save failed: '), [])
                self.quiet()  # the sequence ended, before the next rmtree


if __name__ == '__main__':
    unittest.main()
