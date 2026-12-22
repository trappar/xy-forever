"""In the simulator: a base the web install adopted has no content set. Its library entry is os.ldr,
manifest.json and files.sha256 only, as the adoption writes it (test_sim_adopt), and the content switch needs the base's
content.sha256. The menu's start lists /yaffs2/content/ (dlc/ aside), hashes every file and writes firmware.version and
content.sha256 beside the base; a plain power-on whose base lacks them converges first (doubt_content_set). The official
set is the simulator's synthetic content, given by XYF_SIM_OFFICIAL_CONTENT; the device's 1.2.1 digests are checked
against the private manifest when it is present. Needs clang++ and the private stock 1.2.1 images (skipped without
them). No device access."""

import hashlib
import os
import re
import tempfile
import unittest
from pathlib import Path

import pytest
import test_sim_content_switch as CS
from sim_base import CATALOG, INSERTS, OFFICIAL, UNAVAILABLE, Menu, official_text, stock
from test_sim_adopt import ENV, expected_entry, official_env

from xy_forever import device_jobs as MS
from xyf_dev import paths, sim

HEADER = paths.REPO / 'target/menu/usb_menu.hpp'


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


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class ContentSet(Menu, CS.Switch, unittest.TestCase):
    base = 'modbase'

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-simcset-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.seed_base(stock(), CATALOG, official_text(OFFICIAL))
        (cls.seeded / 'xy-forever/state-a.json').write_bytes(sim.slot_text(cls.base, 2))  # the base is the default
        cls.seed_content()
        entry = cls.seeded / 'xy-forever/firmware' / cls.base
        image = (entry / 'os.ldr').read_bytes()
        for name in ('manifest.json', 'content.sha256'):  # the adoption's entry: no content set
            (entry / name).unlink()
        for name, data in expected_entry(image).items():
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

    def started(self):
        """The start's own checks are over (the base's content set written or skipped)."""
        self.wait_log(lambda: self.lines('menu: home row: ') and not self.job_running(), 'the start', 30.0)

    def job_running(self):
        code, f = MS.job_status(self.dev, 0)
        return code == 0 and f['phase'] < 8

    def menu_log(self):
        """This boot's menu log, its lines without their times, page by page."""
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
    def test_a_web_installed_base_gets_its_content_set_at_the_next_start(self):
        """Kept: every OP-XY installed from the earlier web app gets its content set this way, with no upload."""
        self.wait_log(lambda: self.lines("menu: line: OP-XY 1.2.1's content list is in the library."), 'the set', 30.0)
        # A line only for information goes passing_ms (5 s) after it is first drawn, by the device's clock
        self.wait_log(lambda: self.lines('menu: line gone: '), 'the line gone')
        gone = re.fullmatch(
            r"OP-XY 1.2.1's content list is in the library\. at (\d+) ms \(shown at (\d+) ms\)",
            self.lines('menu: line gone: ')[0],
        )
        self.assertTrue(gone, self.lines('menu: line gone: '))
        # ... at the first menu pass from then on: a pass at work (a read of A's, say) ends first, some ms later
        self.assertIn(int(gone[1]) - int(gone[2]), range(5000, 5100))
        self.assertEqual(self.entry('content.sha256'), self.official_text.encode())
        self.assertEqual(self.entry('firmware.version'), b'1.2.1+0\n')
        self.assertFalse((self.root / 'xy-forever/tmp' / ('cset-' + self.base)).exists())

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
