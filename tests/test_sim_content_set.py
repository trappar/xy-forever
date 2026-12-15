"""In the simulator: a base the web install adopted has no content set (#183). Its library entry is os.ldr,
manifest.json and files.sha256 only, as the adoption writes it (test_sim_adopt), and a mod build needs the base's
content.sha256. Saving a selection (config.set) accepts it while the live content looks official. Continue then
lists /yaffs2/content/ (dlc/ aside), hashes every file and writes firmware.version and content.sha256 beside the base,
before it builds, installs the content and boots. Content that is not the official set is refused, with the reason
named: a catalog that is not the official one at config.set, any other file during the build, before anything is
written. An OP-XY that had Open-XY (#331: its files beside the official ones, its machines' entries in
op1_factory.json) builds too: the official file is put back and its files are removed (#334). The official set is the
simulator's synthetic content, given by XYF_SIM_OFFICIAL_CONTENT; the device's 1.2.1 digests are checked against the
private manifest when it is present. Synthetic packages (test_sim_mod_job's
kit). Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import json
import os
import re
import shutil
import unittest

import pytest
import test_sim_content_switch as CS
import test_sim_mod_job as J
from test_modpatch import CATALOG, INSERTS
from test_sim_adopt import ENV, SETUP, expected_entry, official_env
from test_sim_config import ConfigBase

from xy_forever import modconfig, native_json, paths, sim
from xy_forever import modsend as MS

HEADER = paths.REPO / 'target/usb_service.hpp'


def open_xy(catalog=CATALOG):
    """catalog as Open-XY's builder leaves it: its machines' entries inserted after each list's official ones."""
    entries = dict(
        engine_types=',\n    {"type": "fm2op", "default_params": [0]}\n,\n    {"type": "dust"}',
        fx_types=',\n    {"type": "ringmod", "id": 1}',
        seq_types=',\n    {"type": "chords", "id": 24}\n',
    )
    for key, at in sorted(INSERTS.items(), key=lambda kv: -kv[1]):
        catalog = catalog[:at] + entries[key].encode() + catalog[at:]
    return catalog


def header_digest(name):
    body = re.search(r'%s\[32\] = \{([^}]*)\}' % name, HEADER.read_text()).group(1)
    return bytes(int(x, 16) for x in re.findall(r'0x([0-9a-f]{2})', body)).hex()


class OfficialFacts(unittest.TestCase):
    def test_the_digests_are_the_official_1_2_1_set(self):
        manifest = paths.XYF / 'content-manifests/1.2.1'
        if not (manifest / 'content.sha256').is_file():
            self.skipTest('no private 1.2.1 content manifest')
        text = (manifest / 'content.sha256').read_bytes()
        self.assertEqual(header_digest('official_list_sha256'), hashlib.sha256(text).hexdigest())
        catalog = re.search(rb'^([0-9a-f]{64})  op1_factory\.json$', text, re.M).group(1).decode()
        self.assertEqual(header_digest('official_catalog_sha256'), catalog)
        version = (manifest / 'firmware.version').read_bytes()
        self.assertIn('official_version[] = "%s\\n"' % version.strip().decode(), HEADER.read_text())


