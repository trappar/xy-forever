"""Menu state machine + view on the host: actions and visible-row bounds."""

import unittest
from pathlib import Path

import ui_preview as P
from ui_preview import shot

NONE, REDRAW, CONTINUE, SAFE_MODE, RESTORE, OPEN_MODS, SET_SETTING, _, _, UNDO_CHANGE, _, PICK_BASE, MARK_BASE = range(
    13
)
MAIN, _, HOME_EMPTY, SETTINGS, SETTING, CONTENT, PACK, CHANGES_PAGE, SECTION, FIRMWARE_PAGE, BASE = range(11)  # Screen
PF_ON, PF_OURS, PF_UNAVAILABLE, PF_CHANGES, PF_MARKED = 1, 2, 4, 8, 16  # xyf_menu PackFlag
OP_NONE, OP_TOGGLE, OP_ALL, OP_DELETE, OP_KEEP = range(5)  # xyf_menu PackOp
PLAY, STOP, MINUS, PLUS, SHIFT, KNOB1, KNOB2 = 51, 52, 53, 54, 55, 10, 11
M1, M3, M4 = 6, 8, 9  # #187: the buttons under the screen
FIRMWARE, CONTENT_ROW, MODS, CHANGES, SETTINGS_ROW = range(5)  # xyf_menu MainItem (#187)


class UiFlowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def drawn(self):
        self.lib.flow_draw(self.fb, b'status')
        hidden = sum(
            1 for c in range(P.WIDTH) for y in range(P.HEIGHT, P.STRIDE) if self.fb[(P.WIDTH - 1 - c) * P.STRIDE + y]
        )
        self.assertEqual(hidden, 0)

    def open_row(self, index):
        """#187: home's row `index` (knob 1 from the top), then knob 1's push: the answer."""
        self.lib.flow_turn(1, -9)
        self.lib.flow_turn(1, index)
        return self.lib.flow_key(KNOB1)

    def shift_m4(self):
        self.lib.flow_hold(SHIFT, 1)
        answer = self.lib.flow_key(M4)
        self.lib.flow_hold(SHIFT, 0)
        return answer

    def test_device_pass_reads_home(self):
        """scripts/device_pass.py's home geometry is the one drawn: each row it reads selected alone, and a change the
        next boot makes (the mods dot, the changes row's count) adds its orange mark to the rows' band."""
        import test_device_pass

        dp = test_device_pass.dp
        lib = self.lib
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
        lib.flow_turn(1, -9)
        for row in range(4):
            lib.flow_draw(self.fb, b'')
            self.assertEqual([r for r in range(dp.HOME_ROWS) if dp.row_selected(shot(dp, self.fb), r)], [row])
            lib.flow_turn(1, 1)
        lib.flow_turn(1, -9)
        lib.flow_draw(self.fb, b'')
        before = dp.accent_pixels(shot(dp, self.fb), dp.HOME_BAND)
        lib.flow_home(b'OP-XY 1.2.1', 1, 1 << MODS, 1)
        lib.flow_draw(self.fb, b'')
        rows = shot(dp, self.fb)
        self.assertGreaterEqual(dp.accent_pixels(rows, dp.HOME_BAND), before + dp.MARK_PIXELS)
        self.assertTrue(dp.row_selected(rows, 0))

    def test_a_storage_wait_blinks_one_dot(self):
        """#418: while storage starts, is checked or repaired, home shows one dot left of the header's text, orange and
        dim orange in turn (key_ui's wait phase, about every 0.5 s): the only pixels that change. No bar, no count."""
        lib = self.lib
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
        try:
            for view in (3, 4, 5):  # starting, checking, repairing
                lib.flow_storage(view)
                shots = []
                for phase in (0, 1):
                    lib.flow_wait_phase(phase)
                    lib.flow_draw(self.fb, b'')
                    shots.append(list(self.fb))
                changed = [i for i, (a, b) in enumerate(zip(*shots)) if a != b]
                self.assertEqual(len(changed), 32, view)  # the dot: 6 x 6 less its 4 corners
                self.assertEqual({shots[0][i] for i in changed}, {0xFCC3}, view)  # tone::accent
                cols = {P.WIDTH - 1 - i // P.STRIDE for i in changed}
                self.assertGreater(min(cols), 300, view)  # top right, beside the header's text
        finally:
            lib.flow_storage(1)
            lib.flow_wait_phase(0)

    def test_every_screen_draws_and_actions_flow(self):
        self.lib.flow_start(1)
        self.drawn()
        self.assertEqual(self.lib.flow_key(M4), CONTINUE)  # #187: m4 boots
        self.assertEqual(self.shift_m4(), REDRAW)
        self.drawn()  # no setup saved: the line says why
        self.lib.flow_safe(b'Boot without mods', 0)
        self.assertEqual((self.shift_m4(), self.lib.flow_screen()), (SAFE_MODE, MAIN))  # #197: at once
        self.lib.flow_safe(b'Restore Open-XY (2 mods)', 1)
        self.drawn()
        self.assertEqual(self.shift_m4(), RESTORE)
        self.lib.flow_safe(b'', 0)
        self.assertEqual(self.open_row(MODS), OPEN_MODS)
        self.lib.flow_start(0)
        self.drawn()  # built-in only
        self.assertEqual(self.lib.flow_key(M4), CONTINUE)
        self.lib.flow_start(2)
        self.drawn()  # nothing bootable: home is firmware ("none") and settings
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_screen()), (REDRAW, HOME_EMPTY))
        self.drawn()
        self.assertEqual((self.open_row(1), self.lib.flow_screen()), (REDRAW, SETTINGS))
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_screen()), (REDRAW, HOME_EMPTY))

    def test_safe_mode_has_no_confirm_screen(self):
        """#197: Boot without mods acts at once (#187: SHIFT + m4): no screen but home is ever shown for it, whatever
        keys follow."""
        self.lib.flow_start(1)
        self.lib.flow_safe(b'Boot without mods', 0)
        for answer in (self.shift_m4(), self.lib.flow_key(PLUS), self.lib.flow_key(STOP), self.shift_m4()):
            self.assertIn(answer, (SAFE_MODE, NONE))
            self.assertEqual(self.lib.flow_screen(), MAIN)
        self.drawn()

    def test_home_menu_has_no_uninstall_row(self):
        """#187: home is firmware, content, mods, settings (changes only while there are some): knob 1 stops at both
        ends, the other knobs, - / +, PLAY and m1-m3 do nothing there."""
        self.lib.flow_start(1)
        self.assertEqual((self.lib.flow_turn(1, 3), self.lib.flow_selected()), (REDRAW, SETTINGS_ROW))
        self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_selected()), (NONE, SETTINGS_ROW))
        for key in (PLUS, MINUS, PLAY, STOP, M1, 7, 8, KNOB1 + 1):
            self.assertEqual(self.lib.flow_key(key), NONE, key)
        self.assertEqual(self.lib.flow_turn(2, -1), NONE)
        self.lib.flow_home(b'OP-XY 1.2.1', 3, 1 << MODS, 2)  # two changes: the Changes row, before Settings
        self.assertEqual((self.lib.flow_turn(1, -1), self.lib.flow_selected()), (REDRAW, CHANGES))
        self.drawn()
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, CHANGES_PAGE))
        self.lib.flow_home(b'', 0xFFFFFFFF, 0, 0)

    def test_mods_off_home_and_settings(self):
        """#393: mods off: home is firmware, content, settings (knob 1 never stops on a Mods row), Settings has no mods
        section, SHIFT + m4 does nothing; every page still draws."""
        self.lib.flow_start(1)
        self.lib.flow_mods_off()
        self.drawn()
        self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_selected()), (REDRAW, CONTENT_ROW))
        self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_selected()), (REDRAW, SETTINGS_ROW))
        self.assertEqual((self.lib.flow_turn(1, -1), self.lib.flow_selected()), (REDRAW, CONTENT_ROW))
        self.lib.flow_hold(SHIFT, 1)
        self.assertEqual(self.lib.flow_key(M4), NONE)
        self.lib.flow_hold(SHIFT, 0)
        self.lib.flow_turn(1, 1)
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, SETTINGS))
        self.drawn()
        self.assertEqual(self.lib.flow_turn(1, 3), REDRAW)  # start-up, usb, screen, about: four sections
        self.assertEqual(self.lib.flow_turn(1, 1), NONE)
        self.drawn()

    def test_settings_pages(self):
        """#187: Settings is section . setting . value, a section's own page and a setting's own page (every value, the
        line on what the selected one does); the keys as tests/native/xyf_menu_test.cpp has them. Here: every page
        draws inside the visible rows with each value, Mod memory's states and pending dot, and a newer record's line.
        Previews into XYF_SETTINGS_PREVIEW when set."""
        import os

        out = os.environ.get('XYF_SETTINGS_PREVIEW')

        def save(name):
            self.drawn()
            if out:
                Path(out).mkdir(parents=True, exist_ok=True)
                P.png(Path(out) / name, P.pixels(self.fb))

        STANDARD, EXPANDED = 2, 3
        self.lib.flow_start(1)
        self.lib.flow_settings(STANDARD, 0, b'')
        self.lib.flow_settings_rows(1, 0, 0)
        self.assertEqual((self.open_row(3), self.lib.flow_screen()), (REDRAW, SETTINGS))  # Settings, the last row
        save('settings.png')
        for _ in range(5):  # start-up, usb, screen, mods, about: each section's settings and their values
            for power_on in range(2):
                for usb in range(3):
                    self.lib.flow_settings_rows(power_on, usb, 0)
                    self.drawn()
            self.lib.flow_turn(1, 1)
        self.assertEqual(self.lib.flow_setting()[:2], (4, 5))  # about: its first fact (settings::info_version)
        save('settings-about.png')
        self.lib.flow_turn(1, -1)  # mods: Mod memory in each state, pending or not (the dot)
        for memory in range(4):
            for pending in (0, 1):
                self.lib.flow_settings(memory, pending, b'')
                self.drawn()
        self.lib.flow_settings(EXPANDED, 1, b'')
        save('settings-memory-pending.png')
        self.assertEqual((self.lib.flow_turn(3, -1), self.lib.flow_setting()[2:]), (SET_SETTING, (0, 0)))
        self.lib.flow_settings(STANDARD, 0, b'')
        self.lib.flow_turn(1, -2)  # usb
        self.lib.flow_settings_rows(0, 0, 1)  # a newer record: the line says so
        save('settings-newer.png')
        self.lib.flow_settings_rows(0, 0, 0)
        self.lib.flow_settings(STANDARD, 0, b'')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, SECTION))
        save('section-usb.png')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, SETTING))  # usb mode's page
        for usb in range(3):
            self.lib.flow_settings_rows(0, usb, 0)
            self.drawn()
        self.lib.flow_settings_rows(0, 1, 0)
        save('setting-usb-mode.png')
        self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_setting()[2:]), (SET_SETTING, (2, 2)))
        for _ in range(2):
            self.lib.flow_key(M1)
        self.assertEqual(self.lib.flow_screen(), SETTINGS)
        self.lib.flow_turn(1, 1)  # screen: the saver's page, each value
        self.assertEqual((self.lib.flow_key(KNOB1 + 1), self.lib.flow_screen()), (REDRAW, SETTING))
        for power_on in range(2):
            for usb in range(3):
                self.lib.flow_settings_rows(power_on, usb, 0)
                self.drawn()
        save('setting-screen-saver.png')
        self.lib.flow_key(M1)
        self.lib.flow_turn(1, 1)  # mods: Mod memory's page, pending
        self.lib.flow_key(KNOB1 + 1)
        self.lib.flow_settings(EXPANDED, 1, b'')
        save('setting-mod-memory.png')
        self.lib.flow_settings(0, 0, b'')  # not known yet: "checking"
        self.drawn()
        self.lib.flow_settings(STANDARD, 0, b'')
        for _ in range(2):
            self.lib.flow_key(M1)
        self.assertEqual(self.lib.flow_screen(), MAIN)

    def test_content_page_and_a_packs_page(self):
        """#187: Content is pack . on/off (a pack not made for the base grey, "-"; an orange dot where the next boot
        changes it), the disk free after the next boot in the header; knob 1's push opens a pack's page (its facts),
        knob 2 its on/off, SHIFT + m3 every pack, m4 the delete mark (#413: the row then "delete", m4 its undo); m1
        back. The keys as
        tests/native/xyf_menu_test.cpp has them; here, that each screen draws inside the visible rows. Previews into
        XYF_CONTENT_PREVIEW when set."""
        import os

        out = os.environ.get('XYF_CONTENT_PREVIEW')

        def save(name):
            self.drawn()
            if out:
                Path(out).mkdir(parents=True, exist_ok=True)
                P.png(Path(out) / name, P.pixels(self.fb))

        self.lib.flow_start(1)
        self.assertEqual((self.open_row(CONTENT_ROW), self.lib.flow_screen()), (REDRAW, CONTENT))
        save('content-reading.png')
        self.lib.flow_packs([], [], b'2116.3 MiB free', b'')
        save('content-empty.png')
        rows = [
            (b'snaps', PF_ON | PF_OURS),
            (b'Douglas Carr', PF_OURS | PF_ON | PF_CHANGES),  # a .tfw turned on: imported at the next boot
            (b'opxy_content_x_1_0_0.tfw', PF_OURS),  # its name not read yet
            (b'Old pack', PF_OURS | PF_UNAVAILABLE),
        ]
        facts = [b'34.2 MiB', b'official firmware', b'1.0.0', b'TE']
        self.lib.flow_packs(rows, facts, b'1856.0 MiB free', b'')
        self.assertEqual(self.lib.flow_turn(1, 1), REDRAW)
        save('content-list.png')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, PACK))
        save('content-pack.png')
        self.assertEqual(self.lib.flow_key(KNOB2), REDRAW)
        self.assertEqual(self.lib.flow_pack_state()[1], OP_TOGGLE)
        self.lib.flow_pack_done()
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_turn(1, 2)), (REDRAW, REDRAW))  # the unavailable one
        self.lib.flow_packs(rows, [b'unknown', b'unknown', b'-', b'-'], b'1856.0 MiB free', b'')
        self.assertEqual(self.lib.flow_turn(2, 1), REDRAW)
        self.assertEqual(self.lib.flow_pack_state()[1:], (OP_NONE, False, b'Not made for this firmware.'))
        save('content-refused.png')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_turn(1, 2)), (REDRAW, REDRAW))
        save('content-pack-unavailable.png')
        self.assertEqual(self.lib.flow_key(M1), REDRAW)
        self.lib.flow_hold(SHIFT, 1)
        save('content-shift.png')
        self.lib.flow_key(M3)  # SHIFT + m3: every pack
        self.assertEqual(self.lib.flow_pack_state()[1], OP_ALL)
        self.lib.flow_pack_done()
        self.lib.flow_hold(SHIFT, 0)
        self.assertEqual(self.lib.flow_key(M4), REDRAW)  # #413: the mark at once, no band
        self.assertEqual(self.lib.flow_pack_state()[1:3], (OP_DELETE, False))
        self.lib.flow_pack_done()
        rows[3] = (rows[3][0], PF_OURS | PF_UNAVAILABLE | PF_MARKED | PF_CHANGES)  # saved: listed as marked
        self.lib.flow_packs(rows, facts, b'1890.2 MiB free', b'')
        save('content-marked.png')
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_pack_state()[1]), (REDRAW, OP_KEEP))
        self.lib.flow_pack_done()
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_screen()), (REDRAW, MAIN))

    def test_content_values_stay_put_as_names_are_read(self):
        """#416: a .tfw shows its file's name until read, then its pack's: the on/off column keeps the list's widest
        width (no jump left as names shorten) until the page reads the packs again."""

        def values():  # the values column's pixels, right of the widest list (220 px)
            self.drawn()
            return [row[3 * 230 : 3 * 330] for row in P.pixels(self.fb)[28:90]]

        long = [(b'opxy_content_douglas_carr_1_0_0.tfw', PF_OURS), (b'snaps', PF_OURS | PF_ON)]
        short = [(b'Douglas Carr', PF_OURS), (b'snaps', PF_OURS | PF_ON)]
        facts = [b'34.2 MiB', b'official firmware', b'1.0.0', b'TE']
        self.lib.flow_start(1)
        self.assertEqual(self.open_row(CONTENT_ROW), REDRAW)
        self.lib.flow_packs(long, facts, b'1856.0 MiB free', b'')
        wide = values()
        self.lib.flow_packs(short, facts, b'1856.0 MiB free', b'')
        self.assertEqual(values(), wide)  # read: the names shorter, the values where they were
        self.lib.flow_key(M1)
        self.assertEqual(self.open_row(CONTENT_ROW), REDRAW)  # opened again: read again, packed to the names
        self.drawn()
        self.lib.flow_packs(short, facts, b'1856.0 MiB free', b'')
        self.assertNotEqual(values(), wide)

    def test_uninstall_page_names_the_os_it_restores(self):
        """#417: as the uninstall's own check found it (a damaged OS 1.2.1 entry: the previous one); before it ends,
        OS 1.2.1 when the library has it, else the previous entry by name."""
        self.lib.flow_start(1)
        self.assertEqual(self.lib.flow_uninstall_restores(1, 0), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_uninstall_restores(0, 0), b'Open-XY 0.0.8')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 1), b'...')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 3), b'previous OS')
        self.assertEqual(self.lib.flow_uninstall_restores(0, 2), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 4), b'no OS found')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 5), b'official firmware')

    def test_a_firmware_from_the_host_shows_its_name_only(self):
        """A firmware added from the host (kind user) carries the image's hash as its version: its name alone shows. An
        official or Open-XY entry keeps its version."""
        self.lib.flow_start(1)
        self.assertEqual(self.lib.flow_previous_text('Memory layout', '9374afeec8d8', 4), b'Memory layout')
        self.assertEqual(self.lib.flow_previous_text('OP-XY', '1.2.1', 1), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_previous_text('Open-XY', '0.0.8', 2), b'Open-XY 0.0.8')

    def test_firmware_delete_mark(self):
        """m4 on a Firmware row asks the caller to mark it for deletion, or to take the mark away (it says why a firmware
        stays); a marked row shows "delete" with its dot and m4 "undo", and knob 2 does not pick it."""
        self.lib.flow_start(1)
        self.lib.flow_bases(1, 1, 0)  # OP-XY 1.2.1 runs and boots next
        self.assertEqual(self.open_row(FIRMWARE), REDRAW)
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_entry()), (MARK_BASE, 1))  # the caller refuses it
        self.lib.flow_base_note(b'OP-XY 1.2.1 stays: uninstall and mods need it.')
        self.drawn()
        self.lib.flow_turn(1, 1)  # OP-XY 1.2.5: m4 can mark it
        self.assertEqual(self.lib.flow_base_note_now(), b'')  # a key: the line goes
        self.lib.flow_base_marks(0, 1 << 2)
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_entry()), (MARK_BASE, 2))
        self.lib.flow_base_marks(1 << 2, 0)  # marked: the next boot deletes it
        self.drawn()
        self.assertEqual(self.lib.flow_key(KNOB2), REDRAW)  # not picked
        self.assertEqual(self.lib.flow_base_note_now(), b'Deleted at the next boot: m4 undoes it.')
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_entry()), (MARK_BASE, 2))  # the undo
        self.lib.flow_base_marks(0, 1 << 2)
        self.assertEqual(self.lib.flow_key(KNOB2), PICK_BASE)

    def test_firmware_and_changes_pages(self):
        """#187: Firmware is base . running / boots next (the line: what the next base turns off), a base's own page its
        facts; Changes is change . new value, holding m4 undoes a row (the band), a row that can't be undone here says
        why at m4's press. The keys as tests/native/xyf_menu_test.cpp has them; here, that each screen draws inside the
        visible rows. Previews into XYF_FIRMWARE_PREVIEW when set."""
        import os

        out = os.environ.get('XYF_FIRMWARE_PREVIEW')

        def save(name):
            self.drawn()
            if out:
                Path(out).mkdir(parents=True, exist_ok=True)
                P.png(Path(out) / name, P.pixels(self.fb))

        self.lib.flow_start(1)
        self.lib.flow_bases(1, 1, 0)  # one base: running, boots next
        self.assertEqual((self.open_row(FIRMWARE), self.lib.flow_screen()), (REDRAW, FIRMWARE_PAGE))
        save('firmware.png')
        self.lib.flow_bases(2, 1, 3)  # 1.2.5 picked (#188): it boots next, 3 add-ons turn off
        self.assertEqual((self.lib.flow_key(M1), self.open_row(FIRMWARE)), (REDRAW, REDRAW))
        self.assertEqual(self.lib.flow_base_state(), (1, 0))  # the one that boots next selected
        save('firmware-switch.png')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, BASE))
        self.assertEqual((self.lib.flow_turn(1, 2), self.lib.flow_base_state()), (REDRAW, (1, 2)))
        save('firmware-base.png')
        drawn = bytes(self.fb)
        self.lib.flow_item_flags(2, 8)  # its content replaced by a mod set's: still boots (ready)
        self.drawn()
        self.assertEqual(bytes(self.fb), drawn)
        self.lib.flow_item_flags(2, 0)  # no os.ldr: can't boot
        self.drawn()
        self.assertNotEqual(bytes(self.fb), drawn)
        self.lib.flow_item_flags(2, 1)
        self.assertEqual([self.lib.flow_key(M1) for _ in range(2)], [REDRAW, REDRAW])
        self.assertEqual(self.lib.flow_screen(), MAIN)
        rows = [
            (b'firmware', b'OP-XY 1.2.5', b''),
            (b'Douglas Carr', b'delete', b' is kept.'),
            (b'Acid Rain', b'on', b' stays off.'),
            (b'mod memory', b'4 MiB', b' stays 2 MiB.'),
        ]
        self.lib.flow_changes(rows)
        self.assertEqual((self.open_row(CHANGES), self.lib.flow_screen()), (REDRAW, CHANGES_PAGE))
        save('changes.png')
        self.assertEqual(self.lib.flow_key(M4), UNDO_CHANGE)  # the base: the caller says why
        self.assertEqual(self.lib.flow_change_state(), (0, 0, False))
        self.lib.flow_turn(1, 2)
        self.assertEqual(self.lib.flow_key(M4), UNDO_CHANGE)  # #413: a press, no hold band
        self.assertEqual(self.lib.flow_change_state(), (2, 2, False))
        self.lib.flow_changes([])  # the last one undone: the page says so
        save('changes-empty.png')
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_screen()), (REDRAW, MAIN))


if __name__ == '__main__':
    unittest.main()
