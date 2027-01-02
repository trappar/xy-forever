"""The Bluetooth pages on the host: each page, the way to it and back, every text whole, and nothing that moves."""

import math
import unittest

import ui_preview as P
from ui_preview import KNOB1, M1, M2, M3, M4

MAIN, UNINSTALL, INSTALL, VERSIONS, DEVICE = 0, 10, 12, 13, 14  # menu Screen
OLD, NEW = 1, 2  # Bluetooth::App: 1.0.1, 1.0.2
LOOKS, READY, RUNS, DONE, STOPPED = range(5)  # Bluetooth::Phase
BAR = range(167, 194)  # the rows of the hold's bar, the progress bar and a note


class BluetoothPages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def device(self, now=OLD, unfinished=0, have=(OLD, NEW), row=0):
        self.lib.flow_start(1)
        self.lib.flow_storage(1)
        self.lib.flow_bluetooth(now, unfinished, sum(1 << v for v in have))
        self.lib.flow_turn(1, 2)
        self.lib.flow_key(KNOB1)
        self.at(DEVICE)
        self.lib.flow_turn(1, row)

    def page(self, phase, power=2, cable=False, percent=0, title=b'', line=b''):
        self.lib.flow_bluetooth_page(phase, power, cable, percent, title, line)

    def install(self, **chip):
        self.device(**chip)
        self.lib.flow_key(KNOB1)
        self.lib.flow_key(M3)
        self.at(INSTALL)

    def at(self, screen):
        self.assertEqual(self.lib.flow_screen(), screen)

    def draw(self):
        """The screen as rows of pixels; nothing cut, nothing that touches its neighbour."""
        self.lib.ui_cuts(), self.lib.ui_touches()
        self.lib.flow_draw(self.fb, b'')
        self.assertEqual((self.lib.ui_cuts(), self.lib.ui_touches()), (0, 0))
        pixels = memoryview(self.fb).cast('B').cast('H')
        right = (P.WIDTH - 1) * P.STRIDE  # where a row begins: each next pixel a stride before it
        return [pixels[right + y :: -P.STRIDE].tolist() for y in range(P.HEIGHT)]

    def changed(self, a, b):
        return {y for y in range(P.HEIGHT) if a[y] != b[y]}

    def test_the_way_there_and_back(self):
        self.device()
        self.draw()
        self.lib.flow_key(KNOB1)
        self.at(VERSIONS)
        self.draw()
        self.lib.flow_key(M1)
        self.at(DEVICE)
        self.assertEqual(self.lib.flow_device(), 0)  # its row again
        self.lib.flow_key(M3)
        self.lib.flow_key(KNOB1)
        self.at(INSTALL)
        self.assertEqual(self.lib.flow_bluetooth_state()[0], NEW)
        for phase in LOOKS, READY, DONE, STOPPED:
            self.page(phase, title=b'Bluetooth 1.0.2 is installed')
            self.draw()
        self.lib.flow_key(M1)
        self.at(VERSIONS)
        self.lib.flow_turn(1, 1)
        self.lib.flow_key(M3)  # the one that is installed
        self.at(VERSIONS)

    def test_the_row_is_always_there_with_the_chips_version(self):
        column = lambda rows, x0, x1: [line[x0:x1] for line in rows[30:190]]
        drawn = {}
        for now, unfinished in (0, 0), (OLD, 0), (NEW, 0), (0, NEW), (OLD, NEW), (NEW, NEW):
            for have in (), (OLD, NEW):
                with self.subTest(now=now, unfinished=unfinished, have=have):
                    self.device(now, unfinished, have)
                    rows = self.draw()
                    beside, says = column(rows, 176, 306), column(rows, 312, P.WIDTH)
                    self.assertEqual(any(map(any, beside)), bool(now or unfinished))
                    key = 'again' if unfinished else now  # (then no version: nobody saw it start)
                    self.assertEqual(drawn.setdefault(key, (beside, says)), (beside, says))
                    self.lib.flow_key(KNOB1)
                    self.at(INSTALL if unfinished else VERSIONS)
        self.assertEqual(len({str(drawn[now][0]) for now in drawn}), 4)
        self.assertEqual(drawn[0][1], drawn[OLD][1])
        self.assertEqual(drawn[0][1], drawn[NEW][1])
        self.assertNotEqual(drawn[0][1], drawn['again'][1])

    def test_the_rows_text_is_whole_over_the_status_box(self):
        self.addCleanup(self.lib.ui_chrome, b'v0.1.0', 0, b'')
        for unfinished in 0, NEW:
            self.device(unfinished=unfinished)
            self.lib.ui_chrome(b'v0.1.0', 1, b'USB: checking files')
            self.draw()
            self.lib.ui_chrome(b'v0.1.0', 0, b'')

    def test_without_a_file_nothing_installs(self):
        self.device(have=())
        self.lib.flow_key(KNOB1)
        for turn in -1, 1:
            self.lib.flow_turn(1, turn)
            self.draw()
            for key in M3, KNOB1:
                self.lib.flow_key(key)
                self.at(VERSIONS)

    def test_nothing_shifts_from_the_hold_to_the_end(self):
        self.install()
        self.page(READY)
        ready = self.draw()
        self.lib.flow_hold(M2, 1)
        self.lib.flow_held(500)
        held = self.draw()
        self.assertTrue(self.changed(ready, held))
        self.assertLessEqual(self.changed(ready, held), set(BAR))
        self.lib.flow_hold(M2, 0)
        early = self.draw()  # "Hold the button until the bar is full."
        self.assertLessEqual(self.changed(ready, early), set(BAR))
        self.lib.flow_hold(M2, 1)
        self.assertEqual(self.draw()[180][470], ready[180][470])  # the note goes as the next hold begins
        self.page(RUNS, percent=30)
        runs = self.draw()
        edge = lambda rows: [y for y in BAR if all(rows[y][10:470:20])]
        self.assertEqual(edge(held)[0], edge(runs)[0])
        self.assertEqual(edge(held)[-1], edge(runs)[-1])
        self.page(RUNS, percent=31)
        self.assertLessEqual(self.changed(runs, self.draw()), set(BAR))
        self.page(DONE, title=b'Bluetooth 1.0.2 is installed')
        done = self.draw()
        self.assertEqual(runs[30:125], done[30:125])  # the picture

    def test_the_question_and_what_not_now_says(self):
        self.device()
        for by in b'OP-XY 1.2.6', b'OP-XY 10.20.30.40':  # room for a longer one
            self.lib.flow_bluetooth_asks(by, 0)
            self.at(INSTALL)
            drawn = [self.draw() for power in (2, 1, 0) if self.page(READY, power) is None]
            self.assertTrue(self.changed(drawn[0], drawn[1]))
            self.lib.flow_key(M1)
            self.at(DEVICE)
            self.draw()

    def test_the_bar_drawn_over_the_last_one_is_as_a_new_one(self):
        """Every place it can have, a step after another: the digits change under the bar, its edge inside them too."""
        self.install()
        full = self.lib.flow_bar_full()
        for step in 15, 151, 2000:
            self.page(RUNS)
            self.draw()
            for bar in [*range(0, full, step), full]:
                self.assertTrue(self.lib.flow_bar_same(self.fb, bar), (step, bar))
            self.assertEqual(self.lib.flow_bar_columns(self.fb, full), 0)  # nothing new: nothing drawn

    def test_no_key_does_anything_during_the_install(self):
        self.install()
        self.page(RUNS, percent=30)
        for key in KNOB1, M1, M2, M3, M4, P.STOP:
            self.assertEqual(self.lib.flow_key(key), 0)
            self.at(INSTALL)

    def test_a_hold_needs_power(self):
        self.install()
        for power in 0, 1:  # not read yet, too low
            self.page(READY, power)
            before = self.draw()
            self.lib.flow_hold(M2, 1)
            self.assertEqual(self.draw(), before)
            self.lib.flow_hold(M2, 0)

    def test_an_unfinished_install(self):
        self.device(OLD, unfinished=NEW)
        self.draw()
        self.lib.flow_key(KNOB1)  # its page at once
        self.at(INSTALL)
        for cable in False, True:
            self.page(READY, cable=cable)
            self.draw()
            self.assertFalse(self.lib.ui_moves())
        self.lib.flow_key(M4)  # no boot
        self.at(INSTALL)
        self.draw()
        self.lib.flow_key(M1)
        self.at(MAIN)
        self.draw()

    def test_from_the_page_it_opened_on_back_leads_home(self):
        """After an install that did not finish XY Forever opens on its page before it asked for the files: the versions are
        not known, also once the look found that nothing had been erased."""
        self.device(OLD, unfinished=NEW)
        self.lib.flow_key(KNOB1)
        self.lib.flow_bluetooth(OLD, 0, 0, True)
        self.lib.flow_key(M1)
        self.at(MAIN)

    def test_every_end_fits(self):
        self.install()
        power = b'Connect USB power, or charge the battery to more than 50%.'
        cycle = b'Turn the OP-XY off and on, then open this page.'
        for title, line in (
            (b'The test stopped before the erase', b'Bluetooth is still 1.0.1.'),
            (b'The power changed', power),
            (b"XY Forever can't save the progress", b'Bluetooth is still 1.0.1.'),
            (b'Bluetooth 1.0.2 does not start', b'Install it again.'),
            (b'The Bluetooth file is damaged', b'Add OP-XY 1.2.6 again on the website.'),
            (b'The installation began on a different chip', b''),
            (b'Bluetooth does not answer', cycle),
            (b'Bluetooth gave a wrong answer', cycle),
            (b'XY Forever stopped the installation', b'Install it again before you boot.'),
            (b'The Bluetooth installation did not finish', b'Install 1.0.1 again first.'),
        ):
            with self.subTest(title=title):
                self.page(STOPPED, title=title, line=line)
                self.draw()

    def test_the_waves_only_fade_and_stand_still_at_the_end(self):
        """Each ring of dots is from 0.45 of its light up to all of it in 3.2 s, the next one a fifth of a turn later. No
        picture is asked for before the chip answered, nor once the install ended."""
        self.install()
        for phase in LOOKS, READY, RUNS, DONE, STOPPED:
            self.page(phase, title=b'x')
            self.draw()
            self.assertEqual(bool(self.lib.ui_moves()), phase in (READY, RUNS), phase)
        self.page(READY)
        self.draw()
        dots = lambda: [
            self.fb[(P.WIDTH - 8 - 8 * x) * P.STRIDE + 33 + 8 * y] >> 5 & 63 for x in range(59) for y in range(11)
        ]
        peak, floor = dots(), dots()
        for ms in range(0, 3200, 160):
            self.lib.ui_light(self.fb, ms)
            now = dots()
            peak, floor = [*map(max, peak, now, strict=True)], [*map(min, floor, now, strict=True)]
        self.assertTrue(all(floor))  # no dot goes out
        moving = {(top, low) for top, low in zip(peak, floor) if top != low}
        self.assertTrue(moving)
        for top, low in moving:
            self.assertGreaterEqual(low, math.floor(top * 0.45) - 2)

    def test_uninstall_asks_for_101_first(self):
        for have, goes in ((OLD,), True), ((), False):
            with self.subTest(have=have):
                self.device(NEW, have=have, row=3)
                self.lib.flow_key(KNOB1)
                self.at(UNINSTALL)
                self.draw()
                self.lib.flow_key(M2)
                self.at(INSTALL if goes else UNINSTALL)
        self.device(NEW, have=(OLD,), row=3)
        self.lib.flow_key(KNOB1)
        self.lib.flow_key(M2)
        self.assertTrue(self.lib.flow_bluetooth_state()[2])
        self.page(DONE, title=b'Bluetooth 1.0.1 is installed')
        self.draw()
        self.lib.flow_key(M1)
        self.at(UNINSTALL)
        self.lib.flow_key(M1)
        self.at(DEVICE)
        self.assertEqual(self.lib.flow_device(), 3)


if __name__ == '__main__':
    unittest.main()
