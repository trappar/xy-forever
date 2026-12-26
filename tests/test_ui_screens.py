"""XY Forever screens: host-rendered with the device C++ (no device execution)."""

import functools
import re
import unittest
from pathlib import Path

import ui_preview as P
from source_text import unit_text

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

    def test_selection_outline_clears_the_text(self):
        """Knob 1's outline is the whole 23 px row, with a black line above it (a neighbouring row's descenders, or
        the header rule's gap) and equal gaps, 4 px, between it and the tallest letters above and the baseline below; a
        knob 2 fill spans the same rows."""
        OUTLINE, DARK = 0xDEDB, 0x39C7
        ROW = 23

        def columns():  # the screen's pixels as [x][y]: whole columns read at once
            return [list(self.fb[c * P.STRIDE : c * P.STRIDE + P.HEIGHT]) for c in reversed(range(P.WIDTH))]

        def start():
            self.lib.flow_start(1)
            self.lib.flow_home(b'OP-XY 1.2.1', 0, 0)
            self.lib.flow_settings(b'')
            self.lib.flow_settings_rows(1, 0, 0)

        def home_row(index, push=False):  # home's row, knob 1 from the top; push: into its page
            start()
            self.lib.flow_turn(1, -9)
            self.lib.flow_turn(1, index)
            if push:
                self.lib.flow_key(P.KNOB1)
            self.lib.flow_draw(self.fb, b'')

        shown = 0
        for index in range(5):
            for push in (False, True):  # the home rows, then each row's page (its first row under the header rule)
                home_row(index, push)
                px = columns()
                xs = [x for x, column in enumerate(px) if OUTLINE in column]
                if not xs:
                    continue
                shown += 1
                left, right = min(xs), max(xs)
                top = px[left].index(OUTLINE)
                bottom = top + ROW - 1
                self.assertEqual(px[left][top : bottom + 1], [OUTLINE] * ROW)
                self.assertEqual(px[left][bottom + 1], 0)
                self.assertTrue(all(column[top] == column[bottom] == OUTLINE for column in px[left : right + 1]))
                self.assertEqual([column[top - 1] for column in px[left : right + 1]], [0] * (right - left + 1))
                if push:  # a page's first row: the header rule is above that black line
                    self.assertNotEqual(px[left][top - 2], 0)
                ink = [y for y in range(top + 1, bottom) if any(column[y] for column in px[left + 1 : right])]
                self.assertEqual(min(ink) - top - 1, 4)  # the tallest letters: 4 px under the top edge
                if not push and index < 2:  # (changes, settings have a g: their tail reaches the bottom edge)
                    self.assertEqual(bottom - max(ink) - 1, 4)  # the baseline: the same 4 px above the bottom edge
        self.assertGreaterEqual(shown, 4)
        start()  # knob 2's fill: Settings' first value, the same rows as the outline
        self.lib.flow_turn(1, -9)
        self.lib.flow_turn(1, 4)
        self.lib.flow_key(P.KNOB1)
        self.lib.flow_draw(self.fb, b'')
        ys = sorted({y for column in columns() if DARK in column for y, pixel in enumerate(column) if pixel == DARK})
        self.assertTrue(ys)
        self.assertEqual(ys[-1] - ys[0] + 1, ROW)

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

    def test_screen_saver_lights_only_its_moving_mark(self):
        """The saver's frame is black but the infinity mark, inside its box, in shades of one colour; frames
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
            self.assertLessEqual(to - frm, w)  # one px a frame: the two boxes overlap
            self.assertTrue(frm <= x and x + w - 1 <= to)

    def test_a_note_keeps_clear_of_a_long_list(self):
        """A page's note, or the power warning (its bottom line), under a list that scrolls: the list ends above it, its scroll rail and
        the selected row too (the Firmware page's note ran across the rail, and covered the last row selected)."""
        OUTLINE, RAIL, THUMB, NOTE_TOP = 0xDEDB, 0x39C7, 0xF79E, 167

        def drawn(note):
            self.lib.flow_start(1)
            self.lib.flow_home(b'OP-XY 1.2.1', 0, 0)
            self.lib.flow_turn(1, -9)
            self.lib.flow_turn(1, 1)
            self.lib.flow_key(P.KNOB1)  # Content
            packs = [(b'Pack %02d' % i, P.PF_OURS | P.PF_ON) for i in range(12)]
            self.lib.flow_packs(packs, [b'1.0 MiB', b'1.0.0', b'TE'], b'1,856 MiB free', note)
            self.lib.flow_turn(1, len(packs))  # the last row
            self.lib.flow_draw(self.fb, b'')
            return {
                (x, y): self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]
                for x in range(P.WIDTH)
                for y in range(P.HEIGHT)
                if self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]
            }

        self.addCleanup(self.lib.ui_battery, -1, False)
        self.lib.ui_battery(61, False)
        plain = drawn(b'')
        rail = [x for x in range(P.WIDTH) if sum(plain.get((x, y)) in (RAIL, THUMB) for y in range(P.HEIGHT)) > 150]
        self.assertEqual(len(rail), 1, rail)  # the list scrolls: its rail (and thumb), a line down the rows
        noted = drawn(b'Packs unreadable: storage busy')
        self.lib.ui_battery(61, True)
        self.assertEqual(drawn(b'Packs unreadable: storage busy'), noted)  # the page's note comes first
        warned = drawn(b'')
        self.assertNotEqual(warned, noted)
        rail_x = rail[0]
        for page in (noted, warned):
            self.assertEqual(max(y for (x, y), v in page.items() if x == rail_x and v in (RAIL, THUMB)), NOTE_TOP - 2)
            self.assertLess(max(y for (_, y), v in page.items() if v == OUTLINE), NOTE_TOP)  # the selected row shows
            self.assertTrue(any(v == OUTLINE for v in page.values()))

    def test_device_strings_fit_the_screen(self):
        # 6 px per character per scale unit; message lines use scale 1.
        text = unit_text(ROOT / 'target/ui/key_ui.cpp')  # draw_screen is in its part key_ui_display.ipp
        body = text[text.index('void draw_screen(') : text.index('void flush_framebuffer(')]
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
NAMES = re.compile(r'(Open-XY|OP-XY) \d[\d.]*|Douglas Carr|snaps|[\d,.]+ MiB|[ :.,]+')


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

    MESSAGE = {'flow_draw': (1,), 'flow_packs': (3,), 'flow_settings': (0,), 'ui_chrome': (2,), 'mods_uninstall': (0,)}
    MESSAGE |= {'ui_render_end': (2, 3, 4), 'ui_render_lines': (1, 2, 3), 'flow_uninstall_says': (0, 1)}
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
    """Every screen of the product build fits, in the real font: no text the frame had to cut (but a file name not
    read yet, and long mod names beside "didn't load"), none past the screen's edge, and one style: no trailing
    period, no capital first word on any line."""

    LONG_MODS = {'mods-121.png', 'mods-121-effects.png'}
    CUT_ON_PURPOSE = LONG_MODS | {  # opxy_content_x_1_0_0.tfw
        f'content{state}.png' for state in ('', '-shift', '-marked', '-unusable-refused', '-no-space', '-not-saved')
    }

    # Texts for a computer, the menu log or a page's title: never a line of the screen.
    NOT_A_LINE = re.compile(
        r'no menu: |FAILED: error |\\n|\.global|\.size|\.type'  # the log's reasons, assembly, JSON
        r"|The base is not |Another firmware's content |Another base is saved |This XY Forever has no mods"  # a host's
    )

    def test_every_screen_fits(self):
        """Nothing is cut, no fixed message falls to the small face, and every message is the firmware's own."""
        lib, said, small = P.build(), [], {}
        cuts = P.product_previews(Recorder(lib, said), P.framebuffer(lib), small=small)
        self.assertGreater(len(cuts), 40)
        self.assertEqual([n for n, lines in small.items() if lines], [])
        texts = screen_texts()
        self.assertEqual([s for s in dict.fromkeys(said) if not from_source(s, texts)], [])
        for said in ('OP-XY 1.2.1 stays: uninstall needs it.', 'OS differs from OP-XY 1.2.1'):  # no text of its
            self.assertFalse(from_source(said, texts))
        self.assertEqual({n: c for n, c in cuts.items() if c and n not in self.CUT_ON_PURPOSE}, {})
        self.assertTrue(all(cuts[n] for n in self.CUT_ON_PURPOSE))
        self.assertEqual([cuts[n] for n in self.LONG_MODS], [7, 7])  # each row's name, nothing after it

    def test_messages_keep_one_style(self):
        """Every text of the firmware's that can reach the screen: "can't" (never cannot, could not, unable), no "!", no
        FAILED, "failed: why" in small letters, no second sentence, "firmware" (never "firmwares" or "OSes"), MiB; and a
        whole message fits the bottom line in the body face."""
        wrong = re.compile(
            r'\b(cannot|could not|unable|FAILED|firmwares|OSes|MB)\b|!$|[a-z)]\. [A-Z]|failed: [A-Z][a-z]|Failed: '
            r'|^A (?!lost)'  # the processor's name to ui::plain: its capital stays
        )
        width = P.build().ui_width
        lines = [s for s in screen_texts() if not self.NOT_A_LINE.search(s)]
        self.assertGreater(len(lines), 200)
        self.assertEqual([s for s in lines if wrong.search(s)], [])
        self.assertEqual([s for s in lines if width(s.encode()) > 466], [])  # frame.cpp: x1 - 12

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
