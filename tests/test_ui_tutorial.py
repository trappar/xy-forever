"""The tutorial's pictures (target/ui/tutorial_view.cpp)."""

import unittest

import ui_preview as P


def green(rows, x, y):
    return rows[y][3 * x + 1]


def covered(rows, x, y, reach, under, full):
    """How much of each pixel within reach of x, y is drawn in full's colour over under's, by its green: {its middle: of 1}."""
    return {
        (i + 0.5, j + 0.5): min(1.0, max(0.0, (green(rows, i, j) - under) / (full - under)))
        for i in range(int(x - reach), int(x + reach) + 1)
        for j in range(int(y - reach), int(y + reach) + 1)
        if (i + 0.5 - x) ** 2 + (j + 0.5 - y) ** 2 < reach**2
    }


def weighed(ink, axis):
    return sum(p[axis] * a for p, a in ink.items()) / sum(ink.values())


def off_centre(rows, x, y, r, under, full, beside, mark, reach):
    """How far the mark's ink (green `mark` on `beside`, within reach) is from the middle of the circle drawn about x, y
    (radius r, colour full on under): horizontally by its weight, vertically by the middle of its box."""
    for _ in range(3):  # about the middle found, so that the first guess doesn't pull it
        inside = covered(rows, x, y, r - 1.2, under, full)
        drawn = covered(rows, x, y, r + 1.2, under, full)
        disc = {p: 1.0 if p in inside else a for p, a in drawn.items()}
        x, y = weighed(disc, 0), weighed(disc, 1)
    ink = covered(rows, x, y, reach, beside, mark)
    at = [p[1] for p, a in ink.items() if a > 0.05]
    return weighed(ink, 0) - x, (min(at) + max(at)) / 2 - y


BAND_TOP = 167  # the band's first row


def band_of(rows):
    """The green of the band's colour."""
    return green(rows, 240, BAND_TOP + 1)


def box(rows, x0, x1, y0, y1, under):
    """The box (left, top, right, bottom) around what is drawn on `under` between columns x0, x1 and rows y0, y1."""
    at = [(x, y) for x in range(x0, x1) for y in range(y0, y1) if abs(green(rows, x, y) - under) > 30]
    xs, ys = [p[0] for p in at], [p[1] for p in at]
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1


class TutorialPictures(unittest.TestCase):
    def test_plays_bar_drawn_column_by_column_is_the_whole_picture(self):
        """What each picture adds while PLAY is held, against the page drawn whole at that time."""
        lib = P.build()
        held, whole = P.framebuffer(lib), P.framebuffer(lib)
        P.tutorial(lib, '01')
        lib.tutorial_draw(held, 3000)
        lib.tutorial_key(P.PLAY, True, 3000)
        edge = None
        for ms in range(3000, 3900, 17):
            _, right = lib.tutorial_fill(held, ms, ms == 3000)
            if edge is not None:  # 468 pixels over 900 ms, including the first refresh
                self.assertIn(right - edge, (8, 9), ms)
            edge = right
            lib.tutorial_draw(whole, ms)
            self.assertEqual(bytes(held), bytes(whole), ms)

    def page(self, lib, name):
        fb = P.framebuffer(lib)
        ms = P.tutorial(lib, name)
        lib.tutorial_draw(fb, ms)
        return P.pixels(fb)

    def test_the_marks_in_circles_look_centred(self):
        """PLAY's sign on the first step's OP-XY; the buttons' numbers and PLAY's sign in the band's keys, whose circles also
        sit in the middle of their squares. A number's ink is within half a pixel of the middle (it moves by whole pixels),
        PLAY's triangle within a quarter."""
        lib = P.build()
        play = self.page(lib, '01')
        on = green(play, 122, 101)
        cases = [  # name, picture, the circle, the colour beside the mark, the mark's, its reach, allowed sideways
            ("the OP-XY's PLAY", play, (129, 101, 10, green(play, 129, 90), on), on, 0, 6.8, 0.25),
        ]
        for name, step, sideways in (
            ('button 1', '08', 0.5),
            ('button 2', '09-there-help', 0.5),
            ('button 4', '10-help', 0.5),
            ('PLAY', '01', 0.25),
        ):
            rows = self.page(lib, step)
            band = band_of(rows)
            left, above, right, below = box(rows, 4, 34, BAND_TOP + 2, 190, band)
            x, y = (left + right) / 2, (above + below) / 2
            ink = green(rows, int(x) - 10, int(y))  # the key's outline
            cases.append((name, rows, (x, y, 7.5, band, ink), band, ink, 6.0, sideways))
        for name, rows, circle, beside, mark, reach, sideways in cases:
            with self.subTest(name):
                x, y = off_centre(rows, *circle, beside, mark, reach)
                self.assertAlmostEqual(x, 0, delta=sideways)
                self.assertAlmostEqual(y, 0, delta=0.25)

    def test_a_named_control_is_drawn_and_its_label_lit(self):
        """The words start at the same place beside every sign, and further left without one; of the buttons' labels only
        the one of the button named stands on the band's colour."""
        lib, labels = P.build(), {1: 49, 2: 177, 3: 305, 4: 433}
        named = {'01': 0, '02': 0, '03-help': 0, '04': 0, '05-there': 0, '06': 0, '07': 1, '08': 1}
        named |= {'09-there-help': 2, '10-help': 4}
        for name in P.TUTORIAL_PICTURES:
            if name not in named and name not in ('03', '05', '06-past', '09', '09-there', '10'):
                continue
            with self.subTest(name):
                rows = self.page(lib, name)
                band = band_of(rows)
                if name in named:
                    left, _, right, _ = box(rows, 3, 35, BAND_TOP + 2, 189, band)
                    self.assertAlmostEqual((left + right) / 2, 18, delta=0.25)
                words = box(rows, 33 if name in named else 3, 300, 170, 189, band)
                self.assertIn(words[0], (38, 39, 40) if name in named else (12, 13, 14))
                lit = [n for n, x in labels.items() if green(rows, x, 195) == band]
                self.assertEqual(lit, [named[name]] if named.get(name) else [])


if __name__ == '__main__':
    unittest.main()