@unittest.skipIf(J.UNAVAILABLE, J.UNAVAILABLE)
class ContentSet(ConfigBase, unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        entry = cls.seeded / 'xy-forever/firmware' / cls.base
        stock = (entry / 'os.ldr').read_bytes()
        for name in ('manifest.json', 'content.sha256'):  # the adoption's entry: no content set
            (entry / name).unlink()
        for name, data in expected_entry(stock).items():
            (entry / name).write_bytes(data)
        (cls.seeded / 'content/stray.txt').unlink()  # the official files and a sound pack (dlc/) only
        # files read in several 8 KiB halves, one ending on a half and one empty: the list as the host makes it
        for path, size in (('samples/big/long.wav', 3 * 8192 + 1000), ('samples/big/even.wav', 2 * 8192)):
            (cls.seeded / 'content' / path).parent.mkdir(parents=True, exist_ok=True)
            (cls.seeded / 'content' / path).write_bytes(bytes((i * 7 + 3) & 0xFF for i in range(size)))
        (cls.seeded / 'content/presets/empty.json').write_bytes(b'')
        cls.official = CS.content(cls.seeded)
        files = {p: b for p, b in cls.official[0].items() if not p.startswith('dlc/')}
        cls.official_text = ''.join('%s  %s\n' % (hashlib.sha256(files[p]).hexdigest(), p) for p in sorted(files))
        before = os.environ.get(ENV)
        os.environ[ENV] = official_env(files)
        cls.addClassCleanup(lambda: os.environ.pop(ENV) if before is None else os.environ.update({ENV: before}))

    def log(self):
        return (self.dir / 'log.txt').read_text(errors='replace')

    def entry(self, name):
        path = self.root / 'xy-forever/firmware' / self.base / name
        return path.read_bytes() if path.exists() else None

    def set_mods(self, mods):
        return modconfig.set_inputs(
            self.dev, mods, modconfig.UNVERIFIED, sleep=lambda s: self.sim.advance(int(s * 1000))
        )

    def prepare(self, root):
        """The device as each test finds it at power-on (the start's own content set reads it)."""
        before = {
            'test_a_changed_catalog_is_kept_and_only_the_build_needs_the_official_one': self.catalog_changed,
            'test_changed_content_builds_as_found': self.sample_changed,
            'test_an_op_xy_that_had_open_xy_builds': self.open_xy_left,
            'test_mods_build_on_the_onboarded_entry': self.fresh_install,
        }.get(self._testMethodName)
        if before:
            before(root)

    def started(self):
        """The start's own checks are over (#289: the base's content set written or skipped)."""
        self.wait_log(lambda: self.lines('menu: home row: ') and not self.job_running(), 'the start', 30.0)

    def job_running(self):
        code, f = MS.job_status(self.dev, 0)
        return code == 0 and f['phase'] < 8

    def menu_log(self):
        """This boot's menu log, its lines without their times (#356), page by page."""
        text, at = '', 0
        while True:
            code, _, got, end, _, part = self.dev.menu_log(at)
            self.assertEqual(code, 0)
            text += part
            at = got + len(part)
            if at >= end or not part:
                break
        return [line.split(' ', 1)[1] for line in text.splitlines() if ' ' in line]

    @pytest.mark.sim
    def test_a_web_installed_base_gets_its_content_set_at_the_next_start_then_builds(self):
        """Kept: every OP-XY installed from the earlier web app gets its content set this way, with no upload (#289)."""
        self.wait_log(lambda: self.lines("menu: line: OP-XY 1.2.1's content list is in the library."), 'the set', 30.0)
        # #413: a line only for information goes passing_ms (5 s) after it is first drawn, by the device's clock
        self.wait_log(lambda: self.lines('menu: line gone: '), 'the line gone')
        gone = re.fullmatch(
            r"OP-XY 1.2.1's content list is in the library\. at (\d+) ms \(shown at (\d+) ms\)",
            self.lines('menu: line gone: ')[0],
        )
        self.assertTrue(gone, self.lines('menu: line gone: '))
        self.assertEqual(int(gone[1]) - int(gone[2]), 5000)
        self.assertEqual(self.entry('content.sha256'), self.official_text.encode())
        self.assertEqual(self.entry('firmware.version'), b'1.2.1+0\n')
        self.assertFalse((self.root / 'xy-forever/tmp' / ('cset-' + self.base)).exists())
        shown = len(self.progress())
        self.assertEqual(self.set_mods(['alpha']), (0, ''))
        self.saved(['alpha'])
        self.cont()
        entry = self.booted()
        self.assertIn(entry, ('mods-a', 'mods-b'))
        self.saved_as(entry, ['alpha'])
        self.assertNotIn('Reading OP-XY 1.2.1 content', {p['title'] for p in self.progress()[shown:]})  # not again

    @pytest.mark.gate  # the menu's start keeps the content set; this is the plain power-on's way to it
    def test_a_plain_power_on_writes_a_missing_content_set_then_boots(self):
        """A's doubt (doubt_content_set) makes the plain power-on converge first: the two files back, then the OS."""
        self.wait_log(lambda: self.entry('content.sha256'), 'the start-time set', 30.0)
        self.started()
        for name in ('content.sha256', 'firmware.version'):
            (self.root / 'xy-forever/firmware' / self.base / name).unlink()
        self.mark = len(self.lines('menu: boots the default ')), len(self.lines('menu: save failed: '))
        self.sim.control('power plain')
        self.assertEqual(self.booted(), self.base)
        self.assertTrue(int(self.lines('menu: power-on converge: doubt ')[-1]) & 128)  # doubt_content_set
        self.assertEqual(self.entry('content.sha256'), self.official_text.encode())
        self.assertEqual(self.entry('firmware.version'), b'1.2.1+0\n')

    def catalog_changed(self, root):
        (root / 'content/op1_factory.json').write_bytes(CATALOG + b' ')

    @pytest.mark.gate  # the build's one content refusal: the simulator core keeps the build
    def test_a_changed_catalog_is_kept_and_only_the_build_needs_the_official_one(self):
        """#407: the start's set takes the content as found; config.set accepts; the build says what mods need."""
        self.started()
        self.assertEqual(self.set_mods(['alpha']), (0, ''))
        self.saved(['alpha'])
        self.cont()
        self.assertEqual(self.failed(), "Build failed: mods need OP-XY 1.2.1's own op1_factory.json.")
        self.assertEqual((self.root / 'content/op1_factory.json').read_bytes(), CATALOG + b' ')

    def sample_changed(self, root):
        sample = root / 'content/samples/kick/one.wav'
        sample.write_bytes(sample.read_bytes() + b'!')

    @pytest.mark.gate  # the simulator core keeps the build on the official set
    def test_changed_content_builds_as_found(self):
        """#407: a changed official file no longer stops anything: the start's set takes it as found, mods build on it,
        and the file stays as it was."""
        self.wait_log(lambda: self.entry('content.sha256'), 'the start-time set', 30.0)
        self.assertIn('content set: written for | %s' % self.base, self.menu_log())
        self.assertEqual(self.set_mods(['alpha']), (0, ''))
        self.saved(['alpha'])
        self.cont()
        self.assertIn(self.booted(), ('mods-a', 'mods-b'))
        sample = self.official[0]['samples/kick/one.wav'] + b'!'
        self.assertEqual((self.root / 'content/samples/kick/one.wav').read_bytes(), sample)

    EXTRAS = {
        'display/fm2op.svg': b'<svg/>',
        'presets/fm2op/init.json': b'{}',
        'aux_presets/cv/one.json': b'{}',
        'presets/alpha/default.json': b'{"from": "open-xy"}',  # a machine both install: the mod's replaces it
    }

    def open_xy_left(self, root):
        for path, data in self.EXTRAS.items():
            (root / 'content' / path).parent.mkdir(parents=True, exist_ok=True)
            (root / 'content' / path).write_bytes(data)
        changed = open_xy()
        self.assertEqual(json.loads(changed)['engine_types'][0], json.loads(CATALOG)['engine_types'][0])
        (root / 'content/op1_factory.json').write_bytes(changed)

    @pytest.mark.gate  # the simulator core keeps the stock build
    def test_an_op_xy_that_had_open_xy_builds(self):
        """#331: Open-XY's files stay out of the set; op1_factory.json is put back to the official bytes (#289: at the
        start, with the set). #407: Open-XY's files stay where they are."""
        self.wait_log(lambda: self.entry('content.sha256'), 'the start-time set', 30.0)
        self.assertEqual(self.entry('content.sha256'), self.official_text.encode())
        self.assertEqual(self.set_mods(['alpha']), (0, ''))
        self.saved(['alpha'])
        self.cont()
        entry = self.booted()
        self.assertIn(entry, ('mods-a', 'mods-b'))
        self.assertEqual(self.disk_default(), entry)
        self.assertEqual((self.root / 'xy-forever/content-official/op1_factory.json').read_bytes(), CATALOG)
        files, dirs = self.expected(entry)  # the mods' content (the mod's own file where Open-XY had one) ...
        self.assertIn('presets/alpha/default.json', files)
        left = {p: d for p, d in self.EXTRAS.items() if p not in files}  # ... and Open-XY's other files
        folders = {'/'.join(p.split('/')[:n]) for p in left for n in range(1, p.count('/') + 1)}
        self.assertEqual(CS.content(self.root), ({**files, **left}, dirs | folders))
        self.assertEqual(list((self.root / 'xy-forever/tmp').glob('put-*')), [])

    @pytest.mark.gate  # a refusal: the simulator core keeps the build
    def test_a_catalog_that_cannot_be_put_back_is_refused(self):
        """An official entry changed too: never put back; the build says what mods need, and the catalog stays."""
        self.wait_log(lambda: self.entry('content.sha256'), 'the start-time set', 30.0)
        changed = open_xy(CATALOG.replace(b'"f1"', b'"f2"'))
        self.assertEqual(self.set_mods(['alpha']), (0, ''))
        self.saved(['alpha'])
        for name in ('content.sha256', 'firmware.version'):  # a base without its set again
            (self.root / 'xy-forever/firmware' / self.base / name).unlink()
        (self.root / 'content/op1_factory.json').write_bytes(changed)
        self.cont()
        self.assertEqual(self.failed(), "Build failed: mods need OP-XY 1.2.1's own op1_factory.json.")
        self.assertEqual((self.root / 'content/op1_factory.json').read_bytes(), changed)

    def fresh_install(self, root):
        """A fresh install (#289): no firmware in the library (the mod packages stay), the stock updater's os.ldr."""
        library = root / 'xy-forever'
        stock = (library / 'firmware' / self.base / 'os.ldr').read_bytes()
        shutil.rmtree(library / 'firmware')
        for name in ('state-a.json', 'state-b.json', 'state.txt', 'converged.json'):
            (library / name).unlink(missing_ok=True)
        (root / sim.STOCK_UPGRADE).parent.mkdir(parents=True, exist_ok=True)
        (root / sim.STOCK_UPGRADE).write_bytes(stock)
        os.environ['XYF_SIM_STOCK_OS'] = '%s %d' % (
            hashlib.sha256(stock).hexdigest(),
            len(stock),
        )  # the synthetic stock
        self.addCleanup(os.environ.pop, 'XYF_SIM_STOCK_OS')

    @pytest.mark.gate  # the simulator core keeps the setup (test_sim_adopt) and the build on its kind of entry (above)
    def test_mods_build_on_the_onboarded_entry(self):
        """The first start's setup leaves an entry mods build on at once (#280's failure gone)."""
        self.wait_log(lambda: self.lines('setup: ended'), 'the setup', 30.0)
        onboarded = self.root / 'xy-forever/firmware/opxy-121'
        self.assertEqual((onboarded / 'content.sha256').read_text(), self.official_text)
        self.wait_log(
            lambda: (
                (self.root / SETUP).read_bytes() == native_json.record(native_json.ONBOARDING_SCHEMA, {'state': 'done'})
            ),
            'the setup done',
            30.0,
        )
        self.assertEqual(self.set_mods(['alpha']), (0, ''))
        self.saved(['alpha'])
        self.assertEqual(self.config()['base'], 'opxy-121')
        self.cont()
        entry = self.booted()
        self.assertIn(entry, ('mods-a', 'mods-b'))
        self.saved_as(entry, ['alpha'])
