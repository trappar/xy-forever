"""The menu's Mods page in the simulator: Open-XY's mods read from /yaffs2/open-xy/, switched with its keys: a wish kept in
config.json, listed and undone on Review, and made in settings.json (everything else in it kept) by the boot plan, m4's or
SHIFT + m4's. The rules of the files themselves: tests/native/open_xy_mods_test.cpp; the pages: tests/test_ui_mods.py. Needs clang++ and the private stock
1.2.1 images (skipped without them). No device access."""

import contextlib
import hashlib
import json
import os
import re
import shutil
import struct
import unittest

import pytest
import test_sim_pack_import as I
from sim_base import relabel_firmware
from ui_preview import MODS, mod_package, mod_settings, mod_status

from xy_forever import device_jobs as jobs
from xy_forever import host_write, open_xy_mods
from xy_forever import usb_proto as P
from xy_forever.usb_proto import ids
from xyf_dev.host.xyf_host import KEYS

SHIFT, M1, M2, M3, M4, CLICK1, FLIP = (KEYS[k] for k in ('shift', 'm1', 'm2', 'm3', 'm4', 'click1', 'click2'))
KIND, NEXT, BACK = (KEYS[k] for k in ('knob1+', 'knob2+', 'knob2-'))
FOLDER = 'open-xy/modules'
# The list, by name: glass, grit, loose, bus, paper, quiet, clock, tide, water
TO_TIDE = [NEXT] * 7  # from glass
STARTED = {'tide': 0, 'paper': 0, 'quiet': 10}


