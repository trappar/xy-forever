"""In the simulator: XY Forever launches without mods (#393, target/xyf_mods_switch.hpp). An OP-XY with a mod set saved
and built (its slot the default, its content installed) is updated to a build with mods off (the simulator's switch
turned at a power-on): the plain power-on converges once, writes the base's official content, makes the base the
default and boots it, with no build and no delete; config.json, the applied record and the built slot stay as they
are, so a build with mods on again converges back to the slot at its next plain power-on (no rebuild). In between, a
plain power-on boots at once writing nothing, the menu has no Mods row, no mods section in Settings and no safe
boot, and mods.apply is unsupported (#414: the launch build leaves mod building out). Synthetic packages (test_sim_config). Needs clang++ and the private stock 1.2.1 images (skipped without them).
No device access."""

import hashlib
import unittest

import pytest
import test_sim_content_switch as CS
import test_sim_mod_job as J
from test_sim_config import CONFIG, MARK, ConfigBase, mark_text

from xy_forever import bounds, native_json

APPLIED = 'xy-forever/applied.json'
CONVERGE = 'menu: power-on converge: doubt '  # sim/devices.cpp, as key_ui.cpp


@unittest.skipIf(J.UNAVAILABLE, J.UNAVAILABLE)
class ModsOff(ConfigBase, unittest.TestCase):
    def slot_files(self, entry):
        folder = self.root / J.LIB / entry
        return {
            p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in folder.rglob('*')
            if p.is_file()
        }

    def plain(self):
        """A power cycle without PLAY into the OS; the progress lines before it."""
        since = len(self.progress())
        self.mark = len(self.lines('menu: boots the default ')), len(self.lines('menu: save failed: '))
        ons = self.sim.status()['power_ons']
        self.sim.control('power plain')
        self.wait_log(
            lambda: (lambda s: s['power_ons'] > ons and s['a'] == 'os' and s['b'] == 'os')(self.sim.status()),
            'both in the OS',
            bounds.WAIT_S,
        )
        return since

    @pytest.mark.gate  # two plain power-ons that converge and a menu: over the sim tier's budget
    def test_an_update_with_mods_off_boots_the_base_and_keeps_the_saved_mods(self):
        slot = self.first_save(['alpha'])  # mods on: built into a slot, its content installed, the default
        config, applied, built = (
            (self.root / CONFIG).read_bytes(),
            (self.root / APPLIED).read_bytes(),
            self.slot_files(slot),
        )
        converges = len(self.lines(CONVERGE))
        # the update: mods off from this power-on
        self.sim.set('mods', 1)
        since = self.plain()
        self.assertEqual(self.lines(CONVERGE)[converges:], ['1'])  # the fingerprint (mods=off) differs: converge
        self.assertEqual(self.lines('menu: boots the default ')[-1], self.base)
        self.assertFalse(self.built_any(since))
        self.assertNotIn('Building mods', {p['title'] for p in self.progress()[since:]})
        self.assertEqual(self.disk_default(), self.base)
        self.assertEqual(CS.content(self.root), self.expected(None))  # official content back
        self.assertIn(self.record(), (None, native_json.content_state('official').decode()))
        self.assertEqual((self.root / CONFIG).read_bytes(), config)  # the saved mods, slot and stamp as they were
        self.assertEqual((self.root / APPLIED).read_bytes(), applied)
        self.assertEqual(self.slot_files(slot), built)  # the slot kept, not rebuilt or removed
        self.assertEqual((self.root / MARK).read_text(), mark_text(self.root, self.base, mods=False))
        self.plain_boots_without_writing(self.base)
        # no default in the library (both state slots gone), the record as saved: the plan's one step is the default,
        # written with the record by the config job (the record's bytes unchanged), then the base boots
        for name in ('state-a.json', 'state-b.json'):
            (self.root / 'xy-forever' / name).unlink(missing_ok=True)
        self.plain()
        self.assertEqual(self.lines('menu: boots the default ')[-1], self.base)
        self.assertEqual(self.disk_default(), self.base)
        self.assertEqual((self.root / CONFIG).read_bytes(), config)
        self.plain_boots_without_writing(self.base)
        # the menu: no Mods row, no mods section, no safe boot; its first row the base
        self.menu_again()
        self.wait_log(lambda: self.lines('menu: rows '), 'the rows')
        self.assertEqual(self.lines('menu: rows ')[-1], 'firmware content settings | start-up USB screen about')
        self.assertTrue(self.home().endswith('; safe=-'), self.home())
        self.assertNotIn('Open-XY', self.home())  # the base's own name, as it boots
        # #414: no mod building (the launch build leaves the builder out): mods.apply unsupported, nothing written
        before = J.outside_tmp(self.root)
        self.assertEqual(
            J.MS.start(self.dev, self.base, self.profile, self.generation, ['alpha'], (), J.NAME, self.unverified),
            (J.ids.S_UNSUPPORTED, 0, 0),
        )
        self.assertEqual(J.outside_tmp(self.root), before)
        self.assertFalse([n for n in self.leftovers() if n.startswith('job-')])
        # mods on again (a later build): the next plain power-on converges back to the slot, no rebuild
        self.sim.set('mods', 2)
        since = self.plain()
        self.assertEqual(self.lines('menu: boots the default ')[-1], slot)
        self.assertFalse(self.built_any(since))
        self.assertEqual(self.slot_files(slot), built)
        self.saved_as(slot, ['alpha'])
        self.assertEqual((self.root / CONFIG).read_bytes(), config)
        self.plain_boots_without_writing(slot)


if __name__ == '__main__':
    unittest.main()
