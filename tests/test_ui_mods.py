"""The menu's Mods page and a mod's own page on the host: the keys, what they turn, every state drawn."""

import unittest

import ui_preview as P
from ui_preview import KNOB1, KNOB2, M1, M4, mod_package, mod_settings, mod_status, mods_example

NONE, REDRAW = 0, 1  # menu Action
CONTENT, MODS_PAGE, MOD = 5, 11, 12  # menu Screen
ON = [b'bus', b'loose', b'paper', b'quiet', b'tide']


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

    def test_keys(self):
        lib = self.lib
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_turn(2, 1), lib.flow_key(KNOB2)), (NONE, NONE, NONE))  # reading
        mods_example(lib)
        self.assertEqual(self.state(), (0, ON, False, b''))
        self.assertEqual(lib.flow_turn(2, 1), REDRAW)  # a damaged file can't be turned on
        self.assertEqual(self.state(), (0, ON, False, b'The file is damaged.'))
        self.assertEqual((lib.flow_turn(2, -1), lib.flow_turn(1, -1)), (NONE, NONE))  # off already; the first row
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_turn(2, 1)), (REDRAW, REDRAW))
        self.assertEqual(self.state(), (1, sorted([*ON, b'grit']), True, b''))
        self.assertEqual((lib.flow_turn(2, 1), lib.flow_key(M4), lib.flow_turn(3, 1)), (NONE, NONE, NONE))
        self.assertEqual((lib.flow_key(KNOB2), self.state()[1]), (REDRAW, ON))
        self.assertEqual((lib.flow_turn(1, 20), self.state()[0]), (NONE, 8))  # the last row
        self.assertEqual((lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, MOD))
        self.assertEqual((lib.flow_key(KNOB2), len(self.state()[1])), (REDRAW, 6))
        self.assertEqual((lib.flow_turn(1, 1), lib.flow_key(KNOB2), lib.flow_turn(2, -1)), (REDRAW, NONE, NONE))
        self.assertEqual((lib.flow_key(M1), lib.flow_screen(), self.state()[0]), (REDRAW, MODS_PAGE, 8))
        self.assertEqual((lib.flow_key(M1), lib.flow_screen()), (REDRAW, 0))

    def test_another_firmware_picked_while_a_page_is_open(self):
        """A computer picks an official firmware: the pages go on working, home then has no mods row and the row before it is
        selected; back to an Open-XY, the mods row is there again."""
        lib = self.lib
        mods_example(lib)
        lib.flow_turn(1, 1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0)
        self.assertEqual((lib.flow_turn(2, 1), lib.flow_key(KNOB1), lib.flow_screen()), (REDRAW, REDRAW, MOD))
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
        self.lib.flow_turn(1, 1)
        self.assertEqual(self.lib.flow_turn(2, 1), REDRAW)
        self.assertEqual(self.state(), (1, [b'tide'], False, b"Open-XY's settings are from a newer version."))
        mods_example(self.lib, settings=b'[]')
        self.assertEqual(self.lib.flow_turn(2, 1), REDRAW)
        self.assertEqual(self.state(), (1, [b'grit'], True, b''))

    def test_a_mod_without_a_version_has_no_row_for_it(self):
        pages = []
        for version, turns in ('1.2.0', 2), ('0.0.0', 1):  # 0.0.0: what Open-XY's tooling writes for none
            self.lib.flow_mods(b'', [(b'tide', mod_package('Tide', 'tide', 'synth', version))], b'', b'')
            self.lib.flow_key(KNOB1)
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
        self.assertEqual((self.lib.flow_turn(1, 255), self.state()[0], len(self.state()[1])), (REDRAW, 255, 256))
        self.assertNotEqual(self.drawn(), first)