def many_id(i):
    """As long as an ID gets: a few switches fill config.json."""
    return 'an_extension_%05d' % i


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class ModsPage(I.PackSetup):
    def seeded(self):
        name = self._testMethodName
        entry = self.root / 'xy-forever/firmware/opxy-121'
        loader = None
        if 'official' in name:  # keep the official startup firmware and add an Open-XY beside it
            entry = shutil.copytree(entry, entry.parent / 'oxy')
        elif 'loader' in name:  # an older record doesn't say whether it loads mods
            loader = 'no' if 'without_the_loader' in name else 'yes'
        relabel_firmware(entry, 'Open-XY', '0.0.9', 'open-xy', loader=loader)
        self.settings = self.root / 'open-xy/settings.json'
        if 'no_folder' in name:
            return
        (self.root / FOLDER).mkdir(parents=True)
        (self.root / 'open-xy/logs').mkdir()
        mods = MODS
        if 'many' in name:
            mods = [('Mod %04d' % i, many_id(i), 'extension') for i in range(2000 if '2000' in name else 121)]
            on = [m[1] for m in mods[:10]]
            self.settings.write_bytes(mod_settings(on))
            for processor in ('audio', 'gui'):
                (self.root / ('open-xy/logs/status-%s.json' % processor)).write_bytes(
                    mod_status(dict.fromkeys(on, 0), open_xy_mods.UNLIMITED)
                )
        else:
            self.settings.write_bytes(mod_settings(STARTED, options={'heap': [1, 2.50]}, later=None))
        for title, mod, kind in mods:
            told = 'About %s.' % title if 'description' in name and mod != 'loose' else None
            (self.root / FOLDER / (mod + '.xymod')).write_bytes(mod_package(title, mod, kind, about=told))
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

    def lists(self, want):
        self.until(lambda: self.shown() and self.listed == want, want, 100)

    def open_mods(self):
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.press(*self.home_row('mods'))

    def waits(self, *want):
        """The switches kept in config.json (none: no such field), settings.json untouched. A mod to be deleted: !ID, and
        its switch when it was turned before that."""

        def kept():
            path = self.root / 'xy-forever/config.json'
            desired = json.loads(path.read_bytes())['desired'] if path.exists() else {}
            switches = ','.join(desired.get('mod_switches', [])).split(',') if 'mod_switches' in desired else []
            out = []
            for switch in switches:
                if mark := re.fullmatch(r'!([0-7])[0-9a-f]{8}(.*)', switch):  # (open_xy_mods.hpp switches)
                    on, was = bool(int(mark[1]) & 4), bool(int(mark[1]) & 1)
                    out += ['!' + mark[2]] + (['-+'[on] + mark[2]] if on != was else [])
                else:
                    out.append(switch)
            return sorted(out)

        self.until(lambda: kept() == sorted(want), 'waiting: %s' % (want,), 100)

    def apply(self):
        """SHIFT + m4 on Home, until the menu is back with nothing left to do."""
        self.until(lambda: (self.lines('] menu: changes ') or ['No'])[-1][:2] != 'No', 'a change', 100)  # offered then
        ended = len(self.lines('menu: plan ended, the menu stays'))
        self.key(SHIFT, 1)
        self.press(M4)
        self.key(SHIFT, 0)
        self.until(lambda: len(self.lines('menu: plan ended, the menu stays')) > ended, 'the plan')
        self.changes('No changes:')
        self.sim.settle()

    def plain(self):
        """A power-on by itself, until the OS runs."""
        self.sim.control('power plain')
        self.os_runs()

    def on(self):
        return [k for k, v in json.loads(self.settings.read_bytes())['modules'].items() if v['enabled']]

    def saved_packs(self):
        return I.PackSetup.saved(self)

    def mods_saved(self, want):
        self.until(lambda: sorted(self.on()) == sorted(want), 'saved: %s' % want, 100)
        self.assertEqual(self.state.read_bytes(), b'{"mine":"open-xy"}')

    def put(self, path, data):
        """A computer's write, as the website's."""
        self.assertEqual(self.taken(lambda: host_write.write_stream(self.dev, path, data)[0]), ids.S_OK)

    def changes(self, want):
        self.until(lambda: (self.lines('] menu: changes ') or [''])[-1] == want, want, 100)

    def rows(self, want):
        self.until(lambda: (self.lines('] menu: rows ') or [''])[-1].startswith(want + ' |'), want, 100)

    def test_a_switch_waits_and_undone_leaves_the_file_as_it_was(self):
        before = self.settings.read_bytes()
        self.open_mods()
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
        self.press(NEXT, FLIP, NEXT, FLIP, NEXT, FLIP, FLIP, BACK)  # grit on, loose on, bus on and off again
        self.page(9, 5, 'loose', 'Loose Ends', 'extension', 'on')
        self.changes('Changes: 2: Grit Box=on; Loose Ends=on')
        self.waits('+grit', '+loose')
        self.until(lambda: self.lines('] menu: home row: ')[-1].startswith('Open-XY pending=1'), 'a boot plan', 100)
        # why one did not load, on its page
        self.press(*[NEXT] * 3)
        self.page(9, 5, 'quiet', 'Quiet Room', 'effect', 'on', "Open-XY can't load this kind of mod.")
        self.press(M3, M1)  # off
        self.changes('Changes: 3: Grit Box=on; Loose Ends=on; Quiet Room=off')
        self.waits('+grit', '-quiet', '+loose')
        # Review: m2 undoes a row; turned back on the page, one goes too
        self.press(M1, M2)
        self.changes('Changes: 2: Loose Ends=on; Quiet Room=off')
        self.press(M2)
        self.changes('Changes: 1: Quiet Room=off')
        self.press(M1, *self.home_row('mods'), *[NEXT] * 5, FLIP)
        self.changes('No changes:')
        self.waits()
        self.assertEqual(self.settings.read_bytes(), before)
        self.press(M1, M4)  # and a boot has nothing to do
        self.os_runs()
        self.assertEqual(self.settings.read_bytes(), before)
        self.assertFalse(any(' plan_now=1 ' in line for line in self.log()))

    def about(self, want):
        """The selected mod's description as the page has it: "ID: text", "-" for none."""
        self.until(lambda: (self.lines('] mods about: ') or [''])[-1] == want, want, 100)

    def test_the_description_comes_once_the_selection_rests(self):
        self.open_mods()
        self.about('glass: About Glass Bell.')
        self.press(NEXT)
        self.about('grit: About Grit Box.')
        self.press(NEXT)  # one without a description
        self.page(9, 3, 'loose')
        self.sim.settle()
        self.about('loose: -')
        seen = len(self.lines('] mods about: '))
        self.press(*[NEXT] * 3)
        self.about('quiet: About Quiet Room.')
        for line in self.lines('] mods about: ')[seen:]:  # never another mod's
            mod, text = line.split(': ', 1)
            title = next(title for title, id, _ in MODS if id == mod)
            self.assertIn(text, ('-', 'About %s.' % title))
        # replaced while it shows: the new file's; then one that says too much, and one that is cut
        path = '/yaffs2/' + FOLDER + '/quiet.xymod'
        self.put(path, mod_package('Quiet Room', 'quiet', 'effect', about='Another text.'))
        self.about('quiet: Another text.')
        far = mod_package('Quiet Room', 'quiet', 'effect', about='x' * 9000)  # (its manifest is past the first piece)
        self.put(path, far)
        self.about('quiet: ' + 'x' * 255)
        self.put(path, far[:5000])
        self.about('quiet: -')
        self.page(9, 3, 'quiet', 'quiet', '', 'on', 'The file is damaged.')

    def test_shift_m4_switches_them_and_stays(self):
        before = json.loads(self.settings.read_bytes())
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(FLIP, *[NEXT] * 4, FLIP)
        self.page(9, 3, 'paper', 'Paper Drum', 'drum', 'off')
        self.press(M1)
        self.apply()
        self.mods_saved(['glass', 'tide', 'quiet'])
        self.waits()
        modules = before['modules'] | {'glass': {'enabled': True}}
        modules['paper'] = modules['paper'] | {'enabled': False}
        self.assertEqual(json.loads(self.settings.read_bytes()), before | {'modules': modules})
        self.assertIn(b'2.5', self.settings.read_bytes())
        shown = [line.split(' title=')[1].split(' ', 2)[:2] for line in self.log() if ' title=Switching ' in line]
        self.assertEqual(shown[:1], [['Switching', 'mods']])  # the progress screen
        plans = len(self.lines('progress: job='))
        self.key(M4, 1)  # nothing is left for the boot
        self.os_runs()
        self.assertEqual(len(self.lines('progress: job=')), plans)

    def test_a_boot_switches_them_with_a_pack_in_one_plan(self):
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(FLIP, M1)
        self.changes('Changes: 2: test.tfw=on; Glass Bell=on')
        self.assertEqual(
            self.boot(), [(1, 3, 'Importing a sound pack'), (2, 3, 'Switching mods'), (3, 3, 'Saving settings')]
        )
        self.mods_saved([*STARTED, 'glass'])
        self.waits()
        self.assertEqual(self.saved_packs(), ('fixture', None))
        self.assertTrue(self.live.exists())

    def test_m4_right_after_the_knob_takes_it_along(self):
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(FLIP, M1, M4)
        self.os_runs()
        self.assertEqual(sorted(self.on()), sorted([*STARTED, 'glass']))

    def test_a_switch_and_a_delete_outlast_the_power_and_the_next_start_makes_them(self):
        before = self.settings.read_bytes()
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(FLIP, *TO_TIDE, M2)
        self.waits('+glass', '!tide')
        self.power_play(startup_ready=True)
        self.changes('Changes: 2: Glass Bell=on; Tide Organ=delete')
        self.assertIn('tide', self.files())
        self.open_mods()
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'on')
        self.assertEqual(self.settings.read_bytes(), before)
        self.plain()
        self.assertNotIn('tide', self.files())
        self.assertEqual(sorted(self.on()), ['glass', 'paper', 'quiet'])
        self.waits()
        plans = len(self.lines('menu: power-on converge: doubt '))
        self.plain()  # and the one after has nothing to do
        self.assertEqual(len(self.lines('menu: power-on converge: doubt ')), plans)

    def test_a_boot_once_makes_them_too(self):
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(FLIP)
        self.waits('+glass')
        self.assertEqual(self.taken(lambda: jobs.converge(self.dev, 2, 'opxy-121')[0]), ids.S_OK)
        self.os_runs()
        self.assertEqual(sorted(self.on()), sorted([*STARTED, 'glass']))
        self.waits()

    def test_a_cut_while_applying_leaves_a_whole_file_and_the_next_start_goes_on(self):
        self.open_mods()
        ends = set()
        for step in range(1, 6):  # (the cuts after these: as while deleting, below)
            self.page(9, len(self.on()), 'glass')
            was = sorted(self.on())
            turned = sorted({*was} ^ {'glass'})
            self.press(FLIP)
            self.waits('-glass' if 'glass' in was else '+glass')
            self.press(M1)
            self.sim.settle()
            cuts = self.sim.status()['cuts']
            ended = lambda: len(self.lines('menu: plan ended, the menu stays'))
            before = ended()
            self.sim.set('cut_after', step)
            self.key(SHIFT, 1)
            try:
                self.press(M4)
                self.key(SHIFT, 0)
            except OSError as error:
                # An early cut can close the simulator's USB socket before a key reply (reset or EOF).
                closed = isinstance(error, ConnectionError) or str(error).startswith(
                    'the simulator closed the connection'
                )
                if not closed or self.sim.status()['cuts'] != cuts + 1:
                    raise
            self.until(lambda: self.sim.status()['cuts'] > cuts or ended() > before, 'the cut or the end', 100)
            cut = self.sim.status()['cuts'] > cuts
            self.sim.set('cut_after', 0)
            now = sorted(self.on()) if self.settings.exists() else was
            self.assertIn(now, (was, turned))
            ends.add((cut, now == turned))
            self.plain()
            self.assertEqual(sorted(self.on()), turned)
            self.waits()
            self.power_play(startup_ready=True)
            self.open_mods()
        self.assertGreaterEqual(ends, {(True, False), (True, True)})  # before the write, and between it and the record

    def files(self):
        return {path.stem: path.read_bytes() for path in (self.root / FOLDER).iterdir()}

    def put_read(self, path, data):
        """put, then until the menu has read the mods again."""
        read = len(self.lines('] mods: '))
        self.put(path, data)
        self.until(lambda: len(self.lines('] mods: ')) > read, 'the mods read again', 100)

    def test_m2_deletes_a_mod_at_the_next_boot(self):
        """On, off, with a switch that waits, damaged: each file goes, its mod off, everything else byte for byte."""
        path = self.root / FOLDER / 'glass.xymod'
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.put_read('/yaffs2/' + FOLDER + '/glass.xymod', path.read_bytes()[:-4])
        before = mod_settings(STARTED, options={'tide': {'a': 1.5}}, later=None)
        self.put_read('/yaffs2/open-xy/settings.json', before)
        files = self.files()
        self.open_mods()
        self.press(*[NEXT] * 8)  # (a damaged file is the last)
        self.page(9, 3, 'glass', 'glass', '', 'off', 'The file is damaged.')
        self.press(M2, BACK, BACK, M2)
        self.page(9, 2, 'tide', 'Tide Organ', 'synth', 'delete', '')
        self.press(*[BACK] * 3, FLIP, M2, *[NEXT] * 4, FLIP, M2, M2)  # paper: off, then marked; water: on, marked, kept
        self.page(9, 2, 'water', 'Under Water', 'sampler', 'on')
        self.changes('Changes: 4: Paper Drum=delete; Tide Organ=delete; Under Water=on; glass=delete')
        self.waits('!glass', '!tide', '-paper', '!paper', '+water')
        self.assertEqual((self.settings.read_bytes(), self.files()), (before, files))
        self.press(M1)
        self.apply()
        self.waits()
        for gone in ('glass', 'tide', 'paper'):
            del files[gone]
        self.assertEqual(self.files(), files)
        want = json.loads(before)
        want['modules'] |= {'tide': {'enabled': False}, 'paper': {'enabled': False}, 'water': {'enabled': True}}
        self.assertEqual(json.loads(self.settings.read_bytes()), want)
        self.assertIn(b'"options": {"tide": {"a": 1.5}}', self.settings.read_bytes())
        self.assertEqual(self.state.read_bytes(), b'{"mine":"open-xy"}')
        self.press(*self.home_row('mods'))
        self.page(6, 2)
        # added again: a mod like any other, off until it is turned on
        self.put('/yaffs2/' + FOLDER + '/tide.xymod', mod_package('Tide Organ', 'tide', 'synth'))
        self.page(7, 2)
        self.waits()

    def test_deleting_a_mod_that_is_off_leaves_the_settings_alone(self):
        before = self.settings.read_bytes()
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(M2, M1, M4)  # by the boot, at once
        self.os_runs()
        self.assertEqual((self.settings.read_bytes(), len(self.files())), (before, 8))
        self.assertNotIn('glass', self.files())
        shown = [line.split(' title=')[1].split(' ', 2)[:2] for line in self.log() if ' title=Deleting ' in line]
        self.assertEqual(shown[:1], [['Deleting', 'mods']])

    def test_a_delete_is_undone_on_its_page_and_on_review(self):
        before, files = self.settings.read_bytes(), self.files()
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(M2, M2)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off')
        self.press(FLIP, M2, *TO_TIDE, M2, M1)
        self.changes('Changes: 2: Glass Bell=delete; Tide Organ=delete')
        self.waits('+glass', '!glass', '!tide')
        self.press(M1, M2)  # the mark alone: its switch waits as before
        self.changes('Changes: 2: Glass Bell=on; Tide Organ=delete')
        self.waits('+glass', '!tide')
        self.press(M1, *self.home_row('mods'), *[BACK] * 7, M2, M1, M1, M3)  # undo all: nothing waits
        self.changes('No changes:')
        self.waits()
        self.assertEqual((self.settings.read_bytes(), self.files()), (before, files))
        # Review stays, empty: m1 leaves it. So it does once m2 undoes the last one
        for undo in (None, M2):
            if undo:
                self.press(*self.home_row('mods'), M2, M1)
                self.changes('Changes: 1: Glass Bell=delete')
                self.press(M1, undo)
                self.changes('No changes:')
            pages = len(self.lines('] menu: screen '))
            self.press(M1)
            self.until(lambda n=pages: self.lines('] menu: screen ')[n:], 'a page left', 100)
            self.assertEqual([line.split()[0] for line in self.lines('] menu: screen ')[pages:]], ['0'])

    def mark_tide(self):
        """m2 on tide, the menu's home again."""
        self.press(*self.home_row('mods'), *[NEXT] * 8, BACK, M2, M1)
        self.waits('!tide')

    def plan_failed(self):
        """SHIFT + m4 on Home, until the plan has ended with a reason. The reason."""
        ended = len(self.lines('menu: save failed'))
        self.key(SHIFT, 1)
        self.press(M4)
        self.key(SHIFT, 0)
        self.until(lambda: len(self.lines('menu: save failed')) > ended, 'the plan failed', 100)
        return self.lines('menu: save failed')[-1]

    def test_an_xyf_that_knows_no_mark_keeps_a_mod_it_adds_again(self):
        """xyf 0.7.1: once settings.json has a mod on, it sends +ID for each -ID in config.get, nothing else."""
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.press(*self.home_row('mods'), FLIP, M2, *TO_TIDE, M2)  # glass: off, turned on, then marked; tide: on
        self.waits('+glass', '!glass', '!tide')
        there = self.waiting().split(',')
        self.assertEqual(sorted(there), ['!+glass', '!+tide', '-glass', '-tide'])
        for mod in ('glass', 'tide'):
            settings = open_xy_mods.merge_settings(self.settings.read_bytes(), [mod])
            if settings != self.settings.read_bytes():
                self.put_read('/yaffs2/open-xy/settings.json', settings)
            again = ['+' + mod for switch in there if switch == '-' + mod]
            self.assertEqual(self.switch(','.join(again))[0], ids.S_OK)
        self.waits()
        self.plain()
        self.assertEqual((sorted(self.on()), len(self.files())), (['glass', 'paper', 'quiet', 'tide'], 9))

    def test_a_file_that_cannot_be_deleted_stops_no_start(self):
        """The mod is off, the others marked go, the mark stays for the next start, and the menu says so."""
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.sim.settle()
        self.mark_tide()
        self.sim.settle()
        folder = self.root / FOLDER
        folder.chmod(0o555)
        try:
            self.plain()
            self.assertEqual((sorted(self.on()), len(self.files())), (['paper', 'quiet'], 9))
            self.waits('!tide')
            self.power_play(startup_ready=True)
            line = "Can't delete a mod: undo it on Review."
            self.until(lambda: self.lines('] menu: line: ' + line), line, 100)
            self.changes('Changes: 1: Tide Organ=delete')
            self.sim.settle()
            self.assertIn(line, self.plan_failed())
            self.waits('!tide')
        finally:
            folder.chmod(0o755)
        self.sim.settle()
        self.plain()
        self.assertEqual((sorted(self.on()), len(self.files())), (['paper', 'quiet'], 8))
        self.waits()

    def test_a_delete_undone_after_its_plan_failed_leaves_the_mod_as_it_was(self):
        before = json.loads(self.settings.read_bytes())
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        folder = self.root / FOLDER
        for restart in (False, True):
            self.sim.settle()
            self.mark_tide()
            self.sim.settle()
            folder.chmod(0o555)
            try:
                self.plan_failed()
            finally:
                folder.chmod(0o755)
            self.assertNotIn('tide', self.on())
            self.sim.settle()
            if restart:
                self.power_play(startup_ready=True)
            self.changes('Changes: 1: Tide Organ=delete')
            self.press(M1, M3)  # undo all
            self.waits('+tide')
            self.press(M1)
            self.sim.settle()
            self.apply()
            self.assertEqual(json.loads(self.settings.read_bytes()), before)
            self.assertIn('tide', self.files())
            self.waits()

    def test_a_delete_undone_after_a_cut_leaves_the_mod_as_it_was(self):
        """Cut between settings.json and the file, which the next start can't delete either: the mark, taken away, leaves
        a mod that was on on, and one that was turned off before off. saved: config.json had the mark before the plan."""
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        folder = self.root / FOLDER
        for keys, saved, step, want in (
            ((M2,), False, 13, ['+tide']),
            ((M2,), True, 5, ['+tide']),
            ((FLIP, M2), True, 5, []),
        ):
            with self.subTest(keys=keys, saved=saved, step=step):
                self.sim.settle()
                self.press(*self.home_row('mods'), *[NEXT] * 8, BACK, *keys, M1)
                self.changes('Changes: 1: Tide Organ=delete')
                if saved:
                    self.waits('!tide', *(['-tide'] if len(keys) > 1 else []))
                    self.sim.settle()
                cuts = self.sim.status()['cuts']
                folder.chmod(0o555)
                self.sim.set('cut_after', step)
                self.key(SHIFT, 1)
                with contextlib.suppress(OSError):
                    self.press(M4)
                    self.key(SHIFT, 0)
                self.until(lambda n=cuts: self.sim.status()['cuts'] > n, 'the cut', 100)
                self.sim.set('cut_after', 0)
                self.power_play(startup_ready=True)
                self.changes('Changes: 1: Tide Organ=delete')
                self.sim.settle()
                folder.chmod(0o755)
                self.assertEqual(sorted(self.on()), ['paper', 'quiet'])
                self.press(M1, M2)
                self.waits(*want)
                self.sim.control('power off')
                self.settings.write_bytes(mod_settings(STARTED))
                self.power_play(startup_ready=True)
                self.changes('No changes:')

    def test_a_mod_kept_after_a_plan_that_ended_early_can_be_marked_again(self):
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.sim.settle()
        self.mark_tide()
        self.sim.settle()
        self.save('enable', 'test.tfw', ('test.tfw', None))
        (self.inbox / 'test.tfw').write_bytes(self.data[:-4000])
        self.plan_failed()  # before its mods step
        self.sim.settle()
        self.press(*self.home_row('mods'), *[NEXT] * 8, BACK, M2)
        self.waits()
        self.press(M2)
        self.waits('!tide')

    def test_a_file_put_in_its_place_is_not_deleted(self):
        """While the menu runs, and between two starts: the same mod again, with the same header and size."""
        path = '/yaffs2/' + FOLDER + '/tide.xymod'
        damaged = bytearray(mod_package('Tide Organ', 'tide', 'synth', size=6000))
        whole = bytes(damaged)
        damaged[-1] ^= 1
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.put_read(path, bytes(damaged))
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(*TO_TIDE, M2)
        self.waits('!tide')
        self.sim.settle()
        self.put_read(path, whole)
        self.changes('No changes:')
        self.waits()
        self.press(M2)
        self.waits('!tide')
        self.sim.settle()
        self.sim.control('power off')
        fresh = self.root / FOLDER / 'new'
        fresh.write_bytes(whole)
        fresh.rename(self.root / FOLDER / 'tide.xymod')
        before = self.settings.read_bytes()
        self.plain()
        self.assertEqual(self.files()['tide'], whole)
        self.assertEqual(self.settings.read_bytes(), before)
        self.waits()

    def test_a_cut_while_deleting_is_finished_by_the_next_start(self):
        """At each write of the plan. The mod is off before its file goes, and never a file without its mark."""
        ends = set()
        config, tide = self.root / 'xy-forever/config.json', self.root / FOLDER / 'tide.xymod'
        kept = self.root.with_name('kept')  # the very file: its mark is for no other
        os.link(tide, kept)
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(*TO_TIDE, M2, M1)
        self.waits('!tide')
        self.sim.settle()
        marked = config.read_bytes()
        for step in range(1, 12):
            cuts, ended = self.sim.status()['cuts'], len(self.lines('menu: plan ended, the menu stays'))
            self.sim.set('cut_after', step)
            self.key(SHIFT, 1)
            try:
                self.press(M4)
                self.key(SHIFT, 0)
            except OSError:
                self.assertEqual(self.sim.status()['cuts'], cuts + 1)
            done = lambda: len(self.lines('menu: plan ended, the menu stays')) > ended
            self.until(lambda: self.sim.status()['cuts'] > cuts or done(), 'the cut or the end', 100)
            cut = self.sim.status()['cuts'] > cuts
            self.sim.set('cut_after', 0)
            on = 'tide' in self.on() if self.settings.exists() else None
            there = 'tide' in self.files()
            self.assertFalse(on and not there)
            ends.add((cut, on, there))
            self.plain()
            self.assertNotIn('tide', self.files())
            self.assertEqual((sorted(self.on()), len(self.files())), (['paper', 'quiet'], 8))
            self.assertEqual(self.state.read_bytes(), b'{"mine":"open-xy"}')
            self.waits()
            if not cut or step == 11:
                break
            self.sim.control('power off')
            os.link(kept, tide)
            self.settings.write_bytes(mod_settings(STARTED))
            config.write_bytes(marked)
            self.power_play(startup_ready=True)
            self.changes('Changes: 1: Tide Organ=delete')
            self.sim.settle()
        # before the settings, between them and the file, between it and the record, and none
        self.assertGreaterEqual(ends, {(True, True, True), (True, False, True), (True, False, False)})

    def test_all_on_and_off(self):
        before = self.settings.read_bytes()
        self.open_mods()
        self.page(9, 3, 'glass')
        self.key(SHIFT, 1)
        self.press(M3)
        self.page(9, 9)
        others = ['glass', 'bus', 'water', 'grit', 'clock', 'loose']
        self.waits(*('+' + mod for mod in others))
        self.press(M3)
        self.page(9, 0)
        self.waits(*('-' + mod for mod in STARTED))
        self.press(M3)
        self.key(SHIFT, 0)
        self.assertEqual(self.settings.read_bytes(), before)
        self.press(M1)
        self.apply()
        self.mods_saved([*STARTED, *others])

    def switch(self, switches, packs=''):
        """config.set's switches, as the website's: its status and reason."""
        body = struct.pack('<II', 2, 0) + b'\0' + switches.encode() + b'\0' + packs.encode() + b'\0'
        body += hashlib.sha256(body).digest()
        answers = []
        self.taken(lambda: answers.append(self.dev.call(ids.CONFIG_SET, body)) or answers[-1][0])
        return answers[-1][0], answers[-1][1][4:].decode()

    def waiting(self):
        """config.get's switches."""
        body = self.dev.call(ids.CONFIG_GET, struct.pack('<I', 2))[1]
        return body[20:].split(b'\0')[2].decode()

    def test_a_computers_switch_meets_the_menus(self):
        """Through config.set, as the website's: over the menu's wish for that mod, the others and the packs stay. Straight
        in settings.json, as an older website's or xyf dev's: the wish for the same is gone, any other stays."""
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.open_mods()
        self.page(9, 3, 'glass')
        self.press(FLIP, *[NEXT] * 3, FLIP)
        self.waits('+glass', '+bus')
        self.assertEqual(self.waiting(), '+glass,+bus')
        self.assertEqual(self.switch('-glass,-tide,+gone'), (ids.S_OK, ''))
        self.page(9, 3, 'bus', 'Night Bus', 'synth', 'on')
        self.changes('Changes: 3: test.tfw=on; Night Bus=on; Tide Organ=off')
        self.waits('+bus', '-tide')
        self.assertEqual(self.waiting(), '-tide,+bus')
        self.assertEqual(self.saved_packs(), ('test.tfw', None))
        self.assertEqual(self.switch('+bus', 'packs=\n')[0], ids.S_BAD_REQUEST)
        self.put('/yaffs2/open-xy/settings.json', mod_settings([*STARTED, 'bus', 'clock'], theirs=1))
        self.page(9, 4, 'bus')
        self.waits('-tide')
        self.press(M1)
        self.changes('Changes: 2: fixture=on; Tide Organ=off')
        self.sim.settle()
        self.apply()
        self.mods_saved(['paper', 'quiet', 'bus', 'clock'])
        self.assertEqual(json.loads(self.settings.read_bytes())['theirs'], 1)
        # turned off in the menu, then added by a computer, which turns it on: it stays on
        self.assertEqual(self.switch('-bus')[0], ids.S_OK)
        self.waits('-bus')
        self.assertEqual(open_xy_mods.enable(self.dev, {'bus': b''}, {}, ''), (True, 'mods turned on: 1'))
        self.waits()
        # to be deleted in the menu: said without the file's print; added or switched by a computer, it stays
        self.press(*self.home_row('mods'), *[NEXT] * 3)
        self.page(9, 4, 'bus')
        self.press(M2)
        self.waits('!bus')
        self.assertEqual(self.waiting(), '-bus,!+bus')
        self.assertEqual(self.switch('+bus')[0], ids.S_OK)
        self.waits()
        # its mod deleted: the wish goes
        self.assertEqual(self.switch('+water')[0], ids.S_OK)
        self.waits('+water')
        self.assertEqual(self.taken(lambda: self.dev.change(P.DELETE_FILE, '/yaffs2/' + FOLDER + '/water.xymod')[0]), 0)
        self.waits()

    def test_a_host_change_meanwhile_is_kept(self):
        self.open_mods()
        self.page(9, 3)
        # a computer adds a mod and turns it on: the page reads again
        late = mod_package('Aaa Late', 'late', 'synth')
        self.put('/yaffs2/' + FOLDER + '/late.xymod', late)
        text = json.dumps(json.loads(self.settings.read_bytes()) | {'theirs': 1}).encode()
        self.put('/yaffs2/open-xy/settings.json', text)
        self.page(10, 3)
        self.assertEqual(self.shown()[2], 'glass')  # the selection stays on its mod
        self.press(FLIP, M1)
        self.changes('Changes: 1: Glass Bell=on')
        self.apply()
        self.mods_saved([*STARTED, 'glass'])
        self.assertEqual(json.loads(self.settings.read_bytes())['theirs'], 1)

    def test_paused_mods_say_why_until_the_record_goes(self):
        line = "Two starts didn't finish, so your mods are paused."
        self.open_mods()
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
        starting = b'{"schema":"open-xy.starting","schema_version":1,"attempts":%d}'
        self.put('/yaffs2/open-xy/logs/starting.json', starting % 2)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', line)
        self.press(FLIP)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', line)
        self.waits('+glass')  # switches still work
        self.changes('Changes: 1: Glass Bell=on, paused')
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
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', 'Open-XY crashed twice, so your mods are paused.')
        self.assertEqual((self.root / 'open-xy/crash.json').read_bytes(), crash)
        # as the website lets them load: the records deleted
        self.assertEqual(self.taken(lambda: self.dev.change(P.DELETE_FILE, '/yaffs2/open-xy/crash.json')[0]), ids.S_OK)
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'on', '', '')
        # "on only" keeps a mod turned off there, and takes one a computer turns on
        self.press(KIND, FLIP)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off')
        self.lists('on only 4')
        self.waits()
        self.put('/yaffs2/open-xy/settings.json', mod_settings([*STARTED, 'clock']))
        self.page(9, 4, 'glass', 'Glass Bell', 'synth', 'off')
        self.lists('on only 5')
        # "off only": the rest, one a computer turns on staying
        self.press(KIND)
        self.lists('off only 5')
        self.page(9, 4)
        self.put('/yaffs2/open-xy/settings.json', mod_settings([*STARTED, 'clock', 'glass']))
        self.page(9, 5)
        self.lists('off only 5')

    def test_m4_resumes_paused_mods(self):
        """What the website's button does: the records that pause them go, at once and only those. m4 boots after that."""
        logs, xy = self.root / 'open-xy/logs', self.root / 'open-xy'
        starting = b'{"schema":"open-xy.starting","schema_version":1,"attempts":%d}'
        crash = b'{"schema":"open-xy.crash","schema_version":1,"unattributed_in_a_row":%d}'
        crashed = 'Open-XY crashed twice, so your mods are paused.'
        unfinished = "Two starts didn't finish, so your mods are paused."
        damaged = 'The start record is damaged, so mods are paused.'
        self.open_mods()
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
        before = self.settings.read_bytes()
        cases = (
            ({'crash.json': crash % 2, 'logs/starting.json': starting % 1}, ['crash.json'], crashed),
            (
                {'crash.json': crash % 1, 'logs/starting.json': b'', 'logs/starting-gui.json': starting % 2},
                ['logs/starting-gui.json', 'logs/starting.json'],
                unfinished,
            ),
            ({'logs/starting-gui.json': b'{'}, ['logs/starting-gui.json'], damaged),
        )
        for records, holds, line in cases:
            for path in ('crash.json', 'logs/starting.json', 'logs/starting-gui.json'):
                if path in records:
                    self.put('/yaffs2/open-xy/' + path, records[path])
                elif (xy / path).exists():
                    self.taken(lambda path=path: self.dev.change(P.DELETE_FILE, '/yaffs2/open-xy/' + path)[0])
            self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', line)
            self.press(M4)
            self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
            left = sorted(p.relative_to(xy).as_posix() for p in [*xy.glob('crash.json'), *logs.glob('starting*')])
            self.assertEqual(left, sorted({*records} - {*holds}), line)
            self.assertEqual(self.settings.read_bytes(), before)
            self.sim.settle()
        self.assertEqual(self.lines('menu: boots '), [])
        self.mods_saved(STARTED)
        # paused again, resumed, and m4 at once from another page: the boot waits for it
        self.put('/yaffs2/open-xy/crash.json', crash % 3)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', crashed)
        self.press(FLIP)  # (a switch waits as ever)
        self.waits('+glass')
        self.sim.settle()
        self.sim.set('hold_clock', 1)
        self.sim.set('a_slow_ms', 400)  # (the records take longer than the keys)
        for key in (M4, M1, M4, M4, M4):  # (once more changes nothing)
            for pressed in (1, 0):
                self.assertTrue(self.sim.control('realkey %d %d' % (key, pressed)).get('ok'))
            self.sim.advance(60)
        self.sim.set('a_slow_ms', 0)
        self.sim.set('hold_clock', 0)
        self.os_runs()
        self.assertFalse((xy / 'crash.json').exists())
        self.assertEqual(sorted(self.on()), sorted([*STARTED, 'glass']))

    @unittest.skipIf(os.geteuid() == 0, 'root deletes it all the same')
    def test_a_resume_that_fails_says_so_and_tries_again(self):
        crash = self.root / 'open-xy/crash.json'
        self.open_mods()
        self.page(9, 3)
        record = b'{"schema":"open-xy.crash","schema_version":1,"unattributed_in_a_row":2}'
        self.put('/yaffs2/open-xy/crash.json', record)
        self.sim.settle()
        crashed = 'Open-XY crashed twice, so your mods are paused.'
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', crashed)
        self.addCleanup(crash.parent.chmod, 0o755)
        crash.parent.chmod(0o555)
        self.press(M4)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', "Can't resume: try again.")
        self.assertTrue(crash.exists())
        crash.parent.chmod(0o755)
        self.press(M4)
        self.page(9, 3, 'glass', 'Glass Bell', 'synth', 'off', '', '')
        self.assertFalse(crash.exists())

    def test_before_the_first_start_what_a_computer_turned_on_is_no_change(self):
        self.open_mods()
        self.page(9, 3, 'glass')
        self.changes('No changes:')
        self.press(FLIP)
        self.changes('Changes: 1: Glass Bell=on')
        self.put('/yaffs2/' + FOLDER + '/late.xymod', mod_package('Aaa Late', 'late', 'synth'))
        self.put('/yaffs2/open-xy/settings.json', mod_settings([*STARTED, 'late']))
        self.page(10, 5, 'glass')
        self.changes('Changes: 1: Glass Bell=on')

    def test_a_switch_and_then_newer_and_damaged_settings(self):
        """Written by a newer Open-XY while a switch waits: never changed, the switch dropped, a computer told why, and a
        boot and the next start leave them too. Damaged: started afresh."""
        newer, line = mod_settings(['tide'], version=2), "Open-XY's settings are from a newer version."
        self.open_mods()
        self.page(9, 3)
        self.press(FLIP)
        self.waits('+glass')
        self.put('/yaffs2/open-xy/settings.json', newer)
        self.waits()
        self.changes('No changes:')
        self.assertEqual(self.switch('+glass'), (ids.S_REFUSED, line))
        self.press(M1, M4)
        self.os_runs()
        self.assertEqual(self.settings.read_bytes(), newer)
        self.power_play(startup_ready=True)
        self.open_mods()
        self.page(9, 1)
        self.press(FLIP)
        self.page(9, 1, 'glass', 'Glass Bell', 'synth', 'off', '', line)
        self.sim.advance(3000)
        self.assertEqual(self.settings.read_bytes(), newer)
        self.changes('No changes:')
        self.put('/yaffs2/open-xy/settings.json', b'{"schema":')
        self.page(9, 0)
        self.press(FLIP, M1)
        self.apply()
        self.mods_saved(['glass'])

    def test_a_switch_waits_while_the_settings_cant_be_read(self):
        whole = self.settings.read_bytes()
        self.open_mods()
        self.page(9, 3)
        self.press(FLIP)
        self.waits('+glass')
        self.settings.write_bytes(whole + b' ' * (5 << 19))  # more than there is room for
        self.put('/yaffs2/open-xy/changed.json', b'{}')
        self.changes('No changes:')
        self.assertEqual(self.switch('+bus'), (ids.S_REFUSED, "Open-XY's settings can't be read."))
        self.press(M1, M4)
        self.os_runs()  # no boot is held up
        self.power_play(startup_ready=True)
        self.waits('+glass')
        self.put('/yaffs2/open-xy/settings.json', whole)
        self.changes('Changes: 1: Glass Bell=on')
        self.sim.settle()  # the write closed: the menu refuses a boot during a change
        self.key(M4, 1)
        self.os_runs()
        self.assertEqual(sorted(self.on()), sorted([*STARTED, 'glass']))

    def test_more_mods_than_open_xy_reads(self):
        """256 on already: one more goes off again, with a line; not once Open-XY takes any number."""
        self.put('/yaffs2/open-xy/settings.json', mod_settings(['x%03d' % i for i in range(256)]))
        self.open_mods()
        self.page(9, 0)
        self.press(FLIP)
        self.page(9, 0, 'glass', 'Glass Bell', 'synth', 'off', '', 'Too many mods on: turn others off first.')
        self.waits()
        self.changes('No changes:')
        for processor in ('audio', 'gui'):
            self.put('/yaffs2/open-xy/logs/status-%s.json' % processor, mod_status({}, open_xy_mods.UNLIMITED))
        self.sim.settle()
        self.press(FLIP)
        self.waits('+glass')
        self.press(M1)
        self.sim.settle()
        self.apply()
        self.mods_saved(['glass', *('x%03d' % i for i in range(256))])
        # an older one started since: it loads none
        self.put('/yaffs2/open-xy/logs/status-audio.json', mod_status({}, '1.8'))
        self.open_mods()
        self.page(9, 1, 'glass', 'Glass Bell', 'synth', 'on', '', 'Too many mods on for this Open-XY: none loads.')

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
            self.press(FLIP, M1)
            self.apply()
            self.mods_saved([*STARTED, 'glass'])
            self.assertEqual(json.loads(self.settings.read_bytes())['options'], {'heap': [1, 2.5]})
            self.assertEqual(copy.read_bytes(), whole)  # the menu deletes nothing; beside a whole file it says nothing
            self.sim.advance(3000)
            self.open_mods()
            self.page(9, 4, 'glass')
            self.press(FLIP, M1)
            self.apply()
            self.mods_saved(STARTED)
            self.open_mods()

    def test_a_build_without_the_loader_has_no_mods_row(self):
        self.until(lambda: self.lines('] mods: 9 read'), 'the mods read', 100)
        self.rows('firmware, sound packs, settings')
        self.changes('No changes:')

    def test_no_folder_and_a_build_that_does_not_say(self):
        self.until(lambda: self.lines('] mods: 0 read'), 'the mods read', 100)
        self.rows('firmware, sound packs, settings')
        self.put('/yaffs2/' + FOLDER + '/late.xymod', mod_package('Aaa Late', 'late', 'synth'))  # a mod: it may load it
        self.rows('firmware, sound packs, mods, settings')

    def test_no_folder_with_the_loader(self):
        self.open_mods()
        self.page(0, 0)
        self.press(FLIP, CLICK1, M1)
        self.sim.advance(3000)
        self.assertFalse((self.root / 'open-xy').exists())

    def test_the_row_is_there_only_for_an_official_and_an_open_xy_in_turn(self):
        """Home's mods row while the startup firmware is an Open-XY: gone at once when knob 2 or a computer picks an official
        one, with the changes it had; an open Mods page goes on working. A switch waits while the startup firmware is another one, unlisted, through a boot
        too, and is made once an Open-XY starts. The mods' files never change."""
        files = {p.name: p.read_bytes() for p in (self.root / FOLDER).iterdir()}
        self.until(lambda: self.lines('] mods: '), 'the mods read', 100)
        self.rows('firmware, sound packs, settings')
        self.pick_on_home('opxy-121-stock', 'knob2+')  # official too
        self.rows('firmware, sound packs, settings')
        self.pick_on_home('oxy', 'knob2+')
        self.rows('firmware, sound packs, mods, settings')  # changes: the firmware
        self.press(*self.home_row('mods'), FLIP)
        self.page(9, 4, 'glass')
        self.waits('+glass')
        self.assertEqual(self.taken(lambda: self.dev.set_startup('opxy-121')), ids.S_OK)  # a computer, the page open
        self.rows('firmware, sound packs, settings')
        self.changes('No changes:')
        self.press(*[NEXT] * 3, FLIP)
        self.page(9, 5, 'bus')
        self.waits('+glass', '+bus')
        self.press(M1)
        self.press(CLICK1)  # home selects the row before the one gone
        self.until(lambda: self.lines('] menu: screen ')[-1].startswith('5 '), 'Sound packs', 100)
        self.press(M1, M4)
        self.os_runs()
        self.assertEqual(sorted(self.on()), sorted(STARTED))
        self.plain()
        self.assertEqual(sorted(self.on()), sorted(STARTED))
        self.power_play(startup_ready=True)
        self.waits('+glass', '+bus')
        self.assertEqual(self.taken(lambda: self.dev.set_startup('oxy')), ids.S_OK)
        self.rows('firmware, sound packs, mods, settings')
        self.changes('Changes: 3: firmware=Open-XY 0.0.9; Glass Bell=on; Night Bus=on')
        self.press(M4)
        self.os_runs()
        self.mods_saved([*STARTED, 'glass', 'bus'])
        self.waits()
        self.assertEqual({p.name: p.read_bytes() for p in (self.root / FOLDER).iterdir()}, files)

    def all_mods(self):
        self.key(SHIFT, 1)
        self.press(M3)
        self.key(SHIFT, 0)

    def test_many_mods(self):
        """121 files: read in the background, no pass long, each name once however many pages. More switches than
        config.json holds are made in settings.json at once: a computer's, in batches as the website's, and the menu's; a
        write that fails turns them back; a restart before the write makes them too. A delete waits for the boot."""
        mods = [many_id(i) for i in range(121)]
        self.open_mods()
        self.assertLess(self.sim.status()['folder_reads'], 2 * len(mods))  # the start's other folders too
        self.page(121, 10, mods[0])
        self.press(*[NEXT] * 10, FLIP)
        self.page(121, 11, mods[10], 'Mod 0010', 'extension', 'on')
        self.waits('+' + mods[10])
        self.press(M2)
        for some in (mods[11:90], mods[90:]):
            self.assertEqual(self.switch(','.join('+' + i for i in some)), (ids.S_OK, ''))
        self.mods_saved(mods[:10] + mods[11:])
        self.waits('!' + mods[10], '+' + mods[10])
        self.changes('Changes: 1: Mod 0010=delete')
        self.press(M2)
        self.waits('+' + mods[10])
        self.sim.settle()
        self.sim.set('fail_write', 1)
        self.all_mods()
        self.page(121, 121, mods[10], 'Mod 0010', 'extension', 'on', '', "Can't save the change.")
        self.sim.set('fail_write', 0)
        self.assertEqual(sorted(self.on()), mods[:10] + mods[11:])
        saving = lambda: self.dev.call(ids.CONFIG_GET, struct.pack('<I', 2))[1][16]
        self.assertEqual(saving(), 2)
        self.all_mods()
        boots = self.sim.status()['b_boots']
        self.assertEqual((saving(), self.dev.call(ids.REBOOT, struct.pack('<I', 2))[0]), (1, ids.S_OK))
        self.until(lambda: self.sim.status()['b_boots'] > boots, 'the restart', 100)
        self.assertEqual(self.on(), [])
        self.waits()  # no switch from before is left to come back

    @pytest.mark.sweep
    def test_many_mods_2000(self):
        mods = [many_id(i) for i in range(2000)]
        self.open_mods()
        self.page(2000, 10, mods[0])
        self.all_mods()
        self.page(2000, 2000, mods[0])
        self.mods_saved(mods)
        # while the files are read again, and on a page that doesn't read them
        self.put('/yaffs2/open-xy/modules/one_more.xymod', mod_package('One More', 'one_more', 'synth'))
        self.sim.advance(500)
        self.all_mods()
        self.press(M1, *self.home_row('settings'))
        began = self.sim.status()['clock_ms']
        self.mods_saved([])
        self.assertLess(self.sim.status()['clock_ms'] - began, 2800)
        self.press(M1)
        self.open_mods()
        self.page(2001, 0)
        self.press(FLIP)
        self.waits('+' + self.shown()[2])
        self.press(M1)
        self.sim.settle()
        self.apply()
        self.assertEqual(len(self.on()), 1)
        self.open_mods()
        self.page(2001, 1)
        deleted = self.shown()[2]
        self.press(M2)
        self.all_mods()
        self.press(M1)
        self.key(M4, 1)  # a boot before the write makes them, and the delete
        self.os_runs()
        self.assertEqual(len(self.on()), 2000)
        self.assertNotIn(deleted, self.on())
        self.assertNotIn(deleted, self.files())
