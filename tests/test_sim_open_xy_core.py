"""Open-XY's core as a file of its own (/yaffs2/open-xy/core.xymod) in the simulator: `xyf add` replaces it whole or not
at all, whenever the power goes, and the menu says why an Open-XY that needs one can't start instead of starting it. The
files' rules: tests/native/open_xy_core_test.cpp, tests/test_open_xy_zip.py. The core is made here. Needs clang++ and the
private stock 1.2.1 images (skipped without them). No device access."""

import unittest

import pytest
import test_sim_pack_import as I
from test_open_xy_zip import core_xymod

from xy_forever import open_xy_core, open_xy_zip, package_records
from xy_forever.common import Refused
from xy_forever.xyf_entry import firmware_fields

ENTRY = 'xy-forever/firmware/opxy-121'
CORE = 'open-xy/core.xymod'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class OpenXyCore(I.PackSetup):
    def seeded(self):  # the startup firmware is an Open-XY whose core has to be for firmware 1
        image = (self.root / ENTRY / 'os.ldr').read_bytes()
        fields = dict(firmware_fields('Open-XY', '1.0.0', 'open-xy', image), core=1)
        (self.root / ENTRY / 'manifest.json').write_bytes(package_records.document(fields))
        self.core = self.root / CORE
        self.core.parent.mkdir()
        self.core.write_bytes(core_xymod(1, '1.0.0', 200_000))

    def add(self, data):
        lines = []
        code = open_xy_core.add(self.dev, open_xy_core.read(data), open_xy_zip.library_entries(self.dev), lines.append)
        return code, lines

    def test_a_missing_damaged_or_foreign_core_is_said_before_the_start(self):
        self.sim.settle()
        good = self.core.read_bytes()
        said = lambda: self.lines('Startup ')
        for data, why in (
            (None, 'core missing'),
            (good[:-20], 'core damaged'),
            (good[:-1] + b'x', 'core damaged'),
            (core_xymod(2), "core doesn't match"),
        ):
            with self.subTest(why=why):
                if data is None:
                    self.core.unlink()
                else:
                    self.core.write_bytes(data)
                before = len(said())
                self.dev.t.close()
                self.sim.control('power plain')
                self.sim.wait_listening(30.0)
                line = 'Open-XY 1.0.0: ' + why  # (by its library id until the catalog is read)
                self.sim.until(lambda n=before, want=line: want in said()[n:], line, 5000)
        # from that menu a computer puts a whole one there, and m4 starts it
        self.reconnect()
        self.sim.settle()
        self.assertEqual(self.add(good), (0, ['xyf add: core 1.0.0 sent']))
        self.converge()
        self.os_runs()
        self.sim.control('power plain')
        self.os_runs()

    def test_a_cut_update_leaves_the_old_core_or_the_new_one(self):
        self.sim.settle()
        old = self.core.read_bytes()
        new = core_xymod(1, '1.1.0', 30_000)
        with self.assertRaisesRegex(Refused, 'it is for Open-XY firmware 2 and yours is firmware 1'):
            self.add(core_xymod(2))
        self.assertEqual(self.core.read_bytes(), old)
        ends = []
        for step in range(1, 40):
            self.core.write_bytes(old)
            cuts = self.sim.status()['cuts']
            self.sim.set('cut_after', step)
            try:
                code, _ = self.add(new)
            except OSError, TimeoutError:
                code = None
            self.sim.set('cut_after', 0)
            cut = self.sim.status()['cuts'] > cuts
            found = self.core.read_bytes()
            self.assertIn(found, (old, new), step)
            ends.append(found == new)
            if not cut:
                self.assertEqual((code, found), (0, new))
                break
            self.menu_again()
            self.assertEqual(sorted(p.name for p in self.core.parent.iterdir()), ['core.xymod'])
        else:
            self.fail('no whole update within 39 storage steps')
        self.assertGreater(ends.count(False), 1)
