"""XY Forever screens: host-rendered with the device C++ (no device execution)."""

import functools
import math
import re
import unittest
from pathlib import Path

import ui_preview as P
from source_text import unit_text

ROOT = Path(__file__).resolve().parents[1]


# The moving pictures' own formulas, as designed: times in seconds, light 0..1.
def sine(turns):
    return math.sin(2 * math.pi * turns)


def soft(k):
    k = max(0, min(1, k))
    return k * k * (3 - 2 * k)


def flash(d, up, down):
    """Lit at d 0: in before it, out after it."""
    return max(0, 1 + d / up if d < 0 else 1 - d / down) ** (1 if d < 0 else 2)


def op_xy(x, y):
    """The part of the OP-XY in the pictures' 59 x 11 dots that is at x, y."""
    if 31 <= x <= 53 and 1 <= y <= 9 and (x in (31, 53)) != (y in (1, 9)):
        return 'outline'
    if y in (3, 4) and 33 <= x <= 39:
        return 'screen'
    keys = (y == 3 and x in (45, 47, 49, 51)) or (y in (6, 7) and x in range(33, 52, 2))
    return 'keys' if keys else None


def table(name):
    """A picture table of target/ui/shapes.ipp, each dot's light."""
    body = (ROOT / 'target/ui/shapes.ipp').read_text().split(name + '[', 1)[1].split('{', 1)[1].split('}', 1)[0]
    return [(int(v, 16) & 63) * 65 // 16 / 256 for v in re.findall(r'0x[0-9a-f]+', body)]


class UiScreensTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb, cls.black = P.framebuffer(cls.lib), P.framebuffer(cls.lib)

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
        ring = self.lit_box(0, xy[0], 0, 80)  # anti-aliased (shades of accent)
        forever = self.lit_box(xy[1] + 1, P.WIDTH, 0, 80, ACCENT)
        self.assertEqual((ring[0], ring[2], ring[3]), (20, 11, 45))
        self.assertEqual((xy[2], xy[3]), (11, 45))  # cap height 35
        self.assertEqual(forever[3], 45)  # the same baseline
        self.assertEqual((xy[0] - ring[1] - 1, forever[0] - xy[1] - 1), (10, 10))

        # The compact words in the firmware must draw the same letters as the full preview font.
        expected = P.framebuffer(self.lib)
        for word, scale, box, color in ((b'XY', 5, xy, WHITE), (b'FOREVER', 2, forever, ACCENT)):
            self.lib.ui_render_text(expected, box[0], box[2], word, scale)
            start = (P.WIDTH - 1 - box[1]) * P.STRIDE
            end = (P.WIDTH - box[0]) * P.STRIDE
            self.assertEqual(self.fb[start:end].tolist(), [color if p else 0 for p in expected[start:end]], word)

    def test_screen_saver_lights_only_its_moving_mark(self):
        """The saver's frame is black but the infinity mark, inside its box, in shades of one colour; frames
        later the mark is elsewhere, still whole on screen, nothing in the hidden rows."""
        boxes = []
        for frames in (0, 222, 900):
            x, y, w, h, color, _, _ = self.lib.ui_render_saver(self.fb, frames, 0)
            lit, hidden = self.visible()
            self.assertEqual(hidden, 0)
            self.assertEqual(
                self.lit_box(0, P.WIDTH, 0, P.HEIGHT), (x // 2, x // 2 + w, y // 2, y // 2 + h)
            )  # and the pixel it is partly in
            shades = {self.fb[(P.WIDTH - 1 - px) * P.STRIDE + py] for px, py in lit}  # anti-aliased against black
            self.assertIn(color, shades)
            for v in shades:
                self.assertTrue(v >> 11 <= color >> 11 and v >> 5 & 63 <= color >> 5 & 63 and v & 31 <= color & 31)
            self.assertLess(len(lit), w * h // 2)  # two rings: most of the screen, and of the box, stays dark
            boxes.append((x, y))
        self.assertEqual(len(set(boxes)), 3)

    def test_screen_saver_moves_half_a_pixel_a_picture_equally_soft(self):
        """Each picture has its mark a quarter or three quarters of a pixel on, so the same light and as many soft pixels
        as the last: no flicker as it moves."""
        before = None
        for frames in range(6):
            x, y, w, h, *_ = self.lib.ui_render_saver(self.fb, frames, 0)
            sums = {px: self.green(px, y // 2, y // 2 + h + 1) for px in range(x // 2, x // 2 + w + 1)}
            light, middle = sum(sums.values()), sum(px * n for px, n in sums.items()) / sum(sums.values())
            if before:
                self.assertAlmostEqual(light / before[0], 1, delta=0.01)
                self.assertAlmostEqual(middle - before[1], (x - before[2]) / 2, delta=0.05)
            before = light, middle, x

    def test_screen_saver_frames_redraw_only_the_marks_boxes(self):
        """After its first frame a saver frame clears the mark's old box and draws the new one: the same pixels
        as a whole new frame (bounces and colour changes included), touching only the columns of the two boxes."""
        whole = P.framebuffer(self.lib)
        for frames, then, warns in (
            (0, 1, False),
            (5, 40, False),
            (180, 30, False),
            (370, 300, False),
            (180, 30, True),  # with the power warning under the mark
            (370, 300, True),
        ):
            *_, frm, to = self.lib.ui_render_saver(self.fb, frames, then, warns)
            x, y, w, *_ = self.lib.ui_render_saver(whole, frames + then, 0, warns)
            self.assertEqual(self.fb, whole)
            self.assertLessEqual(to - frm, w + 1)  # half a px a frame: the two boxes overlap
            self.assertTrue(frm <= x // 2 and x // 2 + w <= to)

    def dots(self, top=42):
        """The picture's 59 x 11 dots, each one's grey (0..1, by its green): every one in its place, in its shape and one shade."""
        out = {}
        for x in range(59):
            columns = [self.fb[(P.WIDTH - 7 - 8 * x - i) * P.STRIDE :][top : top + 88].tolist() for i in range(8)]
            shades = columns[0][1::8]
            self.assertEqual(columns[0], [v for s in shades for v in (0, s, s, 0, 0, 0, 0, 0)])
            self.assertEqual(columns[1], [v for s in shades for v in (s, s, s, s, 0, 0, 0, 0)])
            self.assertEqual(columns[1:4], [columns[1], columns[1], columns[0]])
            self.assertFalse(any(map(any, columns[4:])) if x != 58 else False)
            out.update({(x, y): (s >> 5 & 63) / 60 for y, s in enumerate(shades)})
        return out

    def light(self, render, times, top=42):
        """The dots at each time, one buffer going from one to the next: as a buffer drawn whole, and only the columns that
        light says changed."""
        fresh = P.framebuffer(self.lib)
        render(self.fb, 0)
        for ms in times:
            before = self.fb[:]
            columns = self.lib.ui_light(self.fb, ms)
            render(fresh, ms)
            self.assertEqual(self.fb, fresh, ms)
            for x in range(59):
                if columns >> x & 1:
                    at = (P.WIDTH - 10 - 8 * x) * P.STRIDE
                    before[at : at + 4 * P.STRIDE] = self.fb[at : at + 4 * P.STRIDE]
            self.assertEqual(before, self.fb)  # nothing else changed
            yield ms, self.dots(top)

    def test_the_button_fades_through_the_intermediate_shades(self):
        self.lib.ui_render_waiting(self.fb, 0)
        shades = []
        for ms in range(0, 551, 17):
            self.lib.ui_light(self.fb, ms)
            pixel = self.fb[(P.WIDTH - 8 - 8 * 13) * P.STRIDE + 43 + 8 * 4]
            shades.append(pixel >> 5 & 63)
        self.assertEqual(shades, sorted(shades))
        self.assertGreaterEqual(len(set(shades)), 23)

    def test_the_click_lights_up_the_op_xy(self):
        """ "almost there", in 4.2 s: the button brightens and dips (0.95 s); a shimmer gathers over the computer to the
        wire's plug, 30 ms a dot, the farthest first; the light takes 36 ms a dot down the wire, which touches both; the
        OP-XY shimmers from there, 28.8 ms a dot, and goes dark from 3.2 s on."""

        def shine(t, at, low, full, dark, fade):
            if t < at - 80:
                return low
            v = max(low + (full * 0.85 - low) * min(1, (t - at + 80) / 80), flash(t - at, 50, 500))
            return v + (low - v) * soft(max(0, t - dark) / fade)

        def design(x, y, t):
            t, up = t * 1000 % 4200, abs(y - 5)
            if x <= 21 and (y == 9 or (1 <= y <= 7 and (abs(x - 13) == 6) != (y in (1, 7)) and abs(x - 13) <= 6)):
                far = 19 - x + up if x < 20 else x - 19 + up
                return shine(t, 1490 - far * 30, 36 / 63, 1, 1590 - far * 12, 600)
            if up == 0 and 20 <= x <= 30:
                return max(19 / 63, flash(t - 1490 - (x - 19) * 36, 43.2, 600))
            if abs(y - 4) <= 1 and abs(x - 13) <= 3 - abs(y - 4):
                button = 0.32 + soft(t / 550) / 2 if t < 750 else 0.82 - math.sin((t - 750) / 400 * math.pi) / 2
                far = 19 - x + up
                return max(button if t < 950 else 0, shine(t, 1490 - far * 30, 0.32, 1, 1590 - far * 12, 600))
            if part := op_xy(x, y):
                far = x - 29 if part != 'outline' else up if x == 31 else 29 - up if x == 53 else x - 28
                low, full = (30 if part == 'outline' else 19) / 63, 0.8 if part == 'keys' else 1
                return shine(t, 1922 + far * 28.8, low, full, 3200, 700)
            return 0

        def base(x, y, t):  # y 9 is lit from x 5 to 21 only
            return 0 if y == 9 and x < 5 else design(x, y, t)

        self.moves(self.lib.ui_render_waiting, range(0, 8400, 233), 42, base)

    def test_no_dot_goes_dark_and_a_loop_ends_as_it_starts(self):
        """No dot is ever darker than its darkest shade in the design, a share of its light at rest (so no hole where a light
        has passed), and the next loop starts without a jump. The wave has no loop: its middle row keeps its light."""
        pictures = (
            ('almost there', self.lib.ui_render_waiting, 4200, lambda x, y: 1),
            ('question', self.lib.ui_render_ask, 3000, lambda x, y: 1),
            ('mods', self.renders(1), 3200, lambda x, y: 0.45 if 27 <= x <= 31 else 0.75),
            ('firmware', self.renders(2), 3600, lambda x, y: 0.15 if 27 <= x <= 31 and 4 <= y <= 6 else 0.55),
            ('packs', self.renders(0), 6000, lambda x, y: 0.7 if y == 5 else 0),
        )

        def shades():  # one pixel of each dot (dots() looks at their shape)
            return {
                (x, y): (self.fb[(P.WIDTH - 8 - 8 * x) * P.STRIDE + 43 + 8 * y] >> 5 & 63) / 60
                for x in range(59)
                for y in range(11)
            }

        for name, render, loop, least in pictures:
            render(self.fb, 0xFFFFFFFF)
            rest = shades()
            for ms in range(0, loop, 230):
                self.lib.ui_light(self.fb, ms)
                dark = [at for at, v in shades().items() if v < rest[at] * least(*at) - 0.04]
                self.assertEqual(dark, [], (name, ms))
            if name != 'packs':
                self.lib.ui_light(self.fb, 0)
                start = shades()
                self.lib.ui_light(self.fb, loop - 1)
                for at, v in shades().items():
                    self.assertAlmostEqual(v, start[at], delta=0.04, msg=(name, at))

    def renders(self, picture):
        return lambda fb, ms: self.lib.ui_render_empty(fb, picture, False, ms)

    def test_long_uptimes_show_the_same_frame_and_update_the_same_columns(self):
        for render, period in (
            (self.renders(1), 3200),
            (self.renders(2), 3600),
            (self.lib.ui_render_waiting, 4200),
            (self.lib.ui_render_ask, 3000),
            (self.lib.ui_render_checking, 1900),
        ):
            for ms in (period * 16 - 1, period * 4096, period * 65536 + 123, 0xFFFFFFFF):
                render(self.fb, 0)
                columns = self.lib.ui_light(self.fb, ms)
                frame = bytes(self.fb)
                render(self.fb, 0)
                self.assertEqual(self.lib.ui_light(self.fb, ms % period), columns)
                self.assertEqual(bytes(self.fb), frame)

    def test_the_heartbeat_is_the_design(self):
        """ "checking storage": a pen draws two beats of 29 columns from left to right in 1.9 s. A dot fades in over the
        column before the pen reaches it, then out over 46 columns with the square of what is left."""
        flat = [5]
        beat = (
            [flat] * 5
            + [[4], [4], flat]
            + [flat] * 2
            + [[6], [5, 4, 3], [2, 1, 0], [1, 2, 3, 4, 5], [6, 7, 8], [9], [8, 7], [6]]
        )
        beat += [flat] * 2 + [[4], [3], [3], [4]] + [flat] * 5
        when = {
            (x, y): x + k / len(rows) for x in range(59) for rows in [beat[(x + 28) % 29]] for k, y in enumerate(rows)
        }
        self.lib.ui_render_checking(self.fb, 0)
        resting = self.dots()
        for ms, dots in self.light(self.lib.ui_render_checking, range(0, 3900, 171)):
            pen = ms / 1900 * 59 % 59
            for (x, y), shade in dots.items():
                want = rest = resting[x, 10]  # a row no beat reaches
                if (x, y) in when:
                    d = (pen - when[x, y]) % 59
                    want = max(rest, d - 58 if d > 58 else (1 - d / 46) ** 2 if d < 46 else 0)
                self.assertAlmostEqual(shade, want, delta=0.045, msg=(ms, x, y))

    def moves(self, render, times, top, design):
        """Every dot at each time as design (x, y, its rest, seconds) has it, and never under the grid's own light."""
        render(self.fb, 0)
        grid = [table('picture_rest')[abs(x - 29)] for x in range(59)]
        for ms, dots in self.light(render, times, top):
            for (x, y), shade in dots.items():
                self.assertAlmostEqual(
                    shade, min(1, max(grid[x], design(x, y, ms / 1000))), delta=0.045, msg=(ms, x, y)
                )

    def empty(self, picture, design, times):
        rest = table('picture_dots')
        for boxed in False, True:  # with the status box it stands 9 px higher
            self.moves(
                lambda fb, ms: self.lib.ui_render_empty(fb, picture, boxed, ms),
                range(1900, 1901) if boxed else times,
                33 if boxed else 42,
                lambda x, y, t: design(
                    abs(x - 29), abs(y - 5), x, y, t, lambda v: rest[(picture * 6 + v) * 30 + abs(x - 29)]
                ),
            )

    def test_no_sound_packs_the_wave_plays(self):
        """Every second column is a bar whose height follows two waves (1.3 s and 0.83 s); its end fades with the height."""

        def design(u, v, x, y, t, rest):
            if u % 2 or not rest(0):
                return rest(v)
            tall = max(k for k in range(6) if not k or rest(k))
            wave = 0.5 + 0.25 * sine(t / 1.3 - x / 17) + 0.25 * sine(t / 0.83 + x / 9)
            return rest(0) * max(0, min(1, (tall + 0.6) * (0.25 + 0.75 * wave) + 0.6 - v))

        self.empty(0, design, range(100, 9000, 1289))

    def test_no_firmware_light_runs_into_the_chip(self):
        """In 3.6 s: one leg after the other (0.26 s apart from 0.75 s on) lights up towards the chip; its middle fills, and
        empties from 2.75 s on."""

        def design(u, v, x, y, t, rest):
            t = (t + 0.1) % 3.6 - 0.1  # (the first light is on its way as the loop starts)
            if u <= 2 and v <= 1:
                full = sum(soft((t - 0.75 - 0.26 * k) / 0.22) for k in range(6)) / 6
                return 0.16 + 0.84 * full * (1 - soft((t - 2.75) / 0.65))
            if u < 6 or not rest(v) or y not in (3, 5, 7):
                return rest(v)
            k = {5: 0, 7: 2, 3: 4}[y] if x < 29 else {3: 1, 5: 3, 7: 5}[y]
            return max(rest(v) * 0.55, flash(t - 0.75 - 0.26 * k + (u - 5) * 0.034, 0.05, 0.3) * min(1, rest(v) * 3.5))

        self.empty(2, design, range(350, 7200, 811))

    def test_no_mods_a_tile_appears(self):
        """In 3.2 s: the "+" glows (0.6 s), a tile's outline appears around it (0.45 s), and the light passes on to the tiles
        beside it (0.95 s, 1.25 s)."""

        def design(u, v, x, y, t, rest):
            t %= 3.2
            if (not v and u <= 2) or (not u and v <= 2):
                return 0.45 + 0.55 * soft(t / 0.6) * (1 - soft((t - 1.3) / 1.3))
            if (u == 4 and v <= 2) or (v == 3 and u <= 3):
                return 0.9 * soft((t - 0.45) / 0.35) * (1 - soft((t - 1.35) / 1.0))
            low = rest(v) * (0.75 if u >= 6 else 1)
            passing = flash(t - (0.95 if u <= 13 else 1.25) - 0.2, 0.22, 1.0) if u >= 6 else 0
            return low + (min(1, rest(v) * 1.7) - low) * passing if passing else low

        self.empty(1, design, range(250, 6400, 697))

    def test_the_question_knocks_twice(self):
        """In 3 s: at 0.25 s and 0.65 s a light leaves the computer, takes 30 ms a dot down the cable and stops at the OP-XY's
        edge, whose outline answers fainter the farther from the cable; the rest of the picture stays."""

        def design(x, y, t):
            t, a, up = t % 3.0, abs(x - 13), abs(y - 5)
            if (a <= 6 and 1 <= y <= 7) or (y == 9 and a <= 8):
                return 47 / 63 if y == 9 or (a == 6) != (y in (1, 7)) else 0
            if y == 5 and 20 <= x <= 30:
                return max(19 / 63, *(flash(t - k - (x - 20) * 0.03, 0.04, 0.34) for k in (0.25, 0.65)))
            part = op_xy(x, y)
            if part != 'outline':
                return 19 / 63 if part else 0
            far = up if x == 31 else x - 28
            lit = max(flash(t - k - 0.33 - far * 0.022, 0.05, 0.6) for k in (0.25, 0.65)) * max(0, 1 - far / 11)
            return max(30 / 63, lit)

        self.moves(self.lib.ui_render_ask, range(250, 6000, 623), 42, design)

    def green(self, x, top, bottom):
        return sum(v >> 5 & 63 for v in self.fb[(P.WIDTH - 1 - x) * P.STRIDE :][top:bottom])

    def test_a_circle_has_soft_edges_at_any_place(self):
        """ui::circle: its light and its middle follow its size and place between pixels."""
        for r in (4 * 16, 7 * 16 + 5, 11 * 16):
            for a in range(100 * 16, 101 * 16, 5):
                self.fb[:] = self.black
                self.lib.ui_circle(self.fb, a, 100 * 16 + 3, r, 0xFFFF)
                at = {
                    (x, y): (self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] >> 5 & 63) / 63
                    for x in range(85, 116)
                    for y in range(85, 116)
                }
                light = sum(at.values())
                self.assertAlmostEqual(light / (math.pi * (r / 16) ** 2), 1, delta=0.05)
                self.assertAlmostEqual(sum((x + 0.5) * v for (x, _), v in at.items()) / light, a / 16, delta=0.05)
                self.assertAlmostEqual(sum((y + 0.5) * v for (_, y), v in at.items()) / light, 100 + 3 / 16, delta=0.05)

    def test_circles_clip_at_the_four_corners(self):
        # Move the same subpixel centre to each corner. Only the visible part should remain.
        self.fb[:] = self.black
        self.lib.ui_circle(self.fb, 16 * 10 + 3, 16 * 10 + 5, 117, 0xFFFF)
        reference = [(x - 10, y - 10, self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]) for x, y in self.visible()[0]]
        for cx in (0, P.WIDTH - 1):
            for cy in (0, P.HEIGHT - 1):
                expected = self.black[:]
                for dx, dy, colour in reference:
                    if 0 <= cx + dx < P.WIDTH and 0 <= cy + dy < P.HEIGHT:
                        expected[(P.WIDTH - 1 - cx - dx) * P.STRIDE + cy + dy] = colour
                self.fb[:] = self.black
                self.lib.ui_circle(self.fb, 16 * cx + 3, 16 * cy + 5, 117, 0xFFFF)
                self.assertEqual(self.fb, expected)

    def test_the_hold_bar_fills_with_the_time(self):
        """The bar over what the buffer held of it is the bar on a black page, and only the columns it names changed; it
        fills by parts of a pixel, never less than before, and is full at the end."""
        fresh, light = P.framebuffer(self.lib), []
        for ms in range(0, 1201, 48):
            fresh[:] = self.black
            self.lib.ui_hold(fresh, ms, True)
            want = fresh[:]
            self.fb[:] = self.black
            self.lib.ui_hold(self.fb, max(0, ms - 24), True)
            before = self.fb[:]
            frm, to = self.lib.ui_hold(self.fb, ms, False)
            self.assertEqual(self.fb, want, ms)
            at = slice((P.WIDTH - 1 - to) * P.STRIDE, (P.WIDTH - frm) * P.STRIDE)
            before[at] = self.fb[at]
            self.assertEqual(before, self.fb)  # nothing else changed
            light.append(
                sum(self.fb[(P.WIDTH - 1 - x) * P.STRIDE + 172] >> 11 for x in range(4, 476))
            )  # above the text
        self.assertEqual(light, sorted(light))
        self.assertEqual(light[-1], 472 * 31)
        self.assertEqual(len(set(light)), len(light))

    def test_the_status_box_keeps_clear_of_a_long_list(self):
        """A line in the status box: the list above ends before it, its rail and the selected row too."""
        FG, LINE, THUMB, BOX = 0xF79E, 0x39E8, 0x9CF3, 169
        lib = self.lib
        packs = [(b'Pack %02d' % i, P.PF_ON, 1024) for i in range(12)]
        for note in b'', b"Can't save the pack change.":
            lib.flow_start(1)
            lib.flow_home(b'OP-XY 1.2.1', 0)
            lib.flow_turn(1, 1)
            lib.flow_key(P.KNOB1)
            lib.flow_packs(packs, b'1.8 GiB free', b'')
            lib.flow_turn(1, len(packs))  # the last row
            lib.flow_pack_result(note)
            lib.flow_draw(self.fb, b'')
            column = lambda x: [self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] for y in range(P.HEIGHT)]
            end = BOX if note else 192
            outline = [y for y, v in enumerate(column(3)) if v == FG and y > 28]
            self.assertTrue(outline)
            self.assertLess(max(outline), end)
            rail = [y for y, v in enumerate(column(477)) if v in (LINE, THUMB) and y > 28]
            self.assertGreater(len(rail), 100)
            self.assertLess(max(rail), end)
        lib.flow_pack_result(b'')

    def test_device_strings_fit_the_screen(self):
        # 6 px per character per scale unit; message lines use scale 1.
        text = unit_text(ROOT / 'target/ui/key_ui.cpp')  # draw_screen is in its part key_ui_display.ipp
        body = text[
            text.index('Span draw_screen(uint16_t* fb, xyf::screen::Kind kind, bool moving, Drawn& d) {') : text.index(
                "// ---- B's menu"
            )
        ]
        literals = re.findall(r'"((?:[^"\\\n]|\\.)*)"', body)
        self.assertIn('USB control: allow this computer? (asked)', literals)
        for line in literals:
            self.assertLessEqual(len(line) * 6 - 1, P.WIDTH - 2 * 16, line)


TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)*\'', re.S)
LOGGED = re.compile(r'\b(say|menu_log_\w+|XYF_SIM_LOG|log|static_assert|log_shown|step_log|progress|page_wait_end)\($')


@functools.cache
def screen_texts():
    """The string literals of the firmware's screens, messages and progress titles: those of a call that only writes a
    log left out."""
    files = [p for d in ('ui', 'boot', 'menu') for p in sorted((ROOT / 'target' / d).glob('*.?pp'))]
    files = [p for p in files if not p.name.startswith('tutorial')]  # it speaks in sentences
    files += [ROOT / 'target/records/settings.hpp', ROOT / 'target/content/pack_plan.hpp']
    files += [ROOT / 'target/content/open_xy_mods.cpp', ROOT / 'target/content/open_xy_mods.hpp']
    texts = []
    for text in map(Path.read_text, files):
        calls, at = [], 0
        for token in TOKEN.finditer(text):
            code = text[at : token.start()]
            for paren in re.finditer(r'[()]', code):
                if paren.group() == '(':
                    calls.append(bool(LOGGED.search(code[: paren.end()])))
                elif calls:
                    calls.pop()
            at = token.end()
            said = token.group()[1:-1]
            if token.group()[0] == '"' and not any(calls) and re.search(r'[A-Za-z]{2}.* |\w ', said):
                texts.append(said)
    return texts


# Names and figures a message is put together with, and what joins the parts.
NAMES = re.compile(r'(Open-XY|OP-XY) \d[\d.]*|Douglas Carr|snaps|[\d,.]+ MiB( more\.)?|[ :.,]+')


def from_source(said, texts):
    """Whether the firmware can say this: its texts one after another, with names and figures between them."""
    parts = {s.strip() for s in texts if s.strip() in said}
    ends = {0}
    for at in range(len(said)):
        if at in ends:
            ends |= {at + len(s) for s in parts if said.startswith(s, at)}
            if name := NAMES.match(said, at):
                ends.add(name.end())
    return len(said) in ends


class Recorder:
    """The host bindings, keeping each message a preview hands them (which argument it is)."""

    MESSAGE = {'flow_draw': (1,), 'flow_packs': (2,), 'flow_settings': (0,), 'ui_chrome': (2,), 'mods_uninstall': (0,)}
    MESSAGE |= {'ui_render_end': (2, 3), 'ui_render_fault': (1, 2), 'flow_uninstall_says': (0, 1)}
    MESSAGE |= {f'flow_{name}': (0,) for name in ('base_note', 'uninstall_note', 'refusal', 'changes_note')}
    MESSAGE |= {'flow_mods_note': (0,), 'flow_pack_result': (0,), 'mods_progress_title': (0,)}

    def __init__(self, lib, said):
        self.lib, self.said = lib, said

    def __getattr__(self, name):
        call = getattr(self.lib, name)
        if name not in self.MESSAGE:
            return call

        def recorded(*args):
            self.said += [args[i].decode() for i in self.MESSAGE[name] if args[i]]
            return call(*args)

        return recorded


class FitTest(unittest.TestCase):
    """Every screen of the product build fits, in the real font: no text the frame had to cut (but the longest names),
    none past the screen's edge, and one style."""

    CUT_ON_PURPOSE = {'mods-121.png': 7, 'mods-long.png': 1}  # a name in the middle column
    CUT_ON_PURPOSE |= {'uninstall-long.png': 1}  # and in the left one
    CUT_ON_PURPOSE |= {'mods-long-boxed.png': 2}  # and a description under a status box
    CUT_ON_PURPOSE |= {
        f'all-{page}{shift}.png': cuts
        for page, cuts in (('home', 1), ('mods', 6), ('review', 2))
        for shift in ('', '-shift')
    }
    # The lines under a message's title, in the small face.
    MESSAGES = (
        'It can change everything in XY Forever until you unplug it.',
        'This can take a moment after a power cut or file transfer.',
    )

    # Texts for a computer, the menu log or a page's title: never a line of the screen.
    NOT_A_LINE = re.compile(
        r'no menu: |FAILED: error |\\n|\.global|\.size|\.type'  # the log's reasons, assembly, JSON
        r"|The base is not |Another firmware's content |Another base is saved |This XY Forever has no mods"  # a host's
    )

    def test_every_screen_fits(self):
        """Nothing is cut or touches its neighbour, everything on at once and the longest names included; no fixed message
        falls to the small face, and every message is the firmware's own."""
        lib, said, small, touches = P.build(), [], {}, {}
        cuts = P.product_previews(Recorder(lib, said), P.framebuffer(lib), small=small, touches=touches)
        self.assertGreater(len(cuts), 40)
        self.assertEqual([n for n, lines in small.items() if lines], [])
        self.assertEqual([n for n, count in touches.items() if count and not n.startswith('saver')], [])
        texts = screen_texts()
        self.assertEqual([s for s in dict.fromkeys(said) if not from_source(s, texts)], [])
        for said in ('OP-XY 1.2.1 stays: uninstall needs it.', 'OS differs from OP-XY 1.2.1'):  # no text of its
            self.assertFalse(from_source(said, texts))
        self.assertEqual({n: c for n, c in cuts.items() if c}, self.CUT_ON_PURPOSE)

    def test_every_settings_help_fits(self):
        """The text beside Settings' list is whole for every value of every row, also over the box of a page's note."""
        lib = P.build()
        fb = P.framebuffer(lib)
        lib.flow_start(1)
        lib.flow_settings_rows(0, 0, 0)
        lib.flow_turn(1, 9)
        lib.flow_key(P.KNOB1)
        lib.flow_turn(1, -9)
        seen = set()
        lib.ui_cuts(), lib.ui_touches()
        for row in range(8):
            lib.flow_turn(2, -5)
            for _ in range(5):  # the screen saver's values, the most
                self.assertEqual(lib.flow_setting()[0], row)
                shown = lib.flow_setting()[::2]
                seen.add(shown)
                for note in b'', b'Settings not saved: change the value again.':
                    lib.flow_settings(note)
                    lib.flow_draw(fb, b'')
                    self.assertEqual((lib.ui_cuts(), lib.ui_touches()), (0, 0), (shown, note))
                lib.flow_turn(2, 1)
            lib.flow_turn(1, 1)
        lib.flow_settings(b'')
        self.assertEqual(len(seen), 2 + 3 + 2 + 5 + 2 + 3)

    def test_messages_keep_one_style(self):
        """Every text of the firmware's that can reach the screen: "can't" (never cannot, could not, unable), no "!", no
        FAILED, "failed: why" in small letters, no second sentence, "firmware" (never "firmwares" or "OSes"), MiB; and a
        whole message fits the status box in the body face."""
        wrong = re.compile(
            r'\b(cannot|could not|unable|FAILED|firmwares|OSes|MB)\b|!$|[a-z)]\. [A-Z]|failed: [A-Z][a-z]|Failed: '
            r'|^A (?!lost|computer)'  # the processor's name to ui::plain: its capital stays
        )
        width = P.build().ui_width
        lines = [s for s in screen_texts() if not self.NOT_A_LINE.search(s)]
        self.assertGreater(len(lines), 200)
        self.assertEqual([s for s in lines if wrong.search(s)], [])
        long = [s for s in lines if width(s.encode()) > 434 and s not in self.MESSAGES]  # frame.cpp notice
        self.assertEqual(long, [])

    def test_lines_take_one_case_rule(self):
        plain = P.build().ui_plain
        for said, shown in (
            (b"Can't read the firmware library.", b"can't read the firmware library"),
            (b'Settings not saved: change the value again.', b'settings not saved: change the value again'),
            (b'Starting storage...', b'starting storage'),
            (b"Can't read OS file", b"can't read OS file"),
            (b'OP-XY 1.2.1 is the startup firmware.', b'OP-XY 1.2.1 is the startup firmware'),  # a name keeps its case
            (b'Open-XY 0.0.6 is the startup firmware.', b'Open-XY 0.0.6 is the startup firmware'),
            (
                b'USB is stuck: reconnect the cable.',
                b'USB is stuck: reconnect the cable',
            ),
            (b'A lost: STOP to leave', b'A lost: STOP to leave'),  # A: the processor
        ):
            self.assertEqual(plain(said), shown)


if __name__ == '__main__':
    unittest.main()
