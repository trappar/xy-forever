"""The menu's Mods page in the simulator: Open-XY's mods read from /yaffs2/open-xy/, turned on and off with its keys, saved
in settings.json with everything else in it kept, undone on Changes, written before a boot. The rules of the files
themselves: tests/native/open_xy_mods_test.cpp; the pages: tests/test_ui_mods.py. Needs clang++ and the private stock
1.2.1 images (skipped without them). No device access."""

import json
import re
import shutil
import unittest

import pytest
import test_sim_pack_import as I
from ui_preview import MODS, mod_package, mod_settings, mod_status

from xy_forever import host_write
from xy_forever import usb_proto as P
from xy_forever.package_records import document
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document, firmware_fields
from xyf_dev.host.xyf_host import KEYS

M1, M4, CLICK1, OPEN, FLIP = (KEYS[k] for k in ('m1', 'm4', 'click1', 'click2', 'click3'))
KIND, NEXT, BACK, ON, OFF = (KEYS[k] for k in ('knob1+', 'knob2+', 'knob2-', 'knob3+', 'knob3-'))
FOLDER = 'open-xy/modules'
# The list, by kind, then name: glass, bus, tide, paper, water, grit, quiet, clock, loose
STARTED = {'tide': 0, 'paper': 0, 'quiet': 10}


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class ModsPage(I.PackSetup):
    def seeded(self):
        name = self._testMethodName
        entry = self.root / 'xy-forever/firmware/opxy-121'
        image = (entry / 'os.ldr').read_bytes()
        if 'official' not in name:  # the startup firmware is an Open-XY
            record = dict(firmware_fields('Open-XY', '0.0.9', 'open-xy', image))
            if 'loader' in name:  # its record says whether it loads mods; an older one, or xyf dev's, doesn't
                record['loader'] = 'no' if 'without_the_loader' in name else 'yes'
            (entry / 'manifest.json').write_bytes(document(record))
        else:
            other = shutil.copytree(entry, entry.parent / 'oxy')
            (other / 'manifest.json').write_bytes(firmware_document('Open-XY', '0.0.9', 'open-xy', image))
        self.settings = self.root / 'open-xy/settings.json'
        if 'no_folder' in name:
            return
        (self.root / FOLDER).mkdir(parents=True)
        (self.root / 'open-xy/logs').mkdir()
        mods = MODS
        if 'many' in name:
            mods = [('Mod %03d' % i, 'm%03d' % i, 'synth') for i in range(121)]
            self.settings.write_bytes(mod_settings([m[1] for m in mods[:40]]))
            (self.root / 'open-xy/logs/status-gui.json').write_bytes(mod_status({m[1]: 0 for m in mods[:40]}))
        else:
            self.settings.write_bytes(mod_settings(STARTED, options={'heap': [1, 2.50]}, later=None))
        for title, mod, kind in mods:
            (self.root / FOLDER / (mod + '.xymod')).write_bytes(mod_package(title, mod, kind))
        if 'many' not in name and 'first_start' not in name:
            (self.root / 'open-xy/logs/status-audio.json').write_bytes(mod_status(STARTED))
        self.state = self.root / 'open-xy/state.json'
        self.state.write_bytes(b'{"mine":"open-xy"}')

    def shown(self):
        """The Mods page as last drawn: (mods, on, the selected one's ID, name, kind, on/off, problem, the line)."""
        found = re.fullmatch(
            r'(\d+) mods, (\d+) on, settings \d, ([a-z ]+ \d+)\|(.*)', (self.lines('] mods page: ') or [''])[-1]
        )
        self.listed = found and found[3]  # the kind chosen and how many it lists
        return found and (int(found[1]), int(found[2]), *found[4].split('|'))

    def page(self, *want):
        self.until(lambda: (self.shown() or ())[: len(want)] == want, want, 100)

    def open_mods(self):
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.press(*self.home_row('mods'))

    def on(self):
        return [k for k, v in json.loads(self.settings.read_bytes())['modules'].items() if v['enabled']]

    def saved(self, want):
        self.until(lambda: sorted(self.on()) == sorted(want), 'saved: %s' % want, 100)
        self.assertEqual(self.state.read_bytes(), b'{"mine":"open-xy"}')

    def put(self, path, data):
        """A computer's write, as the website's."""
        self.assertEqual(self.taken(lambda: host_write.write_stream(self.dev, path, data)[0]), ids.S_OK)

    def changes(self, want):
        self.until(lambda: (self.lines('] menu: changes ') or [''])[-1] == want, want, 100)

    def rows(self, want):
        self.until(lambda: (self.lines('] menu: rows ') or [''])[-1].startswith(want + ' |'), want, 100)

    def test_on_off_undo_and_the_save_before_a_boot(self):
        before = json.loads(self.settings.read_bytes())
        self.open_mods()
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
        self.press(NEXT, ON, OFF, *[NEXT] * 4, ON, *[NEXT] * 3, FLIP)  # bus on and off again, grit on, loose on
        self.page(9, 5, 'loose', 'Loose Ends', 'extension', 'on')
        self.assertEqual(sorted(self.on()), sorted(STARTED))  # not written while the knob still turns
        self.saved([*STARTED, 'grit', 'loose'])
        want = before | {'modules': before['modules'] | {'grit': {'enabled': True}, 'loose': {'enabled': True}}}
        self.assertEqual(json.loads(self.settings.read_bytes()), want)
        self.assertIn(b'2.5', self.settings.read_bytes())
        self.changes('Changes: 2: Grit Box=on; Loose Ends=on')
        self.assertTrue(self.lines('] menu: home row: ')[-1].startswith('Open-XY pending=0'))  # nothing for a boot plan
        # why one did not load, on its page
        self.press(BACK, BACK, OPEN)
        self.page(9, 5, 'quiet', 'Quiet Room', 'effect', 'on', "Open-XY can't load this kind of mod.")
        self.press(BACK, M1, M1)  # off (knob 2 there); leaving the page saves at once
        self.saved(['tide', 'paper', 'grit', 'loose'])
        self.changes('Changes: 3: Grit Box=on; Quiet Room=off; Loose Ends=on')
        # Changes: one press undoes a row, back to the last start
        self.press(*self.home_row('changes'), M4)
        self.changes('Changes: 2: Quiet Room=off; Loose Ends=on')
        self.press(M4)
        self.changes('Changes: 1: Loose Ends=on')
        self.saved(['tide', 'paper', 'loose', 'quiet'])
        # turned off, then m4 on home at once: written before the boot, which has no plan to run
        self.press(M1, *self.home_row('mods'), *[NEXT] * 8, OFF, M1, M4)
        self.os_runs()
        self.assertEqual(sorted(self.on()), sorted(STARTED))
        self.assertFalse(any(' plan_now=1 ' in line for line in self.log()))

    def test_a_host_change_meanwhile_is_kept_and_a_cut_leaves_a_whole_file(self):
        self.open_mods()
        self.page(9, 3)
        # a computer adds a mod and turns it on: the page reads again
        late = mod_package('Aaa Late', 'late', 'synth')
        self.put('/yaffs2/' + FOLDER + '/late.xymod', late)
        text = json.dumps(json.loads(self.settings.read_bytes()) | {'theirs': 1}).encode()
        self.put('/yaffs2/open-xy/settings.json', text)
        self.page(10, 3)
        self.assertEqual(self.shown()[2], 'glass')  # the selection stays on its mod
        self.press(ON)
        self.saved([*STARTED, 'glass'])
        self.assertEqual(json.loads(self.settings.read_bytes())['theirs'], 1)
        # the power goes at each step of the next save: the old file or the new one, whole
        ends = set()
        for step in range(1, 5):
            was = sorted(self.on())
            cuts = self.sim.status()['cuts']
            self.sim.set('cut_after', step)
            self.press(OFF if 'glass' in was else ON)
            self.until(lambda: self.sim.status()['cuts'] > cuts or sorted(self.on()) != was, 'the cut or the save', 100)
            self.sim.set('cut_after', 0)
            ends.add(sorted(self.on()) == was)
            self.power_play(startup_ready=True)
            self.open_mods()
            self.page(10, len(self.on()), 'late')
            self.press(NEXT)
            self.page(10, len(self.on()), 'glass')
        self.assertIn(True, ends)

    def test_mods_kept_off_say_so_until_the_record_goes(self):
        line = 'Mods are kept off: let them load on the website.'
        self.open_mods()
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
        starting = b'{"schema":"open-xy.starting","schema_version":1,"attempts":%d}'
        self.put('/yaffs2/open-xy/logs/starting.json', starting % 2)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', line)
        self.press(ON)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', line)
        self.saved([*STARTED, 'glass'])  # switches still work
        self.changes('Changes: 1: Glass Bell=on, kept off')
        self.put('/yaffs2/open-xy/logs/starting.json', starting % 1)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', '', '')
        self.changes('Changes: 1: Glass Bell=on')
        gui = '/yaffs2/open-xy/logs/starting-gui.json'  # the other processor's
        self.put(gui, starting % 2)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', line)
        self.assertEqual(self.taken(lambda: self.dev.change(P.DELETE_FILE, gui)[0]), ids.S_OK)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', '', '')
        crash = b'{"schema":"open-xy.crash","schema_version":1,"unattributed_in_a_row":2}'
        self.put('/yaffs2/open-xy/crash.json', crash)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', line)
        self.assertEqual((self.root / 'open-xy/crash.json').read_bytes(), crash)
        # as the website lets them load: the records deleted
        self.assertEqual(self.taken(lambda: self.dev.change(P.DELETE_FILE, '/yaffs2/open-xy/crash.json')[0]), ids.S_OK)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', '', '')
        # "on only" keeps a mod turned off there, and takes one a computer turns on
        self.press(KIND, OFF)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off')
        self.assertEqual(self.listed, 'on only 4')
        self.saved(STARTED)
        self.put('/yaffs2/open-xy/settings.json', mod_settings([*STARTED, 'clock']))
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'off')
        self.assertEqual(self.listed, 'on only 5')

    def test_before_the_first_start_only_the_menus_turns_are_changes(self):
        self.open_mods()
        self.page(9, 3, 'glass')
        self.changes('No changes:')
        self.press(ON, *[NEXT] * 3, OFF)
        self.page(9, 3, 'paper', 'Paper Drum', 'drum', 'off')
        self.saved(['glass', 'tide', 'quiet'])
        self.changes('Changes: 2: Glass Bell=on; Paper Drum=off')
        # a computer adds a mod and turns it on: no change of the menu's, which stay
        self.put('/yaffs2/' + FOLDER + '/late.xymod', mod_package('Aaa Late', 'late', 'synth'))
        text = json.loads(self.settings.read_bytes())
        text['modules']['late'] = {'enabled': True}
        self.put('/yaffs2/open-xy/settings.json', json.dumps(text).encode())
        self.page(10, 4, 'paper')
        self.changes('Changes: 2: Glass Bell=on; Paper Drum=off')
        self.press(M1, *self.home_row('changes'), M4, M4)
        self.changes('No changes:')
        self.saved([*STARTED, 'late'])

    def test_newer_and_damaged_settings(self):
        newer = mod_settings(['tide'], version=2)
        self.put('/yaffs2/open-xy/settings.json', newer)
        self.open_mods()
        self.page(9, 1)
        self.press(ON)
        self.page(9, 1, 'glass', 'Glass Bell', 'synth', 'off', '', "Open-XY's settings are from a newer version.")
        self.sim.advance(3000)
        self.assertEqual(self.settings.read_bytes(), newer)
        self.changes('No changes:')
        self.put('/yaffs2/open-xy/settings.json', b'{"schema":')
        self.page(9, 0)
        self.press(ON)
        self.until(lambda: self.settings.read_bytes() != b'{"schema":', 'the save', 100)
        self.saved(['glass'])  # started afresh

    def test_settings_lost_in_an_interrupted_send_go_on_from_their_copy(self):
        """Open-XY's own site keeps settings.previous.json while it replaces settings.json."""
        copy = self.root / 'open-xy/settings.previous.json'
        whole = self.settings.read_bytes()
        self.open_mods()
        self.page(9, 3)
        self.put('/yaffs2/open-xy/settings.previous.json', whole)
        for left in (None, b'{"schema":'):
            if left is None:
                self.assertEqual(
                    self.taken(lambda: self.dev.change(P.DELETE_FILE, '/yaffs2/open-xy/settings.json')[0]), 0
                )
            else:
                self.put('/yaffs2/open-xy/settings.json', left)
            self.sim.advance(3000)
            self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
            self.press(ON)
            self.until(lambda: self.settings.exists() and self.settings.read_bytes() != left, 'the save', 100)
            self.saved([*STARTED, 'glass'])
            self.assertEqual(json.loads(self.settings.read_bytes())['options'], {'heap': [1, 2.5]})
            self.assertEqual(copy.read_bytes(), whole)  # the menu deletes nothing; beside a whole file it says nothing
            self.sim.advance(3000)
            self.page(9, 4, 'glass')
            self.press(OFF)
            self.saved(STARTED)

    def test_a_build_without_the_loader_has_no_mods_row(self):
        self.until(lambda: self.lines('] mods: 9 read'), 'the mods read', 100)
        self.rows('firmware content settings')
        self.changes('No changes:')

    def test_no_folder_and_a_build_that_does_not_say(self):
        self.until(lambda: self.lines('] mods: 0 read'), 'the mods read', 100)
        self.rows('firmware content settings')
        self.put('/yaffs2/' + FOLDER + '/late.xymod', mod_package('Aaa Late', 'late', 'synth'))  # a mod: it may load it
        self.rows('firmware content mods settings')

    def test_no_folder_with_the_loader(self):
        self.open_mods()
        self.page(0, 0)
        self.press(ON, CLICK1, M1)
        self.sim.advance(3000)
        self.assertFalse((self.root / 'open-xy').exists())

    def test_the_row_is_there_only_for_an_official_and_an_open_xy_in_turn(self):
        """Home's mods row while the startup firmware is an Open-XY: gone at once when knob 2 or a computer picks an official
        one, with the changes it had; an open Mods page goes on working and saves. The mods' files never change."""
        files = {p.name: p.read_bytes() for p in (self.root / FOLDER).iterdir()}
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.rows('firmware content settings')
        self.pick_on_home('opxy-121-stock', 'knob2+')  # official too
        self.rows('firmware content changes settings')
        self.pick_on_home('oxy', 'knob2+')
        self.rows('firmware content mods changes settings')  # changes: the firmware
        self.press(*self.home_row('mods'), ON)
        self.page(9, 4, 'glass')
        self.saved([*STARTED, 'glass'])
        self.assertEqual(self.taken(lambda: self.dev.set_startup('opxy-121')), ids.S_OK)  # a computer, the page open
        self.rows('firmware content settings')
        self.changes('No changes:')
        self.press(NEXT, ON)
        self.page(9, 5, 'bus')
        self.press(M1)
        self.saved([*STARTED, 'glass', 'bus'])
        self.press(CLICK1)  # home selects the row before the one gone
        self.until(lambda: self.lines('] menu: screen ')[-1].startswith('5 '), 'Content', 100)
        self.press(M1)
        self.assertEqual(self.taken(lambda: self.dev.set_startup('oxy')), ids.S_OK)
        self.rows('firmware content mods changes settings')
        self.assertEqual({p.name: p.read_bytes() for p in (self.root / FOLDER).iterdir()}, files)

    def test_many_mods(self):
        """121 files: read in the background, no pass long; every row reached."""
        self.open_mods()
        self.page(121, 40, 'm000')
        self.press(*[NEXT] * 120, ON)
        self.page(121, 41, 'm120', 'Mod 120', 'synth', 'on')
        self.saved(['m%03d' % i for i in [*range(40), 120]])
