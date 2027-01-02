"""The progress screen on the host (target/ui/mods.cpp, mods_view.cpp): a boot plan's steps and the
uninstall's, each step's share of the dots by its expected time, the count's text, and the incremental drawing (an
update draws what a full repaint draws). No device, no simulator."""

import itertools
import unittest

import ui_preview as P

M1 = 6  # STOP on the progress screen
REDRAW = 1  # mods::Effect
AMBER, DIM, FG, GREY, UNLIT, CHIP = 0xFDA6, 0x8AC2, 0xF79E, 0x9CF3, 0x2945, 0xB596  # frame.hpp tone


def press(lib, key):
    effect = lib.mods_key(key, 1)
    lib.mods_key(key, 0)
    return effect


class Progress(unittest.TestCase):
    """The progress screen: each step's own count, the plan's bar, and its incremental drawing."""

    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def pixel(self, x, y):
        return self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y]

    def test_a_frame_draws_only_the_dots_that_change(self):
        """The "E - Dots" design: the grid is drawn once; a frame whose count moved redraws only the dots between
        the old position and the new one and the count; the dot at the position pulses (orange when it moves, then
        darkest every second or so: only that dot drawn); a frame with nothing new draws nothing; m1 is labelled "stop" until it was pressed."""
        lib, fb = self.lib, self.fb

        def dot(i):
            x, y = 23 + i % 40 * 11, 44 + i // 40 * 11
            return {(a, b) for a in range(x, x + 6) for b in range(y, y + 6)}

        def moved(before):
            return {
                (x, y)
                for x in range(P.WIDTH)
                for at in [(P.WIDTH - 1 - x) * P.STRIDE]
                if list(fb[at : at + P.HEIGHT]) != list(before[at : at + P.HEIGHT])
                for y in range(P.HEIGHT)
                if self.pixel(x, y) != before[at + y]
            }

        lib.mods_reset()
        lib.mods_saving(1, 100, 400)
        lib.mods_progress(1100)
        lib.mods_draw(fb)
        first = list(fb)
        self.assertEqual(self.pixel(23 + 20 * 11 + 2, 44 + 2 * 11 + 2), AMBER)  # dot 100: the position
        lib.mods_progress(1300)  # the pulse has not begun
        self.assertFalse(lib.mods_update(fb))
        self.assertEqual(first, list(fb))  # nothing new: nothing drawn
        lib.mods_progress(1100 + 256 + 512)  # its darkest: only the dot at the position
        self.assertEqual(lib.mods_frame(fb), (23 + 20 * 11, 23 + 21 * 11 + 5))  # (and the next one, unlit)
        self.assertEqual(moved(first), {p for p in dot(100) if self.pixel(*p) != 0})
        self.assertEqual(self.pixel(23 + 20 * 11 + 2, 44 + 2 * 11 + 2), DIM)
        blinked = list(fb)
        lib.mods_saving(1, 200, 400)
        lib.mods_progress(2000)
        self.assertTrue(lib.mods_update(fb))
        self.assertEqual(self.pixel(23 + 2, 44 + 5 * 11 + 2), AMBER)  # dot 200: lit when it moves
        count = lambda x, y: x >= 320 and 165 <= y <= 185
        changed = set().union(*(dot(i) for i in range(100, 201)))
        self.assertTrue(all(p in changed or count(*p) for p in moved(blinked)), moved(blinked))
        updated = list(fb)
        lib.mods_draw(fb)
        self.assertEqual(updated, list(fb))  # as a full repaint draws it
        stop = [self.pixel(x, y) for x in range(30, 70) for y in range(196, 214)]
        self.assertIn(FG, stop)  # "stop", lit
        self.assertEqual(press(lib, M1), REDRAW)
        lib.mods_update(fb)
        self.assertNotIn(FG, [self.pixel(x, y) for x in range(30, 70) for y in range(196, 214)])

    def test_a_pulse_at_a_row_boundary_keeps_the_display_columns(self):
        lib, fb = self.lib, self.fb
        row = (23, 23 + 39 * 11 + 5)
        for done, span in ((39, row), (40, (23, 23 + 11 + 5)), (399, row)):
            with self.subTest(done=done):
                lib.mods_reset()
                lib.mods_saving(1, done, 400)
                lib.mods_progress(1100)
                lib.mods_draw(fb)
                bright = bytes(fb)
                x, y = 23 + done % 40 * 11 + 2, 44 + done // 40 * 11 + 2
                self.assertEqual(self.pixel(x, y), AMBER)
                lib.mods_progress(1100 + 256 + 512)
                self.assertEqual(lib.mods_frame(fb), span)
                self.assertEqual(self.pixel(x, y), DIM)
                lib.mods_progress(1100 + 256 + 1024)
                self.assertEqual(lib.mods_frame(fb), span)
                self.assertEqual(bytes(fb), bright)

    def test_the_position_glides_never_past_what_is_done(self):
        """A new position is reached in about a quarter of a second: dot by dot, the light as a whole only growing, never
        more than what is done, never back when the count moves on meanwhile; at the plan's end every dot is lit at once."""
        lib, fb = self.lib, self.fb
        lib.mods_reset()
        lib.mods_saving(1, 40, 400)
        lib.mods_progress(1000)
        lib.mods_draw(fb)

        def lit():
            greens = [self.pixel(23 + i % 40 * 11 + 3, 44 + i // 40 * 11 + 3) for i in range(400)]
            return sum(v == FG for v in greens), sum((v >> 5 & 63) - (UNLIT >> 5 & 63) for v in greens)

        def grid():  # which pixels are lit at all: every dot in its place, in its shape
            return [[v > 0 for v in self.fb[(P.WIDTH - 1 - x) * P.STRIDE :][40:160]] for x in range(P.WIDTH)]

        steps, still = [lit()], grid()
        for ms in range(1010, 1700, 10):
            done = 44 if ms < 1100 else 60 if ms < 1200 else 61
            lib.mods_saving(1, done, 400)
            lib.mods_progress(ms)
            lib.mods_frame(fb)
            if ms % 20:
                continue
            steps.append(lit())
            if ms % 60 == 0:
                self.assertEqual(grid(), still)
            self.assertLessEqual(steps[-1][0], done)
            if ms < 1456:  # (then the pulse)
                self.assertGreaterEqual(steps[-1][1], steps[-2][1] - 12, ms)  # amber's green is below white's
            self.assertGreaterEqual(steps[-1][0], steps[-2][0], ms)
        self.assertEqual(steps[-1][0], 61)
        self.assertGreater(len({n for n, _ in steps}), 8)
        lib.mods_saving(1, 400, 400)
        lib.mods_progress(1710)
        lib.mods_frame(fb)
        self.assertEqual(lit()[0], 400)

    def test_plan_steps_draw_their_label_and_count(self):
        """A boot plan's pack step (a save without a build) has the screen: its label, a new title under
        the same job, is drawn by an update as a full repaint draws it; its own bar starts at 0 and holds, with "0 of
        ...", until its total is known, then follows its count (an import's files, a pack's files turned on)."""
        lib, fb = self.lib, self.fb
        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        lib.mods_progress_title(b'Applying changes')
        lib.mods_progress(0)
        lib.mods_draw(fb)
        for step, title in ((1, b'Importing snaps'), (2, b'Turning on dc')):
            lib.mods_progress_title(title)
            lib.mods_plan_step(step, 3, 0, 0)
            for ms in (1000, 30000, 90000):  # no total yet: the bar waits, whatever the time
                self.assertEqual(lib.mods_progress(ms), 0, title)
                self.assertEqual(lib.mods_count_text(), b'0 of \x7f')
            for done in (0, 120, 318):
                lib.mods_plan_step(step, 3, done, 318)
                self.assertEqual(lib.mods_progress(90000), done * 1000000 // 318)
                self.assertEqual(lib.mods_count_text(), b'%d of 318' % done)
                lib.mods_update(fb)
                updated = list(fb)
                lib.mods_draw(fb)
                self.assertEqual(updated, list(fb), (title, done))

    def test_the_dots_show_exactly_the_count_shown(self):
        """The snaps import of 2026-12-15 (step 1 of 2: the step owns 200 dots, a file 8 of them): at every count
        the dots read back from the screen are lit exactly up to it, the orange one at it, whatever came before (an
        update as each file lands, or a full repaint)."""
        lib, fb = self.lib, self.fb

        def dots():
            return ''.join(
                'W'
                if (v := self.pixel(23 + i % 40 * 11 + 3, 44 + i // 40 * 11 + 3)) == FG
                else 'O'
                if v == AMBER
                else '.'
                if v == UNLIT
                else '?'
                for i in range(400)
            )

        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        lib.mods_progress_title(b'Importing snaps')
        lib.mods_plan_step(1, 2, 0, 0)
        lib.mods_progress(1000)
        lib.mods_draw(fb)
        for done in range(26):
            lib.mods_plan_step(1, 2, done, 25)
            lib.mods_progress(1000 + done)  # the orange one lit
            lib.mods_update(fb)
            self.assertEqual(lib.mods_count_text(), b'%d of 25' % done)
            want = 'W' * (8 * done) + 'O' + '.' * (399 - 8 * done)
            self.assertEqual(dots(), want, done)
            lib.mods_draw(fb)
            self.assertEqual(dots(), want, done)

    def test_each_step_shares_the_dots_by_its_expected_time(self):
        """A plan's step gets the share of the dots its expected time is of the plan's (step_times.hpp): dc
        (226.6 MB) imported then turned on, then the settings saved; its import fills nearly all of the grid, its count's
        half about half of that, and the later steps only the rest; the dots never go back."""
        lib, fb = self.lib, self.fb
        times = [*lib.pack_steps_ms([[0, 1, 226_559_648, 0], [3, 0, 0, 1733]]), lib.step_ms(b'record')]
        self.assertGreater(times[0], 300_000)  # about 5 minutes at the measured 704 bytes a ms
        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        lit, shown = [], []
        for step, done, total in ((1, 0, 240), (1, 120, 240), (1, 240, 240), (2, 0, 318), (2, 318, 318), (3, 1, 1)):
            lib.mods_plan_step(step, 3, done, total)
            lib.mods_plan_weights(sum(times[: step - 1]), times[step - 1], sum(times))
            lib.mods_progress(1000 * len(lit))
            lib.mods_draw(fb)
            shown.append(sum(self.pixel(23 + i % 40 * 11 + 3, 44 + i // 40 * 11 + 3) == FG for i in range(400)))
            lit.append(400 * (sum(times[: step - 1]) + times[step - 1] * done // total) // sum(times))
        self.assertEqual(shown, lit)
        self.assertEqual(shown[:3], [0, 199, 399])  # dc's import: nearly the whole grid
        self.assertEqual(shown, sorted(shown))
        self.assertEqual(shown[-1], 400)

    def test_a_step_moves_the_dots_whatever_the_unit_of_its_share(self):
        """Saving the factory files is 1 of 2 or 1 of 4: its dots follow its count as with a share in ms."""
        lib, fb = self.lib, self.fb
        for total, unit in (2, 1), (4, 1), (2, 1000), (4, 1000):
            shown = []
            for done in 0, 170, 420, 838, 839:
                lib.mods_reset()
                lib.mods_saving(0, 0, 0)
                lib.mods_plan_step(1, 2, done, 839)
                lib.mods_plan_weights(0, unit, total * unit)
                lib.mods_progress(1000)
                lib.mods_draw(fb)
                shown.append(sum(self.pixel(23 + i % 40 * 11 + 3, 44 + i // 40 * 11 + 3) == FG for i in range(400)))
            self.assertEqual(shown, [400 * done // (839 * total) for done in (0, 170, 420, 838, 839)])

    def test_a_steps_share_is_its_work_not_its_packs_size(self):
        """A step's time is the work it does: turning Douglas Carr (1733 files) off is as quick as turning snaps
        (25) off, so beside snaps' import (28.4 MB) it gets almost none of the dots; deleting it removes every file, so
        there it takes its measured share (41.2 s deleting, 12 s freeing space, 40.4 s importing snaps)."""
        lib = self.lib
        snaps, miike, record = [0, 1, 28_424_544, 0], [0, 1, 10_137_872, 0], lib.step_ms(b'record')

        def dots(steps):  # each step's dots: its time's share of the plan's 400
            times = [*lib.pack_steps_ms(steps), record]
            ends = [400 * sum(times[: k + 1]) // sum(times) for k in range(len(times))]
            return [b - a for a, b in itertools.pairwise([0, *ends])]

        self.assertEqual(lib.pack_steps_ms([[3, 0, 0, 1733]]), lib.pack_steps_ms([[3, 0, 0, 25]]))  # on/off: any size
        off_dc = dots([[3, 0, 0, 1733], snaps])  # dc off, snaps imported
        self.assertLess(off_dc[0], 8)
        self.assertGreater(off_dc[1], 385)
        on_snaps = dots([[3, 0, 0, 25], miike])  # snaps on, a small import
        self.assertLess(on_snaps[0], 16)
        self.assertGreater(on_snaps[1], 375)
        delete_dc = dots([[1, 0, 0, 1733], [2, 0, 0, 0], snaps])  # dc deleted, space freed, snaps imported
        for got, measured in zip(delete_dc, (41.2, 12.0, 40.4), strict=False):
            self.assertAlmostEqual(got, 400 * measured / 93.9, delta=20)

    def test_the_first_start_steps_share_the_dots_by_their_expected_time(self):
        """The first start's 6 steps: saving the stock recovery files (77 s measured) takes most of the grid, reading
        the content (11 s) about an eighth, reading the packs (0.1 s) nothing; the bar never goes back."""
        lib, fb = self.lib, self.fb
        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        starts = []
        for step in range(1, 7):
            lib.mods_plan(step, 6)
            lib.mods_setup_weights(step)
            for done in (0, 50, 100):
                lib.mods_count(done, 100, 0, 0)
                lib.mods_progress(1000 * step)
                lib.mods_draw(fb)
                lit = sum(self.pixel(23 + i % 40 * 11 + 3, 44 + i // 40 * 11 + 3) == FG for i in range(400))
                starts.append(lit)
        self.assertEqual(starts, sorted(starts))
        content, half, recovery, packs, saving = starts[6], starts[10], starts[9], starts[12], starts[15]
        self.assertAlmostEqual(recovery - content, 400 * 11 / 90.2, delta=2)
        self.assertAlmostEqual(packs - recovery, 400 * 77.2 / 90.2, delta=2)
        self.assertAlmostEqual(half - recovery, 200 * 77.2 / 90.2, delta=2)  # its own progress, in proportion
        self.assertLess(saving - packs, 2)
        self.assertEqual(starts[-1], 400)

    def test_the_uninstall_screen_counts_each_step(self):
        """The uninstall's progress screen: each stage's own bar, by its count, never lower; a moment without a count
        holds the bar and shows none; no stop; an update draws what a full repaint draws."""
        lib, fb, size = self.lib, self.fb, 8 << 20
        lib.mods_reset()
        bars = [lib.mods_uninstall(b'Checking OP-XY 1.2.1', 3, done, size, 2, 0) for done in (0, size // 2, size)]
        self.assertEqual(bars, [0, 500000, 1000000])
        bars = [lib.mods_uninstall(b'Restoring Open-XY content', 4, n, 400, 1, 0) for n in (0, 200, 200)]
        self.assertEqual(bars, [0, 500000, 500000])
        self.assertEqual(lib.mods_count_text(), b'200 of 400')
        self.assertEqual(lib.mods_uninstall(b'Restoring Open-XY content', 4, 0, 0, 0, 0), 500000)  # holds
        self.assertEqual(lib.mods_count_text(), b'')
        self.assertEqual(lib.mods_uninstall(b'Removing XY Forever files', 11, 0, 0, 1, 0), 0)  # listing
        self.assertEqual(lib.mods_count_text(), b'0 of \x7f')
        self.assertEqual(lib.mods_uninstall(b'Removing XY Forever files', 11, 53, 212, 1, 0), 250000)
        lib.mods_update(fb)
        updated = list(fb)
        lib.mods_draw(fb)
        self.assertEqual(updated, list(fb))
        self.assertNotIn(FG, [self.pixel(x, y) for x in range(30, 70) for y in range(196, 214)])  # no stop

    def test_the_uninstall_bar_goes_by_each_stages_expected_time(self):
        """The whole bar over the uninstall's 11 stages: it never goes back, and two long ones, the recovery files'
        check and the content's restore, have their own share by time, half of it at half their bytes."""
        lib = self.lib
        lib.mods_reset()
        dots = []
        for stage in range(1, 12):
            for done in (0, 50, 100):
                lib.mods_uninstall(b'Working', stage, done, 100, 2, 0)
                dots.append(400 * lib.mods_plan_bar() / 1_000_000)
        self.assertEqual(dots, sorted(dots))
        self.assertEqual((dots[0], dots[-1]), (0, 400))
        ms = 400 + 32500 + 1000 + 102400 + 2700 + 1400 + 900 + 400 + 1300 + 8000 + 30000
        for stage, own in ((2, 32500), (4, 102400), (11, 30000)):
            start, half, end = dots[3 * stage - 3 : 3 * stage]
            self.assertAlmostEqual(end - start, 400 * own / ms, delta=2)
            self.assertAlmostEqual(half - start, 200 * own / ms, delta=2)

    def test_one_bar_for_the_plan_each_step_its_count(self):
        """The screen's bar is the whole plan's: the steps before the running one, then the running step's own
        bar, which starts at 0 and is exactly its count (the content switch's files; saving, its record: no
        count, as "0 of 1" says nothing): the bar and "X of Y" agree."""
        lib = self.lib
        lib.mods_reset()
        lib.mods_saving(1, 0, 0)
        lib.mods_plan(2, 3)  # installing content: step 2 of 3
        self.assertEqual(lib.mods_progress(1000), 0)
        for done in (0, 100, 250, 400):
            lib.mods_count(done, 400, 0, 0)
            self.assertEqual(lib.mods_progress(1000 + done), done * 1000000 // 400)  # its files, exactly
            self.assertEqual(lib.mods_count_text(), b'%d of 400' % done)
            self.assertEqual(lib.mods_plan_bar(), (1000000 + done * 1000000 // 400) // 3)
        lib.mods_saving(2, 0, 1)
        lib.mods_plan(3, 3)  # saving settings: its own bar from 0, its record
        self.assertEqual([lib.mods_progress(ms) for ms in (5000, 90000)], [0, 0])
        self.assertEqual(lib.mods_count_text(), b'')
        self.assertEqual(lib.mods_plan_bar(), 2000000 // 3)  # never back into the step before
        lib.mods_saving(2, 1, 1)
        self.assertEqual(lib.mods_progress(91000), 1000000)
        self.assertEqual(lib.mods_count_text(), b'')
        lib.mods_plan(0, 0)  # one step (no plan): the step's bar is the screen's
        bar = lib.mods_progress(92000)
        self.assertEqual(lib.mods_plan_bar(), bar)

    def test_bytes_are_counted_in_mib(self):
        """An adoption's bytes (an OS file, the content) in MiB, tenths under 10 MiB, the bar following the same
        count; a total that grows (the content as it lists it) never moves the bar back."""
        lib = self.lib
        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        lib.mods_plan(3, 6)
        for done, total, text in (
            (0, 2_700_000, b'0.0 of 2.6 MiB'),
            (1 << 20, 2_700_000, b'1.0 of 2.6 MiB'),
            (2_700_000, 2_700_000, b'2.5 of 2.6 MiB'),
            ((10 << 20) - 1, (10 << 20) - 1, b'9.9 of 10.0 MiB'),
            (10 << 20, 10 << 20, b'10 of 10 MiB'),
        ):
            lib.mods_count(done, total, 1, 1)
            self.assertEqual(lib.mods_count_text(), text)
            self.assertEqual(lib.mods_progress(0), done * 1000000 // total)
        lib.mods_count(52 << 20, 125_791_215, 1, 1)  # more listed: the bar holds until the count passes it
        self.assertEqual(lib.mods_count_text(), b'52 of 120 MiB')
        self.assertEqual(lib.mods_progress(0), 1000000)

    def test_passes_over_one_file_share_the_step(self):
        """An OS file copied, then read back: each pass half the step's bar, so it never goes back; a later job
        in the same step holds it."""
        lib = self.lib
        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        lib.mods_plan(2, 6)
        lib.mods_passes(1 << 5 | 1 << 6)
        bars = []
        for phase in (5, 6):
            for done in (0, 1_000_000, 2_000_000):
                lib.mods_count(done, 2_000_000, 1, phase)
                bars.append(lib.mods_progress(0))
        self.assertEqual(bars, [0, 250000, 500000, 500000, 750000, 1000000])
        lib.mods_passes(1 << 1)  # the next OS's hash, in the same step
        lib.mods_count(1_000_000, 2_000_000, 1, 1)
        self.assertEqual(lib.mods_progress(0), 1000000)

    def test_update_draws_the_usb_mark_and_line(self):
        """On the progress screen a change of the USB mark or the activity line is drawn by an update as a full repaint
        draws it: the mark at the top right, exactly where every other page has it, and nothing at the bottom right; the
        line under the dots, between the step and the count, where a note would be."""
        lib, fb = self.lib, self.fb
        lib.mods_reset()
        lib.mods_saving(0, 0, 0)
        lib.mods_plan(2, 3)
        lib.mods_count(60, 120, 0, 0)
        lib.mods_progress(5200)
        try:
            lib.ui_chrome(b'build 186', 0, b'')
            lib.mods_draw(fb)
            for usb, line in (
                (1, b''),
                (5, b''),
                (1, b'USB: installing XY Forever'),
                (0, b'USB: installing XY Forever'),
                (0, b''),
            ):
                lib.ui_chrome(b'build 186', usb, line)
                lib.mods_update(fb)
                header = [self.pixel(x, y) for x in range(400, P.WIDTH) for y in range(26)]
                self.assertEqual(CHIP in header, bool(usb))
                self.assertFalse(any(self.pixel(x, y) for x in range(328, P.WIDTH) for y in range(188, P.HEIGHT)))
                left = [self.pixel(x, y) for x in range(23, 80) for y in range(167, 185)]
                self.assertIn(GREY, left)  # "step 2 of 3", grey
                self.assertNotIn(FG, left)
                self.assertEqual(
                    any(self.pixel(x, y) == FG for x in range(95, 328) for y in range(167, 185)), bool(line)
                )
                updated = list(fb)
                lib.ui_render_end(fb, b'a page', b'', b'')
                self.assertEqual(header, [self.pixel(x, y) for x in range(400, P.WIDTH) for y in range(26)])
                lib.mods_draw(fb)
                self.assertEqual(updated, list(fb), (usb, line))
        finally:
            lib.ui_chrome(b'build 186', 0, b'')

    def test_a_note_stands_in_the_middle(self):
        """ "stopping" is centred under the dots, with a step or without; the longest note too, clear of the widest step
        and count; a USB line too long for that starts after the step and ends before the count."""
        lib, fb = self.lib, self.fb

        def spans():  # the step's, the note's and the count's columns
            lib.mods_draw(fb)
            tones = [{self.pixel(x, y) for y in range(167, 185)} - {0} for x in range(P.WIDTH)]
            note = [x for x in range(110, 360) if FG in tones[x]]
            step = [x for x in range(note[0]) if GREY in tones[x]]
            return step, note, [x for x in range(note[-1] + 1, P.WIDTH) if FG in tones[x]]

        def start(stage, plan, line=b''):
            lib.mods_reset()
            lib.mods_saving(stage, 0, 0)
            lib.mods_plan(plan, 14 if plan else 0)
            lib.mods_count(4888, 4888, 0, 0)
            lib.mods_progress(1000)
            lib.ui_chrome(b'v0.1.0', 1, line)

        try:
            for stage in 0, 1:  # "stopping", "stopping after the changes"
                for plan in 0, 12:
                    start(stage, plan)
                    press(lib, M1)
                    step, note, count = spans()
                    self.assertEqual(bool(step), bool(plan))
                    self.assertAlmostEqual((note[0] + note[-1]) / 2, 240, delta=2)
                    self.assertGreater(note[0] - max(step, default=0), 20)
                    self.assertGreater(count[0] - note[-1], 20)
            start(1, 12, b'USB is stuck: reconnect the cable.')
            step, note, count = spans()
            self.assertGreater(note[0] - step[-1], 10)
            self.assertGreater(count[0] - note[-1], 10)
        finally:
            lib.ui_chrome(b'v0.1.0', 0, b'')

    def test_nothing_stops_the_first_start(self):
        """Setting up: no "stop", m1 does nothing, and the title stays while the line under the dots names the step."""
        lib, fb = self.lib, self.fb
        shown = []
        for step, title in (1, b'Checking the OS'), (3, b'Reading content'):
            lib.mods_reset()
            lib.mods_setup(True)
            lib.mods_saving(0, 0, 0)
            lib.mods_progress_title(title)
            lib.mods_plan(step, 6)
            lib.mods_progress(1000)
            self.assertNotEqual(press(lib, M1), REDRAW)
            lib.mods_draw(fb)
            self.assertFalse(any(self.pixel(x, y) for x in range(P.WIDTH) for y in range(188, P.HEIGHT)))
            head, line = (range(26), range(167, 185))
            shown.append([[self.pixel(x, y) for x in range(320) for y in rows] for rows in (head, line)])
        self.assertEqual(shown[0][0], shown[1][0])
        self.assertNotEqual(shown[0][1], shown[1][1])
        lib.mods_reset()

    def test_the_count_groups_thousands_with_a_comma(self):
        """A count over 999 has commas, and all of what is done is white: "1,234" of "1,234 of 1,816"."""
        lib, fb = self.lib, self.fb
        lib.mods_reset()
        lib.mods_saving(1, 1234, 1816)
        lib.mods_progress(1000)
        lib.mods_draw(fb)
        self.assertEqual(lib.mods_count_text(), b'1,234 of 1,816')

        def columns(tone):
            return [x for x in range(328, 458) if any(self.pixel(x, y) == tone for y in range(167, 185))]

        white, grey = columns(FG), columns(GREY)
        self.assertGreater(max(white) - min(white), 20)  # five characters, not the "1" alone
        self.assertLess(max(white), min(grey))


if __name__ == '__main__':
    unittest.main()
