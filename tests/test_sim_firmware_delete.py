"""A firmware deleted from the library, as a sound pack is: m2 on the Firmware page saves its delete mark (its id among
config.json's desired.deleted), m2 again or m2 on its row in Review takes it away, and the next boot's plan deletes it
(its files counted), frees its space and clears the mark. The OP-XY 1.2.1 recovery entry stays. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device access."""

import hashlib
import json
import shutil
import unittest

import pytest
import test_sim_pack_import as I
import test_sim_startup as startup

from xy_forever import dev_entry, menu_log
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import xyf_host

M1, M2, M4 = (xyf_host.KEYS[k] for k in ('m1', 'm2', 'm4'))
SHIFT = 55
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

    def logged(self, text, sim_log=False):
        """The menu log's (or the simulator's) last line with text, once there is one more than seen (self.seen counts
        them): what follows text."""
        log = self.log if sim_log else lambda: menu_log.live(self.dev)[3]
        lines = lambda: [line.split(text, 1)[1] for line in log() if text in line]
        got = self.until(lambda: len(new := lines()) > self.seen.get(text, 0) and new, text, 100)
        self.seen[text] = len(got)
        return got[-1]

    def marked(self, want):
        self.until(lambda: self.saved()[1] == want, 'the mark: %s' % want, 100)

    @pytest.mark.gate  # the menu driven key by key, then a boot
    def test_mark_undo_then_delete_at_boot(self):
        self.seen = {}
        # Firmware, each row's m2 from the top: the default and another firmware can be marked (the seed's
        # other stock copy: its mark taken away again)
        top = [KNOB1_BACK] * 8
        self.press(*self.home_row('firmware'), *top)
        said = []
        for _ in range(3):
            self.press(M2)
            said.append(self.logged('firmware: '))
            if said[-1].startswith('delete | ') and said[-1] != 'delete | ' + SLOT:
                self.press(M2)
                self.assertEqual(self.logged('firmware: '), 'keep | ' + said[-1][len('delete | ') :])
            self.press(KNOB1_ON)
        self.assertIn('stays | opxy-121 | OP-XY 1.2.1 is kept for recovery.', said)
        at = top + [KNOB1_ON] * said.index('delete | ' + SLOT)
        FirmwareDelete.marked(self, SLOT)
        # m2 again: the mark goes; m2 once more, then m2 on its row in Review takes it away
        self.press(*at, M2)
        self.assertEqual(self.logged('firmware: '), 'keep | ' + SLOT)
        self.marked(None)
        self.press(M2)
        self.assertEqual(self.logged('firmware: '), 'delete | ' + SLOT)
        FirmwareDelete.marked(self, SLOT)
        self.press(M1, M1, M2)
        self.assertEqual(
            self.logged('] menu: undo change 0: ', sim_log=True), 'Development A %s is kept.' % self.version()
        )
        self.marked(None)
        self.press(M1, *self.home_row('firmware'), *at, M2)
        FirmwareDelete.marked(self, SLOT)
        # a step that fails stops the plan: it says so, closes the write window, and the mark stays
        self.sim.set('rename_fault_kind', 1)
        self.sim.set('rename_fault', 2)  # past the plan's mark: the firmware's folder into tmp/
        self.assertEqual(self.stopped(), 'Deleting Development A failed: storage error.')
        self.sim.settle()
        self.assertEqual((self.sim.status()['rw_open'], self.saved()[1]), (0, SLOT))
        # the next boot deletes it (its files counted), frees its space and clears the mark: in one write window (its own
        # close would cost each step 0.16 s), so on a full disk config.json is written with the space just freed
        self.sim.set('space', 0)
        windows = self.sim.status()['rw_mounts']
        steps = self.boot()
        self.assertEqual(self.sim.status()['rw_mounts'] - windows, 3)  # and the menu log's, before and after the OS
        self.assertEqual(steps, [(1, 3, 'Deleting Development A'), (2, 3, 'Freeing space'), (3, 3, 'Saving settings')])
        self.assertIn('plan: done | Deleting Development A | %d' % self.files, self.plan_lines())
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())
        self.assertFalse(self.blob.exists())
        self.assertEqual(list((self.root / 'xy-forever/tmp').glob('pkg-v1-delete-*')), [])
        self.assertEqual(self.saved()[1], None)
        self.assertTrue((self.root / 'xy-forever/firmware/opxy-121/os.ldr').exists())

    @pytest.mark.gate
    def test_the_startup_firmware_marked_starts_nothing(self):
        """m4 while the next boot would delete the startup firmware: refused on Firmware and on Home. SHIFT + m4 deletes
        it and stays; m4 is still refused."""
        self.seen = {}
        self.assertEqual(startup.Startup.pick(self, SLOT), ids.S_OK)
        startup.Startup.written(self, SLOT)
        self.press(*self.home_row('firmware'), M2)  # (opens on the startup one)
        self.assertEqual(self.logged('firmware: '), 'delete | ' + SLOT)
        self.marked(SLOT)
        for page in ((), (M1,)):
            self.press(*page, M4)
        self.sim.settle()
        live = '\n'.join(menu_log.live(self.dev)[3])
        self.assertNotIn('plan: ', live)
        self.assertNotIn('leave: ', live)
        self.assertTrue((self.root / 'xy-forever/firmware' / SLOT / 'os.ldr').exists())
        self.key(SHIFT, 1)
        self.press(M4)
        self.key(SHIFT, 0)
        self.marked(None)
        self.assertFalse((self.root / 'xy-forever/firmware' / SLOT).exists())

    def version(self):
        return hashlib.sha256(sim.STOCK_OS.read_bytes()).hexdigest()[:12]


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class FirmwareDeleteBesidePacks(I.PackSetup):
    """A firmware delete is no sound pack: it does not count against the plan's limit of 24 packs."""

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


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class LastFirmware(I.PackSetup):
    """Kept: a firmware is deleted only while another one that stays has an intact image."""

    def seeded(self):
        FirmwareDelete.seeded(self)
        shutil.rmtree(self.root / 'xy-forever/firmware/opxy-121-stock')

    @pytest.mark.gate  # a restart for each case
    def test_the_last_one_that_starts_stays(self):
        """1.2.1 is the startup firmware and A is marked. 1.2.1's image or entry is gone, or the image is cut
        short or damaged, with 1.2.1 or A as the default: A, its mark and the startup choice stay. With 1.2.1 back, A is deleted."""
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        self.sim.settle()
        library, aside = self.root / 'xy-forever/firmware', self.root.parent / 'aside'
        entry = library / 'opxy-121'
        good = (entry / 'os.ldr').read_bytes()
        config = lambda: json.loads((self.root / I.CONFIG).read_bytes())['desired']
        kept = config()
        self.assertEqual((kept['base'], kept['deleted']), ('opxy-121', [SLOT]))
        broken = {'no image': None, 'cut short': good[:-4], 'damaged': good[:-1] + bytes([good[-1] ^ 1])}
        for default in ('opxy-121', SLOT):
            for name in ('no entry', *broken):
                with self.subTest(name, default=default):
                    shutil.copytree(entry, aside)
                    if name == 'no entry':
                        shutil.rmtree(entry)
                    elif broken[name] is None:
                        (entry / 'os.ldr').unlink()
                    else:
                        (entry / 'os.ldr').write_bytes(broken[name])
                    self.restart(default)
                    self.assertEqual(self.stopped(), "Can't delete the last firmware.")
                    self.assertTrue((library / SLOT / 'os.ldr').exists())
                    self.assertEqual(config(), kept)
                    shutil.rmtree(entry, ignore_errors=True)
                    aside.rename(entry)
        self.restart(SLOT)
        self.boot()
        self.assertFalse((library / SLOT).exists())

    @pytest.mark.gate  # a restart and a boot
    def test_a_later_entry_that_starts_is_enough(self):
        """The first entry that stays is damaged, the second is not and is the startup firmware: A is deleted."""
        library = self.root / 'xy-forever/firmware'
        shutil.copytree(library / 'opxy-121', library / 'opxy-121-copy')
        self.restart('opxy-121-copy')
        self.assertEqual(self.dev.set_startup('opxy-121-copy'), ids.S_OK)
        self.save('delete', SLOT, (self.saved()[0], SLOT))
        self.sim.settle()
        image = library / 'opxy-121/os.ldr'
        image.write_bytes(image.read_bytes()[:-4])
        self.restart('opxy-121-copy')
        self.boot()
        self.assertFalse((library / SLOT).exists())

    def restart(self, default):
        self.dev.t.close()
        self.sim.stop()
        for slot in (self.root / 'xy-forever').glob('state-*.json'):
            slot.unlink()
        (self.root / 'xy-forever/state-a.json').write_bytes(sim.slot_text(default, 1))
        self.sim.start()
        self.dev = self.connect()
        self.sim.settle()
