"""XY Forever pages: host-rendered device C++ (scale(), the Home page's menu images)."""

import unittest

import ui_preview as P


class UiPagesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def test_scale_matches_integer_math(self):
        import random

        rng = random.Random(7)
        cases = [
            (448, 1300000, 2000000),
            (100, 3, 4),
            (448, 0, 5),
            (448, 5, 0),
            (480, 124000000, 124000000),
            (95, 7, 3),
            (0xFFFFFFFF, 2, 4),
            (448, 2303624, 3488536),
            (0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF),
            (0xFFFFFFFF, 0xFFFFFFFF, 1),
            (0x10000, 0x10000, 1),
            # High word 0x80000000: at the overflow boundary, then with a carry on the first shift.
            (0x80000001, 0xFFFFFFFF, 0x80000000),
            (0x80000001, 0xFFFFFFFF, 0x80000001),
            (0x80000001, 0xFFFFFFFF, 0x80000002),
            (0x8000FFFF, 0xFFFF8000, 0x7FFFFFFF),
        ]
        cases += [(rng.getrandbits(32), rng.getrandbits(32), rng.getrandbits(32) | 1) for _ in range(2000)]
        for a, b, c in cases:
            expected = 0 if c == 0 else min(a * b // c, 0xFFFFFFFF)
            self.assertEqual(self.lib.ui_scale(a, b, c), expected, (a, b, c))

    def test_web_menu_image_is_current(self):
        from PIL import Image

        for key, (path, firmware) in P.WEB_MENUS.items():
            with self.subTest(key):
                fresh = b''.join(P.web_menu(self.lib, self.fb, firmware))
                with Image.open(path) as image:
                    committed = image.convert('RGB').resize((P.WIDTH, P.HEIGHT), Image.Resampling.NEAREST).tobytes()
                self.assertTrue(fresh == committed, f'the Home page shows an old {path.name}: mise run web-menu')


if __name__ == '__main__':
    unittest.main()
