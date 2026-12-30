"""The menu's Mods page and a mod's own page on the host: the keys, what they turn, every state drawn."""

import unittest

import ui_preview as P
from ui_preview import KNOB1, KNOB2, KNOB3, M1, M3, M4, SHIFT, mod_package, mod_settings, mod_status, mods_example

NONE, REDRAW = 0, 1  # menu Action
CONTENT, MODS_PAGE, MOD, MOD_KIND = 5, 11, 12, 13  # menu Screen
ON = [b'bus', b'loose', b'paper', b'quiet', b'tide']
EFFECTS = (b'grit', b'quiet')


class UiModsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def setUp(self):
        self.lib.flow_start(1)
        self.addCleanup(self.lib.flow_home, b'', 0, 0)
        self.lib.flow_home(b'Open-XY 0.0.9', 0, 0)
        self.lib.flow_turn(1, 2)
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, MODS_PAGE))

    def drawn(self):
        self.lib.flow_draw(self.fb, b'')
        return bytes(self.fb)

    def state(self):
        selected, on, edited, line = self.lib.flow_mods_state()
        return selected, sorted(on), edited, line

    def listed(self):
        filter, mods = self.lib.flow_mods_list()
        return filter, b' '.join(mods)

    def test_keys(self):
        lib = self.lib
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_turn(3, 1), lib.flow_key(KNOB3)), (NONE, NONE, NONE))  # reading
        mods_example(lib)
        self.assertEqual(self.state(), (0, ON, False, b''))
        self.assertEqual(self.listed(), (b'all', b'bus tide paper water grit quiet clock loose glass'))
        self.assertEqual((lib.flow_turn(3, 1), lib.flow_turn(2, -1)), (NONE, NONE))  # on already; the first row
        self.assertEqual((lib.flow_turn(2, 4), lib.flow_turn(3, 1)), (REDRAW, REDRAW))
        self.assertEqual(self.state(), (4, sorted([*ON, b'grit']), True, b''))
        self.assertEqual((lib.flow_turn(3, 1), lib.flow_key(M4), lib.flow_turn(4, 1)), (NONE, NONE, NONE))
        self.assertEqual((lib.flow_key(KNOB3), self.state()[1]), (REDRAW, ON))
        self.assertEqual((lib.flow_turn(2, 20), self.state()[0]), (NONE, 8))  # the last row
        self.assertEqual(lib.flow_turn(3, 1), REDRAW)  # a damaged file can't be turned on
        self.assertEqual(self.state()[1:], (ON, True, b'The file is damaged.'))
        lib.flow_turn(2, -2)
        self.assertEqual((lib.flow_key(KNOB2), lib.flow_screen()), (REDRAW, MOD))
        self.assertEqual((lib.flow_key(KNOB2), len(self.state()[1])), (REDRAW, 6))
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_key(KNOB2), lib.flow_turn(2, -1)), (REDRAW, NONE, NONE))
        self.assertEqual((lib.flow_key(M1), lib.flow_screen(), self.state()[0]), (REDRAW, MODS_PAGE, 6))
        self.assertEqual((lib.flow_key(M1), lib.flow_screen()), (REDRAW, 0))

    def test_kinds(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(2, 5)
        kinds = [self.listed()] + [(lib.flow_turn(1, 1), self.listed())[1] for _ in range(8)]
        want = {
            b'on only': b'bus tide paper quiet loose',
            b'off only': b'water grit clock glass',  # the damaged file too: it is off
            b'synths': b'bus tide',
            b'drums': b'paper',
            b'samplers': b'water',
        }
        want |= {b'effects': b'grit quiet', b'players': b'clock', b'extensions': b'loose'}
        self.assertEqual(kinds[1:], list(want.items()))
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_turn(1, -2)), (NONE, REDRAW))
        lib.flow_turn(2, 1)
        lib.flow_turn(1, -6)
        self.assertEqual((self.listed()[0], self.state()[0]), (b'all', 5))  # each keeps its row
        # a kind's own page: the mod is column 1 there, and m1 on the mod's page goes back to it
        lib.flow_turn(1, 6)
        self.assertEqual((lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, MOD_KIND))
        self.assertEqual((lib.flow_turn(1, -1), lib.flow_turn(2, 1), lib.flow_turn(3, 1)), (REDRAW, REDRAW, NONE))
        self.assertEqual(self.state()[:2], (0, sorted([*ON, b'grit'])))
        self.assertEqual((lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, MOD))
        self.assertEqual((lib.flow_key(M1), lib.flow_screen()), (REDRAW, MOD_KIND))
        self.assertEqual((lib.flow_key(M1), lib.flow_screen()), (REDRAW, MODS_PAGE))
        lib.flow_key(M1)
        self.assertEqual((lib.flow_key(KNOB1), self.listed()[0]), (REDRAW, b'effects'))  # the kind stays

    def test_on_only_keeps_what_is_turned_off_until_the_kind_changes(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(1, 1)
        lib.flow_turn(3, -1)
        self.assertEqual((self.listed()[1], self.state()[1]), (b'bus tide paper quiet loose', ON[1:]))
        lib.flow_key(KNOB2)
        lib.flow_key(M1)
        self.assertEqual(self.listed()[1], b'bus tide paper quiet loose')
        lib.flow_turn(1, -1)
        lib.flow_turn(1, 1)
        self.assertEqual(self.listed()[1], b'tide paper quiet loose')
        lib.flow_turn(3, -1)
        lib.flow_key(M1)
        lib.flow_key(KNOB1)  # opened again: what is on now
        self.assertEqual(self.listed()[1], b'paper quiet loose')

    def test_off_only_keeps_what_is_turned_on_until_the_kind_changes(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(1, 2)
        lib.flow_turn(2, 1)
        lib.flow_turn(3, 1)
        self.assertEqual(self.listed()[1], b'water grit clock glass')
        self.assertEqual(self.state()[1], sorted([*ON, b'grit']))
        lib.flow_turn(1, -1)
        self.assertEqual(self.listed(), (b'on only', b'bus tide paper grit quiet loose'))
        lib.flow_turn(1, 1)
        self.assertEqual(self.listed(), (b'off only', b'water clock glass'))
        # SHIFT + m3: every one that can be turned on, none leaving the list, then off again
        lib.flow_hold(SHIFT, 1)
        everything = sorted([*ON, b'water', b'grit', b'clock'])
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, everything))
        self.assertEqual(self.listed()[1], b'water clock glass')
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, sorted([*ON, b'grit'])))
        lib.flow_key(M3)
        lib.flow_hold(SHIFT, 0)
        lib.flow_key(M1)
        lib.flow_key(KNOB1)  # opened again on the same kind: what is off now, a file that can't be turned on
        self.assertEqual(self.listed(), (b'off only', b'glass'))
        lib.flow_hold(SHIFT, 1)
        self.assertEqual(lib.flow_key(M3), NONE)
        lib.flow_hold(SHIFT, 0)

    def test_all_on_and_off(self):
        lib = self.lib
        mods_example(lib)
        self.assertEqual(lib.flow_key(M3), NONE)  # SHIFT's only
        lib.flow_hold(SHIFT, 1)
        self.assertEqual(lib.flow_key(M3), REDRAW)
        everything = sorted([*ON, b'water', b'grit', b'clock'])  # but the damaged one
        self.assertEqual(self.state()[1:3], (everything, True))
        lib.flow_turn(1, 6)
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, [m for m in everything if m not in EFFECTS]))
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, everything))
        lib.flow_hold(SHIFT, 0)
        lib.flow_mods(b'', [(b'tide', mod_package('Tide', 'tide', 'synth'))], b'', b'')
        lib.flow_turn(1, 4)
        lib.flow_hold(SHIFT, 1)
        self.assertEqual((self.listed(), lib.flow_key(M3), lib.flow_turn(3, 1)), ((b'drums', b''), NONE, NONE))
        lib.flow_hold(SHIFT, 0)
        self.drawn()

    def test_another_firmware_picked_while_a_page_is_open(self):
        """A computer picks an official firmware: the pages go on working, home then has no mods row and the row before it is
        selected; back to an Open-XY, the mods row is there again."""
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(2, 4)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0)
        self.assertEqual((lib.flow_turn(3, 1), lib.flow_key(KNOB2), lib.flow_screen()), (REDRAW, REDRAW, MOD))
        self.drawn()
        self.assertEqual((lib.flow_key(M1), lib.flow_key(M1), lib.flow_screen()), (REDRAW, REDRAW, 0))
        gone = self.drawn()
        self.assertEqual((lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, CONTENT))  # the row shown selected
        lib.flow_key(M1)
        self.assertEqual(self.drawn(), gone)
        lib.flow_home(b'Open-XY 0.0.9', 0, 0)
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, REDRAW, MODS_PAGE))
        self.assertEqual(self.state()[1], sorted([*ON, b'grit']))

    def test_a_newer_file_turns_nothing_and_a_damaged_one_starts_with_none_on(self):
        mods_example(self.lib, settings=mod_settings(['tide'], version=2))
        self.assertEqual(self.lib.flow_turn(3, 1), REDRAW)
        self.assertEqual(self.state(), (0, [b'tide'], False, b"Open-XY's settings are from a newer version."))
        mods_example(self.lib, settings=b'[]')
        self.assertEqual(self.lib.flow_turn(3, 1), REDRAW)
        self.assertEqual(self.state(), (0, [b'bus'], True, b''))

    def test_a_mod_without_a_version_has_no_row_for_it(self):
        pages = []
        for version, turns in ('1.2.0', 2), ('0.0.0', 1):  # 0.0.0: what Open-XY's tooling writes for none
            self.lib.flow_mods(b'', [(b'tide', mod_package('Tide', 'tide', 'synth', version))], b'', b'')
            self.lib.flow_key(KNOB2)
            pages.append(self.drawn())
            turned = [self.lib.flow_turn(1, 1) for _ in range(3)]
            self.assertEqual(turned.count(REDRAW), turns)
            self.lib.flow_key(M1)
        self.assertNotEqual(*pages)

    def test_256_mods_draw(self):
        files = [(b'm%03d' % i, mod_package('Mod %03d' % i, 'm%03d' % i, 'synth')) for i in range(256)]
        on = ['m%03d' % i for i in range(256)]
        self.lib.flow_mods(mod_settings(on), files, mod_status(dict.fromkeys(on, 0)), b'')
        first = self.drawn()
        self.assertEqual((self.lib.flow_turn(2, 255), self.state()[0], len(self.state()[1])), (REDRAW, 255, 256))
        self.assertNotEqual(self.drawn(), first)
