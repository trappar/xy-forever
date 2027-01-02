"""Menu state machine + view on the host: actions and visible-row bounds."""

import unittest
from array import array

import ui_preview as P
from ui_preview import KNOB1, M3, SHIFT, shot

NONE, REDRAW = 0, 1  # menu Action
MAIN, SETTINGS, CONTENT, FIRMWARE_PAGE, UNINSTALL, MODS = 0, 3, 5, 9, 10, 11  # menu Screen
FIRMWARE, CONTENT_ROW, DEVICE_ROW, SETTINGS_ROW = 0, 1, 2, 9  # home's rows without mods (the last one)
AMBER, RED, FG, GREY = 0xFDA6, 0xFB0C, 0xF79E, 0x9CF3  # frame.hpp tone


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
        next boot makes turns that row's value amber."""
        import test_device_pass

        dp = test_device_pass.dp
        lib = self.lib
        lib.flow_start(1)
        lib.flow_home(b'Open-XY 0.0.9', 0)
        for row in range(dp.HOME_ROWS):
            lib.flow_draw(self.fb, b'')
            rows = shot(dp, self.fb)
            self.assertEqual([r for r in range(dp.HOME_ROWS) if dp.row_selected(rows, r)], [row])
            lib.flow_turn(1, 1)
        lib.flow_turn(1, -9)
        lib.flow_packs(P.PACKS, b'', b'')
        for marks in 0, 1 << CONTENT_ROW:
            lib.flow_home(b'OP-XY 1.2.1', marks)
            lib.flow_draw(self.fb, b'')
            rows = shot(dp, self.fb)
            self.assertEqual(dp.accent_pixels(rows, dp.HOME_BAND) >= 20, bool(marks))
            self.assertTrue(dp.row_selected(rows, 0))

    def test_the_marks_stack_to_the_left_in_every_header(self):
        """Battery, USB, MTP, SHIFT, from the right: one that is off leaves no gap, on home and on a page, each centred in
        the header; a page's fact stands left of the last one. Drawn over the frame before, a frame is the same as on a
        clean screen."""
        lib = self.lib
        widths = {'battery': 28, 'usb': 30, 'mtp': 30, 'shift': 40}

        def show(on):
            lib.ui_chrome(b'v0.1.0', ('usb' in on) | ('mtp' in on) << 1, b'')
            lib.ui_battery(61 if 'battery' in on else -1, False)
            lib.flow_hold(SHIFT, int('shift' in on))
            lib.flow_draw(self.fb, b'')
            over = self.fb[:]
            self.fb[:] = array(self.fb.typecode, [0xFFFF]) * len(self.fb)
            lib.flow_draw(self.fb, b'')
            self.assertEqual(over, self.fb, on)
            over = self.fb[:]
            for hollow in (3, 0):  # they blink in place, as a page drawn again shows them
                first, last = lib.ui_host_marks(self.fb, hollow)
                blinked = self.fb[:]
                lib.ui_chrome(b'v0.1.0', ('usb' in on) | ('mtp' in on) << 1 | hollow << 2, b'')
                lib.flow_draw(self.fb, b'')
                self.assertEqual(blinked, self.fb, on)
                at, end = ((P.WIDTH - 1 - last) * P.STRIDE, (P.WIDTH - first) * P.STRIDE) if last > first else (0, 0)
                self.assertEqual((blinked[:at], blinked[end:]), (over[:at], over[end:]), on)  # its columns only

        def check(on, line, start):
            """The marks lit are on's, 4 px apart, the last ending at 476; the columns lit from start to the fact's end."""
            column = lambda x: self.fb[(P.WIDTH - 1 - x) * P.STRIDE :][:line]
            lit = {(x, y) for x in range(start, P.WIDTH) for y, shade in enumerate(column(x)) if shade}
            left, want = 480, set()
            for name in on:
                left -= widths[name] + 4
                want |= set(range(left, left + widths[name]))
            left = min(want, default=480)  # (none: the fact ends at 472)
            found = {(x, y) for x, y in lit if x >= left}
            self.assertEqual({x for x, _ in found}, want, on)
            if want:
                rows = [y for _, y in found]
                self.assertEqual((min(rows), max(rows)), ((line - 14) // 2, (line + 12) // 2), on)
            text = {x for x, _ in lit if x < left}
            if text:
                self.assertIn(left - max(text), range(8, 12), on)
            return text

        sets = [[n for i, n in enumerate(widths) if bits >> i & 1] for bits in (15, 0, 9, 11, 8, 13, 2, 7, 4, 1, 14)]
        self.addCleanup(lib.ui_chrome, b'v0.1.0', 0, b'')
        self.addCleanup(lib.ui_battery, -1, False)
        self.addCleanup(lib.flow_hold, SHIFT, 0)
        lib.flow_start(1)
        for on in sets:
            show(on)
            self.assertFalse(check(on, 38, 230), on)
        lib.flow_hold(SHIFT, 0)
        self.open_row(CONTENT_ROW)
        lib.flow_packs([(b'snaps', P.PF_ON, 1024)], b'1.8 GiB free', b'')
        for on in sets:
            show(on)
            self.assertTrue(check(on, 26, 130), on)

    def test_shift_shows_on_every_page(self):
        """SHIFT's press and release each draw the page: its mark, and only the labels of what it does (none while there
        is nothing to apply and no list to turn on)."""
        lib = self.lib

        def labels():
            lib.flow_draw(self.fb, b'')
            rows = P.pixels(self.fb)
            return any(any(row) for row in rows[194:]), sum(
                rows[y][x] for y in range(6, 20) for x in range(3 * 430, 3 * 476)
            )

        def uninstall():
            self.open_row(DEVICE_ROW)
            lib.flow_turn(1, 9)
            lib.flow_key(M3)
            lib.flow_uninstall_check(2)

        pages = (lambda: self.open_row(FIRMWARE), lambda: self.open_row(SETTINGS_ROW), uninstall)
        for page, screen in zip(pages, (FIRMWARE_PAGE, SETTINGS, UNINSTALL), strict=True):
            lib.flow_start(1)
            page()
            self.assertEqual(lib.flow_screen(), screen)
            plain = labels()
            self.assertTrue(plain[0])
            self.assertEqual(lib.flow_hold(SHIFT, 1), REDRAW)
            held = labels()
            self.assertEqual((held[0], held[1] > plain[1]), (False, True), screen)
            self.assertEqual((lib.flow_hold(SHIFT, 0), labels()), (REDRAW, plain))

    def colors(self, x0=0, x1=P.WIDTH, y0=0, y1=P.HEIGHT):
        return {self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] for x in range(x0, x1) for y in range(y0, y1)}

    def test_boot_is_amber_with_changes_and_dim_when_it_cannot(self):
        """m4's label on every page that has it: white, amber while the next boot changes something, dim when it can't
        happen (and the status box says why)."""
        lib, dim = self.lib, 0x5AEB
        for opened in (None, FIRMWARE, CONTENT_ROW, DEVICE_ROW, SETTINGS_ROW):
            for state, tone in ('plain', FG), ('changes', AMBER), ('full', dim):
                lib.flow_start(1)
                lib.flow_startup(1)
                lib.flow_refusal(b'Not enough space: free 12 MiB more.' if state == 'full' else b'')
                lib.flow_changes([] if state == 'plain' else [(P.PACK, 1, b'snaps')], -1)
                if opened is not None:
                    self.open_row(opened)
                lib.flow_draw(self.fb, b'')
                seen = self.colors(400, P.WIDTH, 194) & {FG, AMBER, dim}
                self.assertEqual(seen, {tone}, (opened, state))
        lib.flow_refusal(b'')

    def test_the_status_box_says_the_nearest_thing(self):
        """One box: what must not be missed, storage, the answer to a press, what is wrong with the selection, the next
        boot, the cable, what a computer does."""
        lib = self.lib
        self.addCleanup(lib.ui_chrome, b'v0.1.0', 0, b'')
        self.addCleanup(lib.ui_battery, -1, False)
        self.addCleanup(lib.flow_refusal, b'')
        lib.flow_start(1)
        lib.flow_startup(1)
        self.open_row(CONTENT_ROW)
        lib.flow_packs(P.PACKS, b'1.8 GiB free', b'')
        lib.flow_turn(1, 9)  # the damaged one
        said = lambda: lib.flow_said(b"home's line")
        lib.ui_chrome(b'v0.1.0', 1, b'USB: checking files')
        lib.ui_battery(61, True)
        lib.flow_refusal(b'Not enough space: free 12 MiB more.')
        lib.flow_pack_result(b"Can't save the pack change.")
        lib.flow_storage(3)
        order = [said()]
        for step in (
            lambda: lib.flow_storage(1),
            lambda: lib.flow_pack_result(b''),
            lambda: lib.flow_turn(1, -1),
            lambda: lib.flow_refusal(b''),
            lambda: lib.ui_battery(-1, False),
            lambda: lib.ui_chrome(b'v0.1.0', 1, b''),
        ):
            step()
            order.append(said())
        self.assertEqual(
            order,
            [
                b'Checking storage, one moment.',
                b"Can't save the pack change.",
                b"Can't read this pack: delete it, then add it again.",
                b'Not enough space: free 12 MiB more.',
                b'The OP-XY is charging your computer: replug USB.',
                b'USB: checking files',
                b'',
            ],
        )
        lib.flow_storage(5)
        lib.ui_chrome(b'v0.1.0', 1, b'Install failed: do not turn off, install again.', True)
        self.assertEqual(said(), b'Install failed: do not turn off, install again.')
        lib.flow_storage(1)

    def test_firmware_rows_the_next_boot_changes(self):
        """Amber: a firmware picked since the last boot, one waiting for its import; red: one marked for deletion."""
        lib = self.lib

        def tones():
            lib.flow_draw(self.fb, b'')
            return self.colors(0, 300, 28, 160) & {AMBER, RED}

        lib.flow_start(1)
        lib.flow_item_flags(3, 1)
        lib.flow_startup(1)
        self.open_row(FIRMWARE)
        self.assertEqual(tones(), set())
        lib.flow_startup(2)
        self.assertEqual(tones(), {AMBER})
        lib.flow_startup(1)
        lib.flow_base_marks(1 << 2, 1 << 2)
        self.assertEqual(tones(), {RED})
        lib.flow_base_marks(0, 0)
        lib.flow_pending(2)
        self.assertEqual(tones(), {AMBER})

    def test_a_full_library_scrolls(self):
        """The selected row is always drawn, one from the edge while there are more."""
        lib = self.lib
        lib.flow_library([(b'f%d' % i, b'OP-XY', b'1.2.%d' % i, 1, 1, 2048) for i in range(12)], 0)
        lib.flow_startup(0)
        lib.flow_key(KNOB1)
        tops = []
        for turn in [1] * 11 + [-1] * 11:
            lib.flow_turn(1, turn)
            lib.flow_draw(self.fb, b'')
            tops.append(min(y for y in range(28, 192) if self.fb[(P.WIDTH - 1 - 200) * P.STRIDE + y] == FG))
        row = lambda i: 30 + 23 * i
        self.assertEqual(tops, [row(i) for i in (1, 2, 3, 4, 5, 5, 5, 5, 5, 5, 6, 5, 4, 3, 2, 1, 1, 1, 1, 1, 1, 0)])

    def test_uninstall_page_names_the_os_it_restores(self):
        """As the uninstall's own check found it (a damaged OS 1.2.1 entry: the previous one); before it ends,
        OS 1.2.1 when the library has it, else the previous entry by name."""
        self.lib.flow_start(1)
        self.assertEqual(self.lib.flow_uninstall_restores(1, 0), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_uninstall_restores(0, 0), b'Open-XY 0.0.8')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 1), b'...')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 3), b'OS before XY Forever')
        self.assertEqual(self.lib.flow_uninstall_restores(0, 2), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 5), b'OS in the upgrade folder')
        self.assertEqual(self.lib.flow_uninstall_restores(1, 6), b'OP-XY 1.2.1')

    def test_uninstall_page_keeps_the_os_first(self):
        """Under "you keep", as the rows below it, and nowhere else: a name too long for the column is cut, the texts for
        an OS without an entry are whole, and nothing moves when the check ends."""
        lib = self.lib

        def page(check, name=None):
            lib.flow_start(1)
            entries = [(b'opxy-121', b'OP-XY', b'1.2.1', 1, 1, 2048)]
            if name:
                entries.append((b'previous', name, b'', 4, 1, 2048))
            lib.flow_library(entries, 0)
            self.open_row(DEVICE_ROW)
            lib.flow_turn(1, 9)
            lib.flow_key(M3)
            self.assertEqual(lib.flow_screen(), UNINSTALL)
            lib.flow_uninstall_check(check)
            lib.ui_cuts()
            lib.flow_draw(self.fb, b'')
            rows = P.pixels(self.fb)
            part = lambda x0, x1, y0, y1: [row[3 * x0 : 3 * x1] for row in rows[y0:y1]]
            keeps = [part(0, 249, y, y + 23) for y in (55, 78, 101, 124)]  # up to "you lose"
            return part(0, P.WIDTH, 0, 27), keeps, lib.ui_cuts()

        blank = page(4)[0]  # (its bar has the title alone)
        bar, stock, cuts = page(2)
        self.assertEqual((bar, cuts), (blank, 0))
        self.assertFalse(any(any(row) for row in stock[3]))
        bar, named, cuts = page(3, b'projects')
        self.assertEqual((bar, named[0], named[1:], cuts), (blank, stock[1], stock[1:], 0))
        for check, name, cut in (1, None, 0), (3, None, 0), (5, None, 0), (3, b'Polyphonic Tape Grain ' * 2, 1):
            bar, keeps, cuts = page(check, name)
            self.assertEqual((bar, keeps[1:], cuts), (blank, stock[1:], cut), (check, name))
            self.assertEqual([row[:90] for row in keeps[0]], [row[:90] for row in stock[0]])  # the check mark
            self.assertTrue(any(any(row[99:]) for row in keeps[0]), (check, name))
            self.assertFalse(any(any(row[3 * 239 :]) for row in keeps[0]), (check, name))
            self.assertNotEqual(keeps[0], stock[0], (check, name))

    def test_a_firmware_from_the_host_shows_its_name_only(self):
        """A firmware added from the host (kind custom) carries the image's hash as its version: its name alone shows. An
        official or Open-XY entry keeps its version."""
        self.lib.flow_start(1)
        self.assertEqual(self.lib.flow_previous_text('Memory layout', '9374afeec8d8', 4), b'Memory layout')
        self.assertEqual(self.lib.flow_previous_text('OP-XY', '1.2.1', 1), b'OP-XY 1.2.1')
        self.assertEqual(self.lib.flow_previous_text('Open-XY', '0.0.8', 2), b'Open-XY 0.0.8')


if __name__ == '__main__':
    unittest.main()
