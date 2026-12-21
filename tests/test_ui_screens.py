"""XY Forever screens: host-rendered with the device C++ (no device execution)."""

import re
import unittest
from pathlib import Path

import ui_preview as P

from xy_forever.source_text import unit_text

ROOT = Path(__file__).resolve().parents[1]


class UiScreensTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def visible(self):
        """(x, y) of every non-black pixel, plus any write in the hidden rows 216..255."""
        lit, hidden = [], 0
        for col in range(P.WIDTH):
            base = (P.WIDTH - 1 - col) * P.STRIDE
            for y in range(P.STRIDE):
                if self.fb[base + y]:
                    if y < P.HEIGHT:
                        lit.append((col, y))
                    else:
                        hidden += 1
        return lit, hidden

    def test_framebuffer_matches_stock_layout(self):
        self.assertEqual(self.lib.ui_framebuffer_halfwords() * 2, 0x3C000)  # stock flush range
        self.lib.ui_render_text(self.fb, 0, 0, b'.', 1)  # '.' = column 2, rows 5-6
        lit, _ = self.visible()
        self.assertEqual(sorted(lit), [(2, 5), (2, 6), (3, 5), (3, 6)])
        self.assertEqual(self.fb[(P.WIDTH - 1 - 2) * P.STRIDE + 5], 0xFFFF)  # stock 889ee89a mapping

    def test_menu_selection_bar_moves_and_stays_on_screen(self):
        bars = []
        for selected in range(4):  # #197: four home rows
            self.lib.ui_render_menu(self.fb, selected, b'')
            lit, hidden = self.visible()
            self.assertEqual(hidden, 0)
            self.assertTrue(lit)
            white_rows = {y for x, y in lit if x == 12 and self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] == 0xFFFF}
            bars.append(min(white_rows))
        self.assertEqual(bars, sorted(bars))
        self.assertEqual(len(set(bars)), 4)

    def test_selection_outline_clears_the_text(self):
        """Knob 1's outline is the whole 23 px row, with a black line above it (a neighbouring row's descenders, or
        the header rule's gap) and equal gaps, 4 px, between it and the tallest letters above and the baseline below; a
        knob 2 fill spans the same rows."""
        OUTLINE, DARK = 0xDEDB, 0x39C7
        ROW = 23

        def px(x, y):
            return self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]

        def start():
            self.lib.flow_start(1)
            self.lib.flow_mods_off()
            self.lib.flow_home(b'OP-XY 1.2.1', 0, 0, 0)
            self.lib.flow_settings(2, 0, b'')
            self.lib.flow_settings_rows(1, 0, 0)

        def home_row(index, push=False):  # home's row, knob 1 from the top; push: into its page
            start()
            self.lib.flow_turn(1, -9)
            self.lib.flow_turn(1, index)
            if push:
                self.lib.flow_key(P.KNOB1)
            self.lib.flow_draw(self.fb, b'')

        shown = 0
        for index in range(4):
            for push in (False, True):  # the home rows, then each row's page (its first row under the header rule)
                home_row(index, push)
                xs = [x for x in range(P.WIDTH) if any(px(x, y) == OUTLINE for y in range(P.HEIGHT))]
                if not xs:
                    continue
                shown += 1
                left, right = min(xs), max(xs)
                top = min(y for y in range(P.HEIGHT) if px(left, y) == OUTLINE)
                bottom = top + ROW - 1
                self.assertEqual([px(left, y) == OUTLINE for y in range(top, bottom + 1)], [True] * ROW)
                self.assertEqual(px(left, bottom + 1), 0)
                self.assertTrue(all(px(x, top) == OUTLINE and px(x, bottom) == OUTLINE for x in range(left, right + 1)))
                self.assertEqual([px(x, top - 1) for x in range(left, right + 1)], [0] * (right - left + 1))
                if push:  # a page's first row: the header rule is above that black line
                    self.assertNotEqual(px(left, top - 2), 0)
                ink = [y for y in range(top + 1, bottom) if any(px(x, y) for x in range(left + 1, right))]
                self.assertEqual(min(ink) - top - 1, 4)  # the tallest letters: 4 px under the top edge
                if not push and index < 2:  # (changes, settings have a g: their tail reaches the bottom edge)
                    self.assertEqual(bottom - max(ink) - 1, 4)  # the baseline: the same 4 px above the bottom edge
        self.assertGreaterEqual(shown, 4)
        start()  # knob 2's fill: Settings' first value, the same rows as the outline
        self.lib.flow_turn(1, -9)
        self.lib.flow_turn(1, 3)
        self.lib.flow_key(P.KNOB1)
        self.lib.flow_draw(self.fb, b'')
        fills = [(x, y) for x in range(P.WIDTH) for y in range(P.HEIGHT) if px(x, y) == DARK]
        ys = sorted({y for _, y in fills})
        self.assertTrue(fills)
        self.assertEqual(ys[-1] - ys[0] + 1, ROW)

    def test_info_screen_renders(self):
        self.lib.ui_render_message(self.fb)
        lit, hidden = self.visible()
        self.assertGreater(len(lit), 1000)
        self.assertEqual(hidden, 0)

    def lit_box(self, x0, x1, y0, y1, color=None):
        """(left, right, top, bottom) of the lit pixels (of color, if given) in [x0, x1) x [y0, y1), or None."""
        pts = [
            (x, y)
            for x in range(x0, x1)
            for y in range(y0, y1)
            if self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]
            and (color is None or self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] == color)
        ]
        if not pts:
            return None
        return min(p[0] for p in pts), max(p[0] for p in pts), min(p[1] for p in pts), max(p[1] for p in pts)

    def test_logo_parts_line_up(self):
        """8.7: the infinity mark, "XY" and "FOREVER" in one 35 px band from y (the mark centred on the cap
        height), one baseline, the mark's left edge at x, 10 px between the parts."""
        ACCENT, WHITE = 0xFD20, 0xFFFF
        self.lib.ui_render_logo(self.fb, 20, 11)
        xy = self.lit_box(0, P.WIDTH, 0, 80, WHITE)
        ring = self.lit_box(0, xy[0], 0, 80)  # #315: anti-aliased (shades of accent)
        forever = self.lit_box(xy[1] + 1, P.WIDTH, 0, 80, ACCENT)
        self.assertEqual((ring[0], ring[2], ring[3]), (20, 11, 45))
        self.assertEqual((xy[2], xy[3]), (11, 45))  # cap height 35
        self.assertEqual(forever[3], 45)  # the same baseline
        self.assertEqual((xy[0] - ring[1] - 1, forever[0] - xy[1] - 1), (10, 10))

    def test_screen_saver_lights_only_its_moving_mark(self):
        """#315: the saver's frame is black but the infinity mark, inside its box, in shades of one colour; frames
        later the mark is elsewhere, still whole on screen, nothing in the hidden rows."""
        boxes = []
        for frames in (0, 111, 450):
            x, y, w, h, color, _, _ = self.lib.ui_render_saver(self.fb, frames, 0)
            lit, hidden = self.visible()
            self.assertEqual(hidden, 0)
            self.assertEqual(self.lit_box(0, P.WIDTH, 0, P.HEIGHT), (x, x + w - 1, y, y + h - 1))
            shades = {self.fb[(P.WIDTH - 1 - px) * P.STRIDE + py] for px, py in lit}  # anti-aliased against black
            self.assertIn(color, shades)
            for v in shades:
                self.assertTrue(v >> 11 <= color >> 11 and v >> 5 & 63 <= color >> 5 & 63 and v & 31 <= color & 31)
            self.assertLess(len(lit), w * h // 2)  # two rings: most of the screen, and of the box, stays dark
            boxes.append((x, y))
        self.assertEqual(len(set(boxes)), 3)

    def test_screen_saver_frames_redraw_only_the_marks_boxes(self):
        """#315: after its first frame a saver frame clears the mark's old box and draws the new one: the same pixels
        as a whole new frame (bounces and colour changes included), touching only the columns of the two boxes."""
        whole = P.framebuffer(self.lib)
        for frames, then in ((0, 1), (5, 40), (180, 30), (370, 300)):
            *_, frm, to = self.lib.ui_render_saver(self.fb, frames, then)
            x, y, w, *_ = self.lib.ui_render_saver(whole, frames + then, 0)
            self.assertEqual(self.fb, whole)
            self.assertLessEqual(to - frm, w)  # one px a frame: the two boxes overlap
            self.assertTrue(frm <= x and x + w - 1 <= to)

    def accent_count(self):
        """The accent pixels where the USB mark is on the home page."""
        return sum(
            self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] == 0xFD20
            for x in range(P.WIDTH - 39, P.WIDTH - 16)
            for y in range(11, 22)
        )

    def test_home_chrome(self):
        """8.7: the USB mark top right only while lit (188: and the MTP mark left of it); nothing for storage OK;
        188: the activity right-aligned under the marks, the status line kept; the build on the hint line, right-aligned; on a compact page the mark in the title bar and
        the activity in place of the hint."""
        ACCENT, STATUS, HINT = 0xFD20, (184, 196), (200, P.HEIGHT)
        try:
            self.lib.ui_chrome(b'build 186', 0, b'')
            self.lib.ui_render_menu(self.fb, 0, b'')
            self.assertIsNone(self.lit_box(300, P.WIDTH, 0, 56))  # no version text, no mark
            self.assertIsNone(self.lit_box(0, P.WIDTH, *STATUS))  # storage OK: no status line
            self.assertIsNone(self.lit_box(0, P.WIDTH, 46, 56))  # 10 px from the logo to the rule
            build = self.lit_box(300, P.WIDTH, *HINT)
            self.assertEqual((build[1], build[1] - build[0] + 1), (P.WIDTH - 17, len('build 186') * 6 - 1))
            self.lib.ui_chrome(b'build 186', 1, b'')
            self.lib.ui_render_menu(self.fb, 0, b'')
            self.assertEqual(self.lit_box(300, P.WIDTH, 0, 56, ACCENT), (P.WIDTH - 16 - 23, P.WIDTH - 17, 11, 21))
            solid = self.accent_count()
            self.lib.ui_chrome(b'build 186', 5, b'')  # a host writes: the mark's hollow turn, in the same box
            self.lib.ui_render_menu(self.fb, 0, b'')
            self.assertEqual(self.lit_box(300, P.WIDTH, 0, 56, ACCENT), (P.WIDTH - 16 - 23, P.WIDTH - 17, 11, 21))
            self.assertLess(self.accent_count(), solid - 60)
            self.lib.ui_chrome(b'build 186', 1, b'')
            self.lib.ui_render_menu(self.fb, 0, b'Storage link lost.')
            status = self.lit_box(0, P.WIDTH, *STATUS, ACCENT)
            self.assertEqual(status[0], 16)
            self.lib.ui_chrome(b'build 186', 1, b'USB: installing XY Forever')
            self.lib.ui_render_menu(self.fb, 0, b'Storage link lost.')
            self.assertEqual(self.lit_box(0, P.WIDTH, *STATUS, ACCENT)[:2], status[:2])  # 188: status stays
            n = len('USB: installing XY Forever') * 6 - 1  # 188: the activity right-aligned under the marks
            self.assertEqual(
                self.lit_box(250, P.WIDTH, 24, 40, ACCENT), (P.WIDTH - 16 - n, P.WIDTH - 17, 27, 34)
            )  # "g" descends to 34
            self.assertLess(
                self.lit_box(0, 300, 0, 56)[1], P.WIDTH - 16 - len('USB: uninstalling XY Forever') * 6 - 4
            )  # the longest clears the logo
            self.lib.ui_chrome(b'build 188', 3, b'')  # 188: both marks lit, MTP left of USB
            self.lib.ui_render_menu(self.fb, 0, b'')
            self.assertEqual(self.lit_box(300, P.WIDTH, 0, 22, ACCENT), (P.WIDTH - 16 - 49, P.WIDTH - 17, 11, 21))
            self.assertEqual(self.lit_box(300, P.WIDTH - 16 - 26, 0, 22, ACCENT)[1], P.WIDTH - 16 - 27)  # 3 px apart
            mtp_lit = lambda: sum(
                self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] == 0xFD20
                for x in range(P.WIDTH - 16 - 49, P.WIDTH - 16 - 26)
                for y in range(11, 22)
            )
            lit = mtp_lit()
            self.lib.ui_chrome(b'build 188', 11, b'')  # a transfer: the MTP mark hollow like the USB mark's turns
            self.lib.ui_render_menu(self.fb, 0, b'')
            self.assertLess(mtp_lit(), lit - 60)
            self.lib.ui_chrome(b'build 188', 2, b'')  # MTP alone: its own place, USB's empty
            self.lib.ui_render_menu(self.fb, 0, b'')
            self.assertEqual(self.lit_box(300, P.WIDTH, 0, 22, ACCENT), (P.WIDTH - 16 - 49, P.WIDTH - 16 - 27, 11, 21))
            self.lib.ui_chrome(b'build 186', 1, b'USB: installing XY Forever')
            self.lib.ui_render_library(self.fb, 0, 3)
            self.assertEqual(self.lit_box(300, P.WIDTH, 0, 24, ACCENT), (P.WIDTH - 16 - 23, P.WIDTH - 17, 7, 17))
            self.assertEqual(self.lit_box(0, P.WIDTH, *HINT, ACCENT)[:2], (16, 16 + n - 1))
        finally:
            self.lib.ui_chrome(b'build 186', 0, b'')

    def test_device_strings_fit_the_screen(self):
        # 6 px per character per scale unit; message lines use scale 1.
        text = unit_text(ROOT / 'target/key_ui.cpp')  # draw_screen is in its part key_ui_display.ipp
        body = text[text.index('void draw_screen(') : text.index('void flush_framebuffer(')]
        literals = re.findall(r'"((?:[^"\\\n]|\\.)*)"', body)
        self.assertIn('USB control: allow this computer? (asked)', literals)
        for line in literals:
            self.assertLessEqual(len(line) * 6 - 1, P.WIDTH - 2 * 16, line)


