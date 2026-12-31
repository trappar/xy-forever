"""The menu's tutorial in the simulator (target/ui/tutorial.hpp, key_ui): offered once a first setup ended, started from
Settings, and nothing done in it reaches the OP-XY."""

import unittest

import pytest
from sim_base import UNAVAILABLE, tree
from test_sim_adopt import M1, M4, PLAY, SETUP_DONE, STOP, AdoptBase, seeder

M2, KNOB1, KNOB2 = M1 + 1, 10, 11


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Tutorial(AdoptBase):
    def offered(self):
        self.start(play=False, seed=seeder({}))
        self.connect()
        self.wait(lambda: self.setup_record() == SETUP_DONE, 'the setup done')
        self.wait(lambda: self.shown()[-1:] == ['tutorial'], 'the tutorial offered')
        self.sim.settle()

    def turn(self, knob, rows):
        for _ in range(abs(rows)):  # one detent at a time, slowly: one row each
            self.sim.control('knob %d %d' % (knob, 2 if rows > 0 else -2))
            self.sim.advance(300)

    def at(self):
        return self.lines('tutorial: page ')[-1]

    def held(self):
        """Every file on the OP-XY but the menu's log."""
        return {path: data for path, data in tree(self.root).items() if not path.startswith('xy-forever/log/')}

    @pytest.mark.gate
    def test_a_first_setup_offers_it_and_all_of_it_changes_nothing(self):
        self.offered()
        before, status = self.held(), self.sim.status()
        self.real_key(M4)
        for step, act in enumerate(
            (
                lambda: (self.turn(1, 1), self.real_key(KNOB1)),
                lambda: self.real_key(KNOB1),
                lambda: self.real_key(M1),
                lambda: self.real_key(M1),
                lambda: self.real_key(M2),
                lambda: self.real_key(M1),
                lambda: (self.turn(1, -1), self.turn(2, 1)),
                lambda: (self.turn(1, 2), self.real_key(KNOB1)),
                lambda: (self.turn(2, 1), self.real_key(KNOB2)),
                lambda: self.real_key(M4),
            ),
            1,
        ):
            self.assertEqual(self.at(), '2 step %d' % step)
            act()
        self.wait(lambda: self.at() == '5 step 11', 'the page about PLAY')
        self.sim.control('realkey %d 1' % PLAY)
        self.sim.advance(400)
        self.sim.control('realkey %d 0' % PLAY)  # let go too early
        self.sim.advance(2000)
        self.assertEqual(self.at(), '5 step 11')
        self.sim.control('realkey %d 1' % PLAY)
        self.wait(lambda: self.at().startswith('6 '), 'the last page')
        self.sim.control('realkey %d 0' % PLAY)
        self.real_key(M4)
        self.assertEqual(self.shown()[-1], 'menu')
        self.assertFalse(self.in_os())
        self.assertEqual(self.held(), before)
        self.assertEqual(self.sim.status()['rw_mounts'], status['rw_mounts'])
        self.assertNotIn('progress', self.shown()[self.shown().index('tutorial') :])
        self.sim.control('power play')  # offered once
        self.wait(lambda: self.shown()[-1:] == ['menu'], 'home')
        self.sim.advance(1000)
        self.assertEqual(self.shown()[-1], 'menu')

    @pytest.mark.gate
    def test_settings_start_it_and_the_screen_saver_goes_back_to_the_step(self):
        self.offered()
        self.skip_tutorial()
        self.turn(1, 3)  # settings, the last row
        self.real_key(KNOB1)
        self.turn(1, 5)
        self.real_key(KNOB1)
        self.assertEqual(self.at(), '2 step 1')
        self.turn(1, 1)
        self.real_key(KNOB1)
        self.assertEqual(self.at(), '2 step 2')
        self.wait(lambda: self.lines('saver: on'), 'the screen saver', most=80)
        for key in (KNOB1, KNOB1):  # the first wakes it, the second is the step's
            self.assertEqual(self.at(), '2 step 2')
            self.real_key(key)
        self.assertEqual(self.at(), '2 step 3')
        self.real_key(STOP)
        self.assertEqual(self.shown()[-1], 'menu')


if __name__ == '__main__':
    unittest.main()
