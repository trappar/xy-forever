"""A firmware deleted from the library, as a content pack is: m4 on the Firmware page saves its delete mark (its id among
config.json's desired.deleted), m4 again or the Changes row's m4 takes it away, and the next boot's plan deletes it
(its files counted), frees its space and clears the mark. The default (OP-XY 1.2.1 here) stays: m4 says why and
saves nothing. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import struct
import time
import unittest

import pytest
import test_sim_pack_import as I

from xy_forever import bounds, dev_entry, menu_log
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import xyf_host

M1, M4 = xyf_host.KEYS['m1'], xyf_host.KEYS['m4']
KNOB1 = 10  # its push (menu key_knob1)
KNOB1_BACK, KNOB1_ON = xyf_host.KEYS['knob1-'], xyf_host.KEYS['knob1+']
SLOT = 'xyf-keep-a'
OTHER = 'xyf-keep-b'
SVG = b'<svg id="only-in-development-a"/>'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class FirmwareDelete(I.PackSetup):
    def seeded(self):
        entry = self.root / 'xy-forever/firmware' / SLOT
        files = dev_entry.entry_files(
            sim.STOCK_OS.read_bytes(), {'display/mine.svg': SVG}, dev_entry.KIND_OPEN_XY, slot=SLOT
        )
        for path, data in files.items():
            (entry / path).parent.mkdir(parents=True, exist_ok=True)
            (entry / path).write_bytes(data)
        self.files = len(files)  # os.ldr, manifest.json, content/display/mine.svg, files.sha256
        self.blob = self.root / 'xy-forever/blobs' / hashlib.sha256(SVG).hexdigest()  # kept only by this entry
        self.blob.parent.mkdir(parents=True, exist_ok=True)
        self.blob.write_bytes(SVG)

    def press(self, *keys):
        for k in keys:
            for pressed in (1, 0):
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, pressed))[0], ids.S_OK)

    def logged(self, text, sim_log=False):
        """The menu log's (or the simulator's) last line with text, once there is one more than seen (self.seen counts
        them): what follows text."""
        deadline = time.monotonic() + bounds.WAIT_S
        while True:
            log = self.sim.log.read_text(errors='replace').splitlines() if sim_log else menu_log.live(self.dev)[3]
            lines = [line for line in log if text in line]
            if len(lines) > self.seen.get(text, 0):
                self.seen[text] = len(lines)
                return lines[-1].split(text, 1)[1]
            self.assertLess(time.monotonic(), deadline, text)
            self.sim.advance(100)

    def marked(self, want):
        deadline = time.monotonic() + bounds.WAIT_S
        while self.saved()[1] != want:
            self.assertLess(time.monotonic(), deadline, (self.saved(), want))
            self.sim.advance(100)

    def home_row(self, name):
        """Home's row name as row keys, from the rows the simulator last logged."""
        deadline = time.monotonic() + bounds.WAIT_S
        while True:
            log = self.sim.log.read_text(errors='replace').splitlines()
            shown = [line.split('] menu: rows ', 1)[1] for line in log if '] menu: rows ' in line]
            names = shown[-1].split(' | ', 1)[0].split() if shown else []
            if name in names:
                return [KNOB1_BACK] * 5 + [KNOB1_ON] * names.index(name) + [KNOB1]
            self.assertLess(time.monotonic(), deadline, (name, names))
            self.sim.advance(100)

    @pytest.mark.gate  # the menu driven key by key, then a boot
    def test_mark_undo_refuse_then_delete_at_boot(self):
        self.seen = {}
        # Firmware, each row's m4 from the top: the default stays (m4 says why), another firmware is marked (the seed's
        # other stock copy: its mark taken away again)
        top = [KNOB1_BACK] * 8
        self.press(*self.home_row('firmware'), *top)
        said = []
        for _ in range(3):
            self.press(M4)
            said.append(self.logged('firmware: '))
            if said[-1].startswith('delete | ') and said[-1] != 'delete | ' + SLOT:
                self.press(M4)
                self.assertEqual(self.logged('firmware: '), 'keep | ' + said[-1][len('delete | ') :])
            self.press(KNOB1_ON)
        self.assertIn('stays | opxy-121 | OP-XY 1.2.1 stays: uninstall needs it.', said)
        at = top + [KNOB1_ON] * said.index('delete | ' + SLOT)
        FirmwareDelete.marked(self, SLOT)
        # m4 again: the mark goes; m4 once more, then the Changes row's m4 takes it away
        self.press(*at, M4)
        self.assertEqual(self.logged('firmware: '), 'keep | ' + SLOT)
        self.marked(None)
        self.press(M4)
        self.assertEqual(self.logged('firmware: '), 'delete | ' + SLOT)
        FirmwareDelete.marked(self, SLOT)
        self.press(M1, *self.home_row('changes'), M4)
        self.assertEqual(
            self.logged('] menu: undo change 0: ', sim_log=True), 'Development A %s is kept.' % self.version()
        )
        self.marked(None)
        self.press(M1, *self.home_row('firmware'), *at, M4)
        FirmwareDelete.marked(self, SLOT)
        # the next boot deletes it (its files counted), frees its space and clears the mark
        steps = self.boot()
        self.assertEqual(steps, [(1, 3, 'Deleting Development A'), (2, 3, 'Freeing space'), (3, 3, 'Saving settings')])
        self.assertIn('plan: done | Deleting Development A | %d' % self.files, self.plan_lines())
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertFalse(self.blob.exists())
        self.assertEqual(list((self.root / 'xy-forever/tmp').glob('pkg-v1-delete-*')), [])
        self.assertEqual(self.saved()[1], None)
        self.assertTrue((self.root / 'xy-forever/firmware/opxy-121/os.ldr').exists())

    def version(self):
        return hashlib.sha256(sim.STOCK_OS.read_bytes()).hexdigest()[:12]


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class FirmwareDeleteBesidePacks(I.PackSetup):
    """#535: a firmware delete is no content pack: it does not count against the plan's limit of 24 packs."""

    def seeded(self):
        other = self.root / 'xy-forever/firmware' / OTHER  # the firmware marked for deletion
        for path, data in dev_entry.entry_files(
            sim.STOCK_OS.read_bytes(), {}, dev_entry.KIND_OPEN_XY, slot=OTHER
        ).items():
            (other / path).parent.mkdir(parents=True, exist_ok=True)
            (other / path).write_bytes(data)
        for n in range(23):  # with test.tfw in the inbox: 24 packs, the most the plan holds
            folder = self.root / 'content/dlc' / ('other%02d' % n)
            folder.mkdir(parents=True)
            (folder / 'manifest.json').write_bytes(b'{"folder":"other%02d"}' % n)

    def test_delete_with_24_packs(self):
        self.assertEqual(self.change('delete', OTHER), ids.S_OK)
        FirmwareDelete.marked(self, OTHER)
        steps = self.boot()
        self.assertEqual(steps[0][2], 'Deleting Development B')
        self.assertFalse((self.root / 'xy-forever/firmware' / OTHER).exists())


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class TwoFirmwareDeletes(I.PackSetup):
    """Two firmwares marked for deletion, one boot: each step deletes its own firmware. A delete reads the library
    again, so the steps go from the last row up (an earlier row first moved the later one's)."""

    seeded = FirmwareDelete.seeded

    def test_each_deletes_its_own(self):
        self.save('delete', 'opxy-121-stock', (self.saved()[0], 'opxy-121-stock'))
        self.save('delete', SLOT, (self.saved()[0], 'opxy-121-stock,' + SLOT))
        self.assertEqual([step[2] for step in self.boot()][:2], ['Deleting Development A', 'Deleting a firmware'])
        self.assertEqual(sorted(p.name for p in (self.root / 'xy-forever/firmware').iterdir()), ['opxy-121'])