class FitTest(unittest.TestCase):
    """#418: every screen of the product build fits, in the real font: no text the frame had to cut, none past the
    screen's edge (a file name not read yet is the one cut on purpose), and one style: no trailing period, no capital
    first word on any line."""

    CUT_ON_PURPOSE = {'content.png', 'content-shift.png', 'content-marked.png'}  # opxy_content_x_1_0_0.tfw

    def test_every_screen_fits(self):
        lib = P.build()
        cuts = P.product_previews(lib, P.framebuffer(lib))
        self.assertGreater(len(cuts), 40)
        self.assertEqual({n: c for n, c in cuts.items() if c and n not in self.CUT_ON_PURPOSE}, {})
        self.assertTrue(all(cuts[n] for n in self.CUT_ON_PURPOSE))

    def test_lines_take_one_case_rule(self):
        plain = P.build().ui_plain
        for said, shown in (
            (b'Failed: the library could not be read.', b'failed: the library could not be read'),
            (b'Settings not saved: storage link lost.', b'settings not saved: storage link lost'),
            (b'Starting storage...', b'starting storage'),
            (b"Can't read OS file", b"can't read OS file"),
            (b'OP-XY 1.2.1 is the default.', b'OP-XY 1.2.1 is the default'),  # a name keeps its case
            (b'Open-XY 0.0.6 boots by default.', b'Open-XY 0.0.6 boots by default'),
            (
                b'USB: replies are not getting out: reconnect the cable.',
                b'USB: replies are not getting out: reconnect the cable',
            ),
            (b'A lost: STOP to leave', b'A lost: STOP to leave'),  # A: the processor
        ):
            self.assertEqual(plain(said), shown)


if __name__ == '__main__':
    unittest.main()
