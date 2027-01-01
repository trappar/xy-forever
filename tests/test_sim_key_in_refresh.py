"""A key pressed while the menu reads the library again (after every save, and what a computer writes): it still acts,
on the firmware or change it was pressed on, or not at all when that is no longer the same. Needs clang++ and the
private stock 1.2.1 images (skipped without them). No device access."""

import os
import shutil
import unittest

import pytest
import test_sim_pack_import as I

from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host import xyf_host

READ = 'menu: the library read again'
M1, M2, M3, M4, SHIFT = (xyf_host.KEYS[k] for k in ('m1', 'm2', 'm3', 'm4', 'shift'))
MARKED = 'menu: firmware mark: '


@pytest.mark.sim  # the key and the reading in one menu pass: only the menu's own loop has both
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class KeyInRefresh(I.PackSetup):
    def seeded(self):
        self.firmware = self.root / 'xy-forever/firmware'
        for name in 'mine-a', 'mine-b', 'mine-c':
            self.add(name)

    def add(self, name):
        stock = self.firmware / 'opxy-121'
        folder = self.firmware / name
        folder.mkdir()
        os.link(stock / 'os.ldr', folder / 'os.ldr')
        manifest = (stock / 'manifest.json').read_bytes()
        (folder / 'manifest.json').write_bytes(manifest.replace(b'"OP-XY 1.2.1"', b'"%s"' % name.encode()))

    def select(self, name):
        """The Firmware page, its row of firmware name."""
        rows = sorted(p.name for p in self.firmware.iterdir())
        self.press(*self.home_row('firmware'), *[I.KNOB1_BACK] * 8, *[I.KNOB1_ON] * rows.index(name))

    def pressed_in_it(self, *keys, action='enable', library=lambda: None):
        """A pack change saved, library() done to the disk meanwhile, and the owner's keys pressed while the menu waits
        for the library's list after it."""
        self.sim.set('hold_clock', 1)  # only advance moves the clock: the save and the wait come when the test looks
        self.assertEqual(self.held(lambda: self.change(action, 'test.tfw')), ids.S_OK)
        self.sim.set('a_slow_ms', 400)
        on = lambda: 'test.tfw' in (self.saved()[0] or '')
        self.assertNotEqual(on(), action == 'enable')  # a real change: what else the menu writes opens a window too
        self.sim.until(lambda: on() == (action == 'enable'), 'the save', most=20)
        self.assertTrue(self.sim.status()['rw_open'])
        library()
        self.sim.until(lambda: not self.sim.status()['rw_open'], 'its end', most=20)
        self.sim.advance(60)  # the menu waits for the list now
        reads = len(self.lines(READ))
        for key, down in keys:
            self.assertTrue(self.sim.control('realkey %d %d' % (key, down)).get('ok'))
        self.sim.advance(60)
        self.assertEqual(self.lines('menu: real key ')[-1].split()[0], str(keys[-1][0]))  # taken in the wait
        self.assertEqual(len(self.lines(READ)), reads)
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.sim.until(lambda: len(self.lines(READ)) > reads, 'the reading', most=20)

    def test_shift_m4_applies_the_changes(self):
        self.pressed_in_it((SHIFT, 1), (M4, 1), (M4, 0), (SHIFT, 0))
        self.sim.until(self.live.exists, 'the import', most=100)

    def owner(self, *controls):
        for control in controls:
            self.assertTrue(self.sim.control(control).get('ok'), control)

    def test_shift_m4_right_after_a_change(self):
        """Pressed before the menu's next look at what waits, it did nothing: after knob 2 on Home's firmware row, and
        after a sound pack's m3."""
        self.press(*self.home_row('firmware')[:-1])
        self.sim.settle()
        self.sim.set('hold_clock', 1)
        self.owner('knob 2 2')
        self.sim.until(lambda: self.lines('menu: base picked: '), 'the pick', most=1)
        self.owner(*('realkey %d %d' % key for key in ((SHIFT, 1), (M4, 1), (M4, 0), (SHIFT, 0))))
        self.sim.set('hold_clock', 0)
        self.until(lambda: self.lines('menu: plan ended, the menu stays'), 'the plan')
        self.sim.settle()
        self.press(*self.home_row('sound packs'))
        self.until(lambda: self.lines('] pack page: ')[-1:] and '1 rows' in self.lines('] pack page: ')[-1], 'the pack')
        self.sim.settle()
        self.sim.set('hold_clock', 1)
        self.owner(*('realkey %d %d' % key for key in ((M3, 1), (M3, 0), (M1, 1), (M1, 0), (SHIFT, 1))))
        self.sim.set('hold_clock', 0)
        self.press(M4)  # a computer's: found after the menu took the change, in the same look
        self.key(SHIFT, 0)
        self.sim.until(self.live.exists, 'the import', most=100)

    def test_m2_marks_the_firmware_it_was_pressed_on(self):
        """Its row moved: a computer deleted the firmware above it. Then that firmware itself is gone: none is marked."""
        m2 = (M2, 1), (M2, 0)
        gone = lambda name: lambda: shutil.rmtree(self.firmware / name)
        self.select('mine-b')
        self.pressed_in_it(*m2, library=gone('mine-a'))
        self.sim.settle()
        self.assertEqual(self.lines(MARKED), ['mine-b: note='])
        self.pressed_in_it(*m2, action='disable', library=gone('mine-b'))
        self.sim.settle()
        self.assertEqual(len(self.lines(MARKED)), 1)

    @pytest.mark.gate
    def test_undo_undoes_only_the_change_it_was_pressed_on(self):
        """Review's m2, once another change listed is gone: nothing. With the same ones listed after it: that one alone."""
        m2 = (M2, 1), (M2, 0)
        for name in 'mine-a', 'mine-b':
            self.select(name)
            self.press(M2, M1)  # marked for deletion
        self.sim.settle()
        self.press(M1, I.KNOB1_ON)  # Review, mine-b's row
        self.sim.settle()
        self.pressed_in_it(*m2, library=lambda: shutil.rmtree(self.firmware / 'mine-a'))
        self.sim.settle()
        self.assertEqual(self.lines('menu: undo change '), [])
        self.assertEqual(self.saved()[1], 'mine-a,mine-b')
        self.pressed_in_it(*m2, action='disable')
        self.sim.settle()
        self.assertEqual(len(self.lines('menu: undo change ')), 1)
        self.until(lambda: self.saved()[1] == 'mine-a', 'mine-b kept', 100)

    @pytest.mark.gate
    def test_undo_all_undoes_only_what_was_listed(self):
        """Review's m3, once one of the changes listed is gone: nothing. With the same ones listed after it: all undone."""
        m3 = (M3, 1), (M3, 0)
        self.select('mine-a')
        self.first_mark_and_review()
        self.press(M1)
        for name in 'mine-b', 'mine-c':
            self.select(name)
            self.press(M2, M1)  # marked for deletion
        self.sim.settle()
        self.press(M1)  # Review
        self.pressed_in_it(*m3, library=lambda: shutil.rmtree(self.firmware / 'mine-a'))
        self.sim.settle()
        self.assertEqual(self.lines('menu: undo all: '), [])
        self.assertEqual(self.saved()[1], 'mine-a,mine-b,mine-c')
        self.pressed_in_it(*m3, action='disable')
        self.sim.settle()
        self.assertEqual(len(self.lines('menu: undo all: ')), 1)
        self.until(lambda: self.saved()[1] == 'mine-a', 'mine-b and mine-c kept', 100)

    def first_mark_and_review(self):
        """m2, m1, m1 on mine-a, in one look at the keys: the changes were not listed yet, and the last one did nothing."""
        self.sim.settle()
        self.sim.set('hold_clock', 1)
        self.owner(*('realkey %d %d' % (key, down) for key in (M2, M1, M1) for down in (1, 0)))
        self.sim.until(lambda: 'mine-a' in self.lines('menu: changes ')[-1], 'the mark', most=1)
        self.sim.set('hold_clock', 0)
        self.sim.settle()
        self.assertEqual(self.lines('menu: screen ')[-1].split()[0], '7')  # Review

    def m4_while(self, library):
        """m4 in the wait, library() done meanwhile; no other change waits."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.sim.settle()
        self.pressed_in_it((M4, 1), (M4, 0), action='disable', library=library)

    def nothing_boots(self, refused):
        self.until(lambda: self.lines(refused), 'the refusal')
        self.sim.settle()
        self.assertEqual(self.lines('menu: boots '), [])

    @pytest.mark.gate
    def test_m4_on_a_startup_firmware_gone_starts_no_other(self):
        self.m4_while(lambda: shutil.rmtree(self.firmware / 'opxy-121'))
        self.nothing_boots('menu: no boot: not the firmware m4 was pressed on')

    @pytest.mark.gate
    def test_m4_while_the_default_changes_starts_no_other(self):
        """A computer made another firmware the library's default meanwhile."""
        default = self.root / 'xy-forever/state-a.json'
        self.m4_while(lambda: default.write_bytes(sim.slot_text('mine-b', 9)))
        self.nothing_boots('menu: no boot: not the firmware m4 was pressed on')

    @pytest.mark.gate
    def test_m4_on_a_selected_firmware_gone_starts_no_other(self):
        self.select('mine-b')
        self.m4_while(lambda: shutil.rmtree(self.firmware / 'mine-b'))
        self.nothing_boots('menu: boot once: mine-b: ')


if __name__ == '__main__':
    unittest.main()
