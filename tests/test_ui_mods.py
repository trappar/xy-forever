"""The menu's Mods page and its keys on the host: the keys, what they turn, every state drawn."""

import unittest

import ui_preview as P
from ui_preview import KNOB1, KNOB2, M1, M2, M3, SHIFT, mod_package, mod_settings, mod_status, mods_example

NONE, REDRAW = 0, 1  # menu Action
CONTENT, MODS_PAGE = 5, 11  # menu Screen
ON = [b'bus', b'loose', b'paper', b'quiet', b'tide']
EFFECTS = (b'grit', b'quiet')


class UiModsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def setUp(self):
        self.lib.flow_start(1)
        self.addCleanup(self.lib.flow_home, b'', 0)
        self.lib.flow_home(b'Open-XY 0.0.9', 0)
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
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_turn(2, 1), lib.flow_key(M3)), (NONE, NONE, NONE))  # reading
        mods_example(lib)
        self.assertEqual(self.state(), (0, ON, False, b''))
        self.assertEqual(self.listed(), (b'all', b'grit loose bus paper quiet clock tide water glass'))
        self.assertEqual((lib.flow_turn(2, -1), lib.flow_turn(2, 5), lib.flow_key(M3)), (NONE, REDRAW, REDRAW))
        self.assertEqual(self.state(), (5, sorted([*ON, b'clock']), True, b''))
        self.assertEqual((lib.flow_key(KNOB1), lib.flow_turn(3, 1)), (NONE, NONE))
        self.assertEqual((lib.flow_key(KNOB2), self.state()[1]), (REDRAW, ON))
        self.assertEqual((lib.flow_turn(2, 20), self.state()[0]), (NONE, 8))  # the last row
        self.assertEqual(lib.flow_key(M3), REDRAW)  # a damaged file can't be turned on
        self.assertEqual(self.state()[1:], (ON, True, b'The file is damaged.'))
        lib.flow_hold(SHIFT, 1)
        self.assertEqual((lib.flow_turn(2, -1), self.state()[0]), (REDRAW, 2))  # six rows
        lib.flow_hold(SHIFT, 0)
        self.assertEqual((lib.flow_key(M1), lib.flow_screen()), (REDRAW, 0))

    def test_delete(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(2, 2)
        plain = self.drawn()
        self.assertEqual(lib.flow_key(M2), REDRAW)
        self.assertEqual((lib.flow_mods_marked(), self.state()), ([b'bus'], (2, ON, True, b'')))  # its switch as it was
        marked = self.drawn()
        self.assertNotEqual(marked, plain)
        self.assertEqual((lib.flow_key(M3), self.state()), (REDRAW, (2, ON, True, P.DELETED)))
        self.assertEqual((lib.flow_key(KNOB2), self.state()[1]), (REDRAW, ON))
        lib.flow_hold(SHIFT, 1)
        lib.flow_key(M2)  # (the line goes)
        self.assertEqual((lib.flow_key(M2), lib.flow_mods_marked()), (NONE, [b'bus']))
        # SHIFT + m3 leaves it out: every other one on, then off
        everything = sorted([*ON, b'water', b'grit', b'clock'])
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, everything))
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, [b'bus']))
        lib.flow_hold(SHIFT, 0)
        mods_example(lib)
        self.assertEqual((lib.flow_key(M2), lib.flow_key(M2), lib.flow_mods_marked()), (REDRAW, REDRAW, []))
        self.assertEqual(self.drawn(), plain)
        # a damaged file too, and then its problem is not said
        lib.flow_turn(2, 20)
        bad = self.drawn()
        self.assertEqual((lib.flow_key(M2), lib.flow_mods_marked()), (REDRAW, [b'glass']))
        self.assertNotEqual(self.drawn(), bad)
        # settings that nothing changes: no mod is deleted
        mods_example(lib, settings=mod_settings(['tide'], version=2))
        self.assertEqual((lib.flow_key(M2), lib.flow_mods_marked()), (REDRAW, []))
        self.assertEqual(self.state()[2:], (False, b"Open-XY's settings are from a newer version."))

    def test_description(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(2, 4)
        plain = self.drawn()
        self.assertEqual(P.about(lib, None), b'')
        self.assertEqual(self.drawn(), plain)
        P.about(lib, P.ABOUT)
        self.assertNotEqual(self.drawn(), plain)
        lib.flow_turn(2, 1)  # the next mod: never with the last one's text
        moved = self.drawn()
        P.about(lib, '')
        self.assertEqual(self.drawn(), moved)
        # as long as it can be, one word, or both: inside the column, the page's buttons as they were
        for text in (P.LONG_ABOUT, 'W' * 400, 'i ' * 200, ' '.join(['Wwwwwwwwwwwwwwwwwwwwwww'] * 20)):
            shown = P.about(lib, text)
            self.assertLessEqual(len(shown), 255)
            drawn = self.drawn()
            column = 2 * P.STRIDE  # bytes
            differ = [at for at in range(0, len(moved), column) if drawn[at : at + column] != moved[at : at + column]]
            outside = [
                i
                for at in differ
                for i in range(at // 2, (at + column) // 2)
                if drawn[2 * i : 2 * i + 2] != moved[2 * i : 2 * i + 2]
            ]
            columns = [479 - i // P.STRIDE for i in outside]
            lines = [i % P.STRIDE for i in outside]
            self.assertTrue(min(columns) >= 314 and max(columns) <= 473 and max(lines) < 194, text[:20])

    def test_kinds(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(2, 5)
        kinds = [self.listed()] + [(lib.flow_turn(1, 1), self.listed())[1] for _ in range(8)]
        want = {
            b'on only': b'loose bus paper quiet tide',
            b'off only': b'grit clock water glass',  # the damaged file too: it is off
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
        lib.flow_turn(1, 6)
        lib.flow_key(M1)
        self.assertEqual((lib.flow_key(KNOB1), self.listed()[0]), (REDRAW, b'effects'))  # the kind stays

    def test_on_only_keeps_what_is_turned_off_until_the_kind_changes(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(1, 1)
        lib.flow_key(M3)
        self.assertEqual(
            (self.listed()[1], self.state()[1]), (b'loose bus paper quiet tide', [m for m in ON if m != b'loose'])
        )
        lib.flow_turn(1, -1)
        lib.flow_turn(1, 1)
        self.assertEqual(self.listed()[1], b'bus paper quiet tide')
        lib.flow_key(M3)
        lib.flow_key(M1)
        lib.flow_key(KNOB1)  # opened again: what is on now
        self.assertEqual(self.listed()[1], b'paper quiet tide')

    def test_off_only_keeps_what_is_turned_on_until_the_kind_changes(self):
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(1, 2)
        lib.flow_turn(2, 1)
        lib.flow_key(M3)
        self.assertEqual(self.listed()[1], b'grit clock water glass')
        self.assertEqual(self.state()[1], sorted([*ON, b'clock']))
        lib.flow_turn(1, -1)
        self.assertEqual(self.listed(), (b'on only', b'loose bus paper quiet clock tide'))
        lib.flow_turn(1, 1)
        self.assertEqual(self.listed(), (b'off only', b'grit water glass'))
        # SHIFT + m3: every one that can be turned on, none leaving the list, then off again
        lib.flow_hold(SHIFT, 1)
        everything = sorted([*ON, b'water', b'grit', b'clock'])
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, everything))
        self.assertEqual(self.listed()[1], b'grit water glass')
        self.assertEqual((lib.flow_key(M3), self.state()[1]), (REDRAW, sorted([*ON, b'clock'])))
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
        self.assertEqual((self.listed(), lib.flow_key(M3), lib.flow_key(KNOB2)), ((b'drums', b''), NONE, NONE))
        lib.flow_hold(SHIFT, 0)
        self.drawn()

    def test_another_firmware_picked_while_a_page_is_open(self):
        """A computer picks an official firmware: the pages go on working, home then has no mods row and the row before it is
        selected; back to an Open-XY, the mods row is there again."""
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(2, 5)
        lib.flow_home(b'OP-XY 1.2.1', 0)
        self.assertEqual((lib.flow_key(M3), lib.flow_screen()), (REDRAW, MODS_PAGE))
        self.drawn()
        self.assertEqual((lib.flow_key(M1), lib.flow_screen()), (REDRAW, 0))
        gone = self.drawn()
        self.assertEqual((lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, CONTENT))  # the row shown selected
        lib.flow_key(M1)
        self.assertEqual(self.drawn(), gone)
        lib.flow_home(b'Open-XY 0.0.9', 0)
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, REDRAW, MODS_PAGE))
        self.assertEqual(self.state()[1], sorted([*ON, b'clock']))

    def test_a_newer_file_turns_nothing_and_a_damaged_one_starts_with_none_on(self):
        mods_example(self.lib, settings=mod_settings(['tide'], version=2))
        self.assertEqual(self.lib.flow_key(M3), REDRAW)
        self.assertEqual(self.state(), (0, [b'tide'], False, b"Open-XY's settings are from a newer version."))
        mods_example(self.lib, settings=b'[]')
        self.assertEqual(self.lib.flow_key(M3), REDRAW)
        self.assertEqual(self.state(), (0, [b'grit'], True, b''))

    def test_a_mod_without_a_version_shows_none(self):
        shown = []
        for version in '1.2.0', '0.0.0':  # 0.0.0: what Open-XY's tooling writes for none
            self.lib.flow_mods(b'', [(b'tide', mod_package('Tide', 'tide', 'synth', version))], b'', b'')
            self.drawn()
            lit = [x for x in range(310, P.WIDTH) for y in range(30, 48) if self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]]
            shown.append(max(lit) - min(lit))
        self.assertGreater(shown[0], shown[1] + 20)

    def test_256_mods_draw(self):
        files = [(b'm%03d' % i, mod_package('Mod %03d' % i, 'm%03d' % i, 'synth')) for i in range(256)]
        on = ['m%03d' % i for i in range(256)]
        self.lib.flow_mods(mod_settings(on), files, mod_status(dict.fromkeys(on, 0)), b'')
        first = self.drawn()
        self.assertEqual((self.lib.flow_turn(2, 255), self.state()[0], len(self.state()[1])), (REDRAW, 255, 256))
        self.assertNotEqual(self.drawn(), first)
