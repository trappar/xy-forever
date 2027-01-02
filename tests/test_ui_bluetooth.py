"""The Bluetooth pages on the host: each page, the way to it and back, every text whole, and nothing that moves."""

import math
import unittest

import ui_preview as P
from ui_preview import KNOB1, M1, M2, M3, M4

MAIN, FIRMWARE, UNINSTALL, INSTALL, VERSIONS = 0, 9, 10, 12, 13  # menu Screen
OLD, NEW = 1, 2  # Bluetooth::App: 1.0.1, 1.0.2
LOOKS, READY, RUNS, DONE, STOPPED = range(5)  # Bluetooth::Phase
ROWS = (
    (b'opxy-121', b'OP-XY', b'1.2.1', 1, 1, 18842),
    (b'opxy-126', b'OP-XY', b'1.2.6', 1, 1, 19558),
    (b'open-xy', b'Open-XY', b'0.9.8', 2, 1, 21811),
)
BAR = range(167, 194)  # the rows of the hold's bar, the progress bar and a note


class BluetoothPages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def firmware(self, now=OLD, unfinished=0, have=(OLD, NEW), rows=ROWS, turn=30):
        self.lib.flow_library(list(rows), 0)
        self.lib.flow_storage(1)
        self.lib.flow_bluetooth(now, unfinished, sum(1 << v for v in have))
        self.lib.flow_key(KNOB1)
        self.lib.flow_turn(1, turn)
        self.at(FIRMWARE)

    def page(self, phase, power=2, cable=False, percent=0, title=b'', line=b''):
        self.lib.flow_bluetooth_page(phase, power, cable, percent, title, line)

    def install(self, **chip):
        self.firmware(**chip)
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
        return [[self.fb[(P.WIDTH - 1 - x) * P.STRIDE + y] for x in range(P.WIDTH)] for y in range(P.HEIGHT)]

    def changed(self, a, b):
        return {y for y in range(P.HEIGHT) if a[y] != b[y]}

    def test_the_way_there_and_back(self):
        self.firmware()
        self.draw()
        self.lib.flow_key(KNOB1)
        self.at(VERSIONS)
        self.draw()
        self.lib.flow_key(M1)
        self.at(FIRMWARE)
        self.assertEqual(self.lib.flow_base(), len(ROWS))  # its row again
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

    def test_the_row_is_there_only_with_something_to_install(self):
        for now, have, there in (
            (OLD, (NEW,), True),
            (OLD, (OLD, NEW), True),
            (NEW, (OLD,), True),
            (OLD, (OLD,), False),
            (NEW, (NEW,), False),
            (0, (OLD, NEW), False),  # no answer
        ):
            with self.subTest(now=now, have=have):
                self.firmware(now, have=have)
                self.assertEqual(self.lib.flow_base(), len(ROWS) if there else len(ROWS) - 1)
                self.lib.flow_key(KNOB1)
                self.assertEqual(self.lib.flow_screen() == VERSIONS, there)
        self.firmware(0, unfinished=NEW, have=())
        self.assertEqual(self.lib.flow_base(), len(ROWS))

    def test_the_list_stays_where_it_is_as_the_row_appears(self):
        for count in 1, 5, 6, 7:
            for turn in -30, 30:
                with self.subTest(count=count, turn=turn):
                    self.firmware(0, have=(), rows=(ROWS * 3)[:count], turn=turn)
                    before = self.draw()
                    self.lib.flow_bluetooth(OLD, 0, 1 << NEW)
                    after = self.draw()
                    edge = P.WIDTH - 6  # (the scroll bar: one row more)
                    for y in range(P.HEIGHT):
                        if before[y][:edge] != after[y][:edge]:
                            self.assertFalse(any(before[y][:edge]), y)  # only where nothing was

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
        self.firmware(OLD, unfinished=NEW)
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

    def test_the_row_names_only_a_version_that_was_seen_running(self):
        pictures = []
        for now in 0, OLD, NEW:  # no application, and either version
            self.firmware(now, unfinished=NEW)
            pictures.append(self.draw())
        self.assertEqual(pictures[0], pictures[1])
        self.assertEqual(pictures[0], pictures[2])
        row = lambda: [line[30:200] for line in self.draw()[110:135]]  # its name
        bare = row()
        self.firmware(OLD)
        self.assertNotEqual(bare, row())

    def test_from_the_page_it_opened_on_back_leads_home(self):
        """After an install that did not finish XY Forever opens on its page before it asked for the files: the versions are
        not known, also once the look found that nothing had been erased."""
        self.firmware(OLD, unfinished=NEW)
        self.lib.flow_key(KNOB1)
        self.lib.flow_bluetooth(OLD, 0, 0, True)
        self.lib.flow_key(M1)
        self.at(MAIN)

    def test_every_end_fits(self):
        self.install()
        power = b'Connect USB power, or charge the battery to more than 50%.'
        cycle = b'Turn the OP-XY off and on. Then open this page.'
        for title, line in (
            (b'The test stopped before the erase', b'Bluetooth is still 1.0.1.'),
            (b'This build is for the emulator only', b''),
            (b'The power changed', power),
            (b"XY Forever can't save the progress", b'Bluetooth is still 1.0.1.'),
            (b'Bluetooth 1.0.2 does not start', b'Install it again.'),
            (b'The Bluetooth file is damaged', b'Add OP-XY 1.2.6 again on the website.'),
            (b'The installation began on a different chip', b''),
            (b'Bluetooth does not answer', cycle),
            (b'Bluetooth gave a wrong answer', cycle),
            (b'XY Forever stopped the installation', b'Install it again before you boot.'),
            (b'The Bluetooth installation did not finish', b'Install 1.0.1 again first.'),
            (b"XY Forever can't repair Bluetooth", b'It has no record of this chip.'),
        ):
            with self.subTest(title=title):
                self.page(STOPPED, title=title, line=line)
                self.draw()

    def test_the_waves_only_fade_and_stand_still_once_the_hold_is_complete(self):
        """Each ring of dots is from 0.45 of its light up to all of it in 3.2 s, the next one a fifth of a turn later. No
        picture is asked for outside the time before the hold."""
        self.install()
        for phase in LOOKS, READY, RUNS, DONE, STOPPED:
            self.page(phase, title=b'x')
            self.draw()
            self.assertEqual(bool(self.lib.ui_moves()), phase == READY, phase)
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
                self.firmware(NEW, have=have)
                self.lib.flow_key(M1)
                self.lib.flow_turn(1, 9)
                self.lib.flow_key(KNOB1)  # settings
                self.lib.flow_turn(1, 30)
                self.lib.flow_key(KNOB1)
                self.at(UNINSTALL)
                self.draw()
                self.lib.flow_key(M2)
                self.at(INSTALL if goes else UNINSTALL)
        self.firmware(NEW, have=(OLD,))
        self.lib.flow_key(M1)
        self.lib.flow_turn(1, 9)
        self.lib.flow_key(KNOB1)
        self.lib.flow_turn(1, 30)
        self.lib.flow_key(KNOB1)
        self.lib.flow_key(M2)
        self.assertTrue(self.lib.flow_bluetooth_state()[2])
        self.page(DONE, title=b'Bluetooth 1.0.1 is installed')
        self.draw()
        self.lib.flow_key(M1)
        self.at(UNINSTALL)


if __name__ == '__main__':
    unittest.main()
