"""The tutorial's pictures (target/ui/tutorial_view.cpp)."""

import unittest

import ui_preview as P


class TutorialPictures(unittest.TestCase):
    def test_plays_bar_drawn_column_by_column_is_the_whole_picture(self):
        """What each picture adds while PLAY is held, against the page drawn whole at that time."""
        lib = P.build()
        held, whole = P.framebuffer(lib), P.framebuffer(lib)
        P.tutorial(lib, '10')
        lib.tutorial_draw(held, 3000)
        lib.tutorial_key(P.PLAY, True, 3000)
        for ms in range(3000, 3900, 17):
            lib.tutorial_fill(held, ms, ms == 3000)
            lib.tutorial_draw(whole, ms)
            self.assertEqual(bytes(held), bytes(whole), ms)


if __name__ == '__main__':
    unittest.main()
