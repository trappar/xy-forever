"""Menu state machine + view on the host: actions and visible-row bounds."""

import unittest
from array import array
from pathlib import Path

import ui_preview as P
from ui_preview import shot

NONE, REDRAW, CONTINUE, SET_SETTING, _, _, UNDO_CHANGE, _, PICK_STARTUP, MARK_BASE, APPLY_STAY = range(
    11
)  # menu Action
MAIN, _, _, SETTINGS, SETTING, CONTENT, PACK, CHANGES_PAGE, SECTION, FIRMWARE_PAGE = range(10)  # Screen
PF_ON, PF_OURS, PF_UNAVAILABLE, PF_CHANGES, PF_MARKED = 1, 2, 4, 8, 16  # menu PackFlag
OP_NONE, OP_TOGGLE, OP_ALL, OP_DELETE, OP_KEEP = range(5)  # menu PackOp
PLAY, STOP, MINUS, PLUS, SHIFT, KNOB1, KNOB2 = 51, 52, 53, 54, 55, 10, 11
M1, M3, M4 = 6, 8, 9  # the buttons under the screen
FIRMWARE, CONTENT_ROW, MODS_ROW, CHANGES, SETTINGS_ROW = range(5)  # menu MainItem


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
        """home's row `index` (knob 1 from the top), then knob 1's push: the answer."""
        self.lib.flow_turn(1, -9)
        self.lib.flow_turn(1, index)
        return self.lib.flow_key(KNOB1)

    def test_device_pass_reads_home(self):
        """scripts/device/device_pass.py's home geometry is the one drawn: each row it reads selected alone, and a change the
        next boot makes (the content dot, the changes row's count) adds its orange mark to the rows' band."""
        import test_device_pass

        dp = test_device_pass.dp
        lib = self.lib
        lib.flow_start(1)
        lib.flow_home(b'Open-XY 0.0.9', 0, 0)
        lib.flow_turn(1, -9)
        for row in range(4):
            lib.flow_draw(self.fb, b'')
            rows = shot(dp, self.fb)
            self.assertEqual([r for r in range(dp.HOME_ROWS) if dp.row_selected(rows, r)], [row])
            lib.flow_turn(1, 1)
        lib.flow_turn(1, -9)
        lib.flow_draw(self.fb, b'')
        before = dp.accent_pixels(shot(dp, self.fb), dp.HOME_BAND)
        lib.flow_home(b'OP-XY 1.2.1', 1 << CONTENT_ROW, 1)
        lib.flow_draw(self.fb, b'')
        rows = shot(dp, self.fb)
        self.assertGreaterEqual(dp.accent_pixels(rows, dp.HOME_BAND), before + 20)  # a dot, the count
        self.assertTrue(dp.row_selected(rows, 0))

    def test_a_storage_wait_blinks_one_dot(self):
        """While storage starts, is checked or repaired, home shows one dot left of the header's text, orange and
        dim orange in turn (key_ui's wait phase, about every 0.5 s): the only pixels that change. No bar, no count."""
        lib = self.lib
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0)
        try:
            for view in (3, 4, 5, 7):  # starting, checking, repairing, trying again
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
                self.assertGreater(min(cols), 240, view)  # between the logo and the header's text
        finally:
            lib.flow_storage(1)
            lib.flow_wait_phase(0)

    def test_packs_not_read_have_no_count(self):
        """Storage is there, the packs are not read yet: home still says "checking storage", with its other rows as ever.
        Packs that can't be read: "can't read" on home, and the Content page does not say there are none."""
        lib = self.lib

        def drawn():
            lib.flow_draw(self.fb, b'')
            return bytes(memoryview(self.fb).cast('B'))

        size = len(bytes(memoryview(self.fb).cast('B'))) // (P.WIDTH * P.STRIDE)  # bytes a pixel

        def part(shot, top, bottom, columns):  # each column's pixels from top to bottom, whole
            at = [(P.WIDTH - 1 - x) * P.STRIDE for x in columns]
            return [shot[(c + top) * size : (c + bottom) * size] for c in at]

        header = lambda shot: part(shot, 0, 44, range(230, P.WIDTH))
        rows = lambda shot: part(shot, 44, P.STRIDE, range(P.WIDTH))
        list_rows = lambda shot: any(any(column) for column in part(shot, 28, 60, range(P.WIDTH)))

        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0)
        self.addCleanup(lib.flow_storage, 1)
        self.addCleanup(lib.flow_packs_wait, False)
        lib.flow_storage(4)
        checking = drawn()
        lib.flow_storage(1)
        ready = drawn()
        lib.flow_packs_wait(True)
        waits = drawn()
        self.assertEqual(header(waits), header(checking))
        self.assertEqual(rows(waits), rows(ready))
        lib.flow_packs_wait(False)
        facts = [b'', b'', b'']
        lib.flow_packs([], facts, b'', b'')
        none = drawn()
        lib.flow_packs([], facts, b'', b"Can't read content packs.")
        self.assertNotIn(rows(drawn()), (rows(none), rows(ready)))
        lib.flow_turn(1, 1)
        lib.flow_key(P.KNOB1)
        lib.flow_packs([], facts, b'', b"Can't read content packs.")
        failed = drawn()
        lib.flow_packs([], facts, b'', b'Another line')
        self.assertFalse(list_rows(failed))
        self.assertTrue(list_rows(drawn()))  # "no content packs yet"

    def test_the_marks_stack_to_the_left_in_every_header(self):
        """Battery, USB, MTP, SHIFT, from the right: one that is off leaves no gap, on home and on a page, each centred in the
        header. A page's detail and home's "storage unavailable" stand left of the last one; a storage wait has no marks at all.
        Drawn over the frame before, a frame is the same as on a clean screen."""
        lib = self.lib
        widths = {'battery': 28, 'usb': 30, 'mtp': 30, 'shift': 40}

        def lit(line, start, end=P.WIDTH):
            return {(x, y) for x in range(start, end) for y in range(line) if self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]}

        def show(on):
            lib.ui_chrome(b'v0.1.0', ('usb' in on) | ('mtp' in on) << 1, b'')
            lib.ui_battery(61 if 'battery' in on else -1, False)
            lib.flow_hold(P.SHIFT, int('shift' in on))
            lib.flow_draw(self.fb, b'')
            over = list(self.fb)
            self.fb[:] = array(self.fb.typecode, [0xFFFF]) * len(self.fb)
            lib.flow_draw(self.fb, b'')
            self.assertEqual(over, list(self.fb), on)
            return over

        def check(on, line, start):
            """The marks lit are on's, 4 px apart, the last ending at 476; the columns lit from start to the detail's end."""
            left, want = 480, set()
            for name in on:
                left -= widths[name] + 4
                want |= set(range(left, left + widths[name]))
            left = min(want, default=482)  # (none: the detail ends at 474)
            found = lit(line, left)
            self.assertEqual({x for x, _ in found}, want, on)
            if want:
                rows = [y for _, y in found]
                self.assertEqual((min(rows), max(rows)), ((line - 14) // 2, (line + 12) // 2), on)
            text = {x for x, _ in lit(line, start, left)}
            if text:
                self.assertIn(left - max(text), range(8, 12), on)
            return text

        sets = [[n for i, n in enumerate(widths) if bits >> i & 1] for bits in (15, 0, 9, 11, 8, 13, 2, 7, 4, 1, 14)]
        lib.flow_start(1)
        lib.flow_home(b'OP-XY 1.2.1', 0, 0)
        self.addCleanup(lib.ui_chrome, b'v0.1.0', 0, b'')
        self.addCleanup(lib.ui_battery, -1, False)
        self.addCleanup(lib.flow_storage, 1)
        for on in sets:
            show(on)
            self.assertFalse(check(on, 44, 230), on)
        for view in (3, 4, 5, 7):  # a wait: its text and dot alone, at the right edge
            lib.flow_storage(view)
            quiet = show([])
            self.assertTrue(check([], 44, 230))
            for on in sets:
                self.assertEqual(show(on), quiet, (view, on))
        lib.flow_storage(6)  # unavailable: it stays, so the marks do; no shift mark where it doesn't fit
        for on in sets:
            show(on)
            text = check(on[:3], 44, 230) if len(on) == 4 else check(on, 44, 230)
            self.assertGreaterEqual(min(text), 236, on)
        lib.flow_storage(1)
        show([])
        lib.flow_packs([(b'snaps', 3)], [b'', b'', b''], b'1,856 MiB free', b'')
        lib.flow_turn(1, 1)
        lib.flow_key(P.KNOB1)  # Content
        for on in sets:
            show(on)
            self.assertTrue(check(on, 26, 100), on)

    def test_every_screen_draws_and_actions_flow(self):
        self.lib.flow_start(1)
        self.drawn()
        self.assertEqual(self.lib.flow_key(M4), CONTINUE)  # m4 boots
        self.lib.flow_start(0)
        self.drawn()  # no library read yet
        self.assertEqual(self.lib.flow_key(M4), CONTINUE)

    def test_home_menu_has_no_uninstall_row(self):
        """Home is firmware, content, settings (changes only while there are some): knob 1 stops at both ends,
        the other knobs, - / +, PLAY and m1-m3 do nothing there."""
        self.lib.flow_start(1)
        self.assertEqual((self.lib.flow_turn(1, 2), self.lib.flow_selected()), (REDRAW, SETTINGS_ROW))
        self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_selected()), (NONE, SETTINGS_ROW))
        for key in (PLUS, MINUS, PLAY, STOP, M1, 7, 8, KNOB1 + 1):
            self.assertEqual(self.lib.flow_key(key), NONE, key)
        self.assertEqual(self.lib.flow_turn(2, -1), NONE)
        self.lib.flow_home(b'OP-XY 1.2.1', 1 << CONTENT_ROW, 2)  # two changes: the Changes row, before Settings
        self.assertEqual((self.lib.flow_turn(1, -1), self.lib.flow_selected()), (REDRAW, CHANGES))
        self.drawn()
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, CHANGES_PAGE))
        self.lib.flow_home(b'', 0, 0)

    def test_shift_shows_on_every_page(self):
        """SHIFT's press and release each draw the page: its mark, and only the labels of what it does (none on
        Firmware, Changes, Settings and Uninstall, whose m4 does nothing with SHIFT held)."""
        lib = self.lib

        def labels():
            lib.flow_draw(self.fb, b'')
            rows = P.pixels(self.fb)
            return any(any(row) for row in rows[196:]), sum(
                rows[y][x] for y in range(6, 20) for x in range(3 * 430, 3 * 476)
            )

        def firmware():
            lib.flow_startup(1)
            lib.flow_base_marks(0, 1 << 1)
            self.open_row(FIRMWARE)

        def changes():
            lib.flow_changes([(b'power-on', b'show menu', b'boot firmware')])
            self.open_row(2)

        def uninstall():
            self.open_row(2)
            lib.flow_turn(1, 9)
            lib.flow_turn(2, 9)
            lib.flow_key(KNOB2)
            lib.flow_uninstall_check(2)

        settings = lambda: self.open_row(2)
        section = lambda: (settings(), lib.flow_key(KNOB1))
        setting = lambda: (section(), lib.flow_key(KNOB1))
        for page in (firmware, changes, settings, section, setting, uninstall):
            with self.subTest(page=page):
                lib.flow_start(1)
                page()
                plain = labels()
                self.assertTrue(plain[0])
                self.assertEqual(lib.flow_hold(SHIFT, 1), REDRAW)
                held = labels()
                self.assertEqual((held[0], held[1] > plain[1]), (False, True))
                self.assertEqual((lib.flow_hold(SHIFT, 0), labels()), (REDRAW, plain))
                lib.flow_changes([])

    def test_home_and_settings_rows(self):
        """Home is firmware, content, mods (only while an Open-XY starts next), settings, Settings has no mods section,
        SHIFT + m4 does nothing without changes and applies them with some; every page still draws."""
        self.lib.flow_start(1)
        self.drawn()
        for row in (CONTENT_ROW, SETTINGS_ROW):
            self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_selected()), (REDRAW, row))
        self.lib.flow_turn(1, -9)
        self.lib.flow_home(b'Open-XY 0.0.9', 0, 0)
        self.drawn()
        for row in (CONTENT_ROW, MODS_ROW, SETTINGS_ROW):
            self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_selected()), (REDRAW, row))
        self.assertEqual((self.lib.flow_turn(1, -1), self.lib.flow_selected()), (REDRAW, MODS_ROW))
        self.lib.flow_hold(SHIFT, 1)
        self.assertEqual(self.lib.flow_key(M4), NONE)
        self.lib.flow_home(b'OP-XY 1.2.1', 1 << CONTENT_ROW, 1)
        self.drawn()
        self.assertEqual(self.lib.flow_key(M4), APPLY_STAY)
        self.lib.flow_home(b'OP-XY 1.2.1', 0, 0)
        self.lib.flow_hold(SHIFT, 0)
        self.lib.flow_turn(1, 1)
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, SETTINGS))
        self.drawn()
        self.assertEqual(self.lib.flow_turn(1, 3), REDRAW)  # start-up, usb, screen, about: four sections
        self.assertEqual(self.lib.flow_turn(1, 1), NONE)
        self.drawn()

    def test_settings_pages(self):
        """Settings is section . setting . value, a section's own page and a setting's own page (every value, the
        line on what the selected one does); the keys as tests/native/menu_test.cpp has them. Here: every page
        draws inside the visible rows with each value, and a newer record's line.
        Previews into XYF_SETTINGS_PREVIEW when set."""
        import os

        out = os.environ.get('XYF_SETTINGS_PREVIEW')

        def save(name):
            self.drawn()
            if out:
                Path(out).mkdir(parents=True, exist_ok=True)
                P.png(Path(out) / name, P.pixels(self.fb))

        self.lib.flow_start(1)
        self.lib.flow_settings(b'')
        self.lib.flow_settings_rows(1, 0, 0)
        self.assertEqual((self.open_row(3), self.lib.flow_screen()), (REDRAW, SETTINGS))  # Settings, the last row
        save('settings.png')
        for _ in range(4):  # start-up, usb, screen, about: each section's settings and their values
            for power_on in range(2):
                for usb in range(3):
                    self.lib.flow_settings_rows(power_on, usb, 0)
                    self.drawn()
            self.lib.flow_turn(1, 1)
        self.assertEqual(self.lib.flow_setting()[:2], (3, 5))  # about: its first fact (settings::info_version)
        save('settings-about.png')
        self.lib.flow_turn(1, -2)  # usb
        self.lib.flow_settings_rows(0, 0, 1)  # a newer record: the line says so
        save('settings-newer.png')
        self.lib.flow_settings_rows(0, 0, 0)
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, SECTION))
        save('section-usb.png')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, SETTING))  # usb mode's page
        for usb in range(3):
            self.lib.flow_settings_rows(0, usb, 0)
            self.drawn()
        self.lib.flow_settings_rows(0, 1, 0)
        save('setting-usb-mode.png')
        self.assertEqual((self.lib.flow_turn(1, 1), self.lib.flow_setting()[2:]), (SET_SETTING, (1 << 1, 2)))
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
        for _ in range(2):
            self.lib.flow_key(M1)
        self.assertEqual(self.lib.flow_screen(), MAIN)

    def test_content_page_and_a_packs_page(self):
        """Content is pack . on/off (a pack not made for the base grey, "-"; an orange dot where the next boot
        changes it), the disk free after the next boot in the header; knob 1's push opens a pack's page (its facts),
        knob 2 its on/off, SHIFT + m3 every pack, m4 the delete mark (the row then "delete", m4 its undo); m1
        back. The keys as
        tests/native/menu_test.cpp has them; here, that each screen draws inside the visible rows. Previews into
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
        self.lib.flow_packs([], [], b'2,116 MiB free', b'')
        save('content-empty.png')
        rows = [
            (b'snaps', PF_ON | PF_OURS),
            (b'Douglas Carr', PF_OURS | PF_ON | PF_CHANGES),  # a .tfw turned on: imported at the next boot
            (b'opxy_content_x_1_0_0.tfw', PF_OURS),  # its name not read yet
            (b'Old pack', PF_OURS | PF_UNAVAILABLE),
        ]
        facts = [b'34.2 MiB', b'1.0.0', b'TE']
        self.lib.flow_packs(rows, facts, b'1,856 MiB free', b'')
        self.assertEqual(self.lib.flow_turn(1, 1), REDRAW)
        save('content-list.png')
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (REDRAW, PACK))
        save('content-pack.png')
        self.assertEqual(self.lib.flow_key(KNOB2), REDRAW)
        self.assertEqual(self.lib.flow_pack_state()[1], OP_TOGGLE)
        self.lib.flow_pack_done()
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_turn(1, 2)), (REDRAW, REDRAW))  # the unavailable one
        self.lib.flow_packs(rows, [b'unknown', b'-', b'-'], b'1,856 MiB free', b'')
        self.assertEqual(self.lib.flow_turn(2, 1), REDRAW)
        self.assertEqual(
            self.lib.flow_pack_state()[1:], (OP_NONE, False, b"Can't read this pack: delete it, then add it again.")
        )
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
        self.assertEqual(self.lib.flow_key(M4), REDRAW)  # the mark at once, no band
        self.assertEqual(self.lib.flow_pack_state()[1:3], (OP_DELETE, False))
        self.lib.flow_pack_done()
        rows[3] = (rows[3][0], PF_OURS | PF_UNAVAILABLE | PF_MARKED | PF_CHANGES)  # saved: listed as marked
        self.lib.flow_packs(rows, facts, b'1,890 MiB free', b'')
        save('content-marked.png')
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_pack_state()[1]), (REDRAW, OP_KEEP))
        self.lib.flow_pack_done()
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_screen()), (REDRAW, MAIN))

    def test_content_values_stay_put_as_names_are_read(self):
        """A .tfw shows its file's name until read, then its pack's: the on/off column keeps the list's widest
        width (no jump left as names shorten) until the page reads the packs again."""

        def values():  # the values column's pixels, right of the widest list (220 px)
            self.drawn()
            return [row[3 * 230 : 3 * 330] for row in P.pixels(self.fb)[28:90]]

        long = [(b'opxy_content_douglas_carr_1_0_0.tfw', PF_OURS), (b'snaps', PF_OURS | PF_ON)]
        short = [(b'Douglas Carr', PF_OURS), (b'snaps', PF_OURS | PF_ON)]
        facts = [b'34.2 MiB', b'1.0.0', b'TE']
        self.lib.flow_start(1)
        self.assertEqual(self.open_row(CONTENT_ROW), REDRAW)
        self.lib.flow_packs(long, facts, b'1,856 MiB free', b'')
        wide = values()
        self.lib.flow_packs(short, facts, b'1,856 MiB free', b'')
        self.assertEqual(values(), wide)  # read: the names shorter, the values where they were
        self.lib.flow_key(M1)
        self.assertEqual(self.open_row(CONTENT_ROW), REDRAW)  # opened again: read again, packed to the names
        self.drawn()
        self.lib.flow_packs(short, facts, b'1,856 MiB free', b'')
        self.assertNotEqual(values(), wide)

    def test_uninstall_page_names_the_os_it_restores(self):
        """As the uninstall's own check found it (a damaged OS 1.2.1 entry: the previous one); before it ends,
        OS 1.2.1 when the library has it, else the previous entry by name."""
        self.lib.flow_start(1)
        self.assertEqual(self.lib.flow_uninstall_restores(1, 0), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_uninstall_restores(0, 0), b'Open-XY 0.0.8')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 1), b'...')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 3), b'the OS before XY Forever')
        self.assertEqual(self.lib.flow_uninstall_restores(0, 2), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 5), b'the OS in the upgrade folder')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 6), b'OP-XY 1.2.1')

    def test_a_firmware_from_the_host_shows_its_name_only(self):
        """A firmware added from the host (kind custom) carries the image's hash as its version: its name alone shows. An
        official or Open-XY entry keeps its version."""
        self.lib.flow_start(1)
        self.assertEqual(self.lib.flow_previous_text('Memory layout', '9374afeec8d8', 4), b'Memory layout')
        self.assertEqual(self.lib.flow_previous_text('OP-XY', '1.2.1', 1), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_previous_text('Open-XY', '0.0.8', 2), b'Open-XY 0.0.8')

    def test_firmware_rows_the_next_boot_changes(self):
        """A firmware picked since the last boot, one waiting for its import and one marked for deletion each add an
        orange dot (the last two their orange word too); the firmware the last boot started has none."""
        import test_device_pass

        lib, dp = self.lib, test_device_pass.dp

        def orange():
            lib.flow_draw(self.fb, b'')
            return dp.accent_pixels(shot(dp, self.fb), (30, 160))

        lib.flow_start(1)
        lib.flow_startup(1)
        self.assertEqual((self.open_row(FIRMWARE), orange()), (REDRAW, 0))
        lib.flow_startup(2)
        dot = orange()
        self.assertGreater(dot, 10)
        lib.flow_startup(1)
        lib.flow_base_marks(1 << 2, 0)
        self.assertGreater(orange(), 2 * dot)
        lib.flow_base_marks(0, 0)
        lib.flow_pending(2)
        self.assertGreater(orange(), 2 * dot)

    def test_the_firmware_header_shows_the_selected_ones_size(self):
        """Right of the title, as Content's header draws the same text; nothing when it is not known."""
        lib = self.lib

        def header():
            lib.flow_draw(self.fb, b'')
            return [line[3 * 200 :] for line in P.pixels(self.fb)[:26]]

        lib.flow_start(1)
        self.open_row(FIRMWARE)
        shown = {}
        for kib, text in (2318, b'2.2 MiB'), (812, b'812 KiB'), (65535, b'63.9 MiB'), (0, b''):
            lib.flow_image(1, kib)
            shown[text] = header()
        lib.flow_image(2, 812)
        lib.flow_turn(1, 1)
        self.assertEqual(header(), shown[b'812 KiB'])
        lib.flow_start(1)
        self.open_row(CONTENT_ROW)
        for text, drawn in shown.items():
            lib.flow_packs([], [], text, b'')
            self.assertEqual(header(), drawn, text)

    def test_firmware_delete_mark(self):
        """m4 on a Firmware row asks the caller to mark it for deletion, or to take the mark away (it says why a firmware
        stays); a marked row shows "delete" and m4 "undo", and neither knob picks it."""
        self.lib.flow_start(1)
        self.lib.flow_startup(1)  # OP-XY 1.2.1 is the startup firmware
        self.assertEqual(self.open_row(FIRMWARE), REDRAW)
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_entry()), (MARK_BASE, 1))  # the caller refuses it
        self.lib.flow_base_note(b'OP-XY 1.2.1 stays: uninstall needs it.')
        self.drawn()
        self.lib.flow_turn(1, 1)  # OP-XY 1.2.5: m4 can mark it
        self.assertEqual(self.lib.flow_base_note_now(), b'')  # a key: the line goes
        self.lib.flow_base_marks(0, 1 << 2)
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_entry()), (MARK_BASE, 2))
        self.lib.flow_base_marks(1 << 2, 0)  # marked: the next boot deletes it
        self.drawn()
        self.assertEqual(self.lib.flow_key(KNOB2), REDRAW)  # not picked
        self.assertEqual(self.lib.flow_base_note_now(), b'Deleted at the next boot: m4 undoes it.')
        self.assertEqual(self.lib.flow_key(KNOB1), REDRAW)  # nor by knob 1's push
        self.assertEqual((self.lib.flow_key(M4), self.lib.flow_entry()), (MARK_BASE, 2))  # the undo
        self.lib.flow_base_marks(0, 1 << 2)
        self.assertEqual((self.lib.flow_key(KNOB2), self.lib.flow_key(KNOB1)), (PICK_STARTUP, PICK_STARTUP))

    def test_firmware_and_changes_pages(self):
        """Firmware is the bases with their status (a check mark on the startup one, "delete" or "can't boot"; the line: why a key
        did nothing); Changes is change . new value, holding m4 undoes a row (the band), a row that can't be undone here says
        why at m4's press. The keys as tests/native/menu_test.cpp has them; here, that each screen draws inside the
        visible rows. Previews into XYF_FIRMWARE_PREVIEW when set."""
        import os

        out = os.environ.get('XYF_FIRMWARE_PREVIEW')

        def save(name):
            self.drawn()
            if out:
                Path(out).mkdir(parents=True, exist_ok=True)
                P.png(Path(out) / name, P.pixels(self.fb))

        self.lib.flow_start(1)
        self.lib.flow_startup(1)  # OP-XY 1.2.1 is the startup firmware
        self.assertEqual((self.open_row(FIRMWARE), self.lib.flow_screen()), (REDRAW, FIRMWARE_PAGE))
        save('firmware.png')
        self.lib.flow_startup(2)  # 1.2.5 picked: it is the startup firmware
        self.assertEqual((self.lib.flow_key(M1), self.open_row(FIRMWARE)), (REDRAW, REDRAW))
        self.assertEqual(self.lib.flow_base_selected(), 1)  # the startup one selected
        save('firmware-switch.png')
        drawn = bytes(self.fb)
        self.lib.flow_item_flags(2, 8)  # its content replaced by a mod set's: still boots (ready)
        self.drawn()
        self.assertEqual(bytes(self.fb), drawn)
        self.lib.flow_item_flags(2, 0)  # no os.ldr: can't boot
        self.drawn()
        self.assertNotEqual(bytes(self.fb), drawn)
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_screen()), (NONE, FIRMWARE_PAGE))  # not picked
        self.lib.flow_item_flags(2, 1)
        self.assertEqual((self.lib.flow_key(KNOB1), self.lib.flow_picked()), (PICK_STARTUP, 2))  # knob 1's push picks
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_screen()), (REDRAW, MAIN))
        rows = [
            (b'firmware', b'OP-XY 1.2.5', b''),
            (b'Douglas Carr', b'delete', b' is kept.'),
            (b'Acid Rain', b'on', b' stays off.'),
            (b'screen saver', b'off', b' stays 5 min.'),
        ]
        self.lib.flow_changes(rows)
        self.assertEqual((self.open_row(CHANGES - 1), self.lib.flow_screen()), (REDRAW, CHANGES_PAGE))
        save('changes.png')
        self.assertEqual(self.lib.flow_key(M4), UNDO_CHANGE)  # the base: the caller says why
        self.assertEqual(self.lib.flow_change_state(), (0, 0, False))
        self.lib.flow_turn(1, 2)
        self.assertEqual(self.lib.flow_key(M4), UNDO_CHANGE)  # a press, no hold band
        self.assertEqual(self.lib.flow_change_state(), (2, 2, False))
        self.lib.flow_changes([])  # the last one undone: the page says so
        save('changes-empty.png')
        self.assertEqual((self.lib.flow_key(M1), self.lib.flow_screen()), (REDRAW, MAIN))


if __name__ == '__main__':
    unittest.main()
