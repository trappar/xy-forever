"""The menu's tutorial in the simulator (target/ui/tutorial.hpp, key_ui): offered once a first setup ended, started from
Settings, and nothing done in it reaches the OP-XY."""

import struct
import unittest

import pytest
from sim_base import UNAVAILABLE, tree
from test_sim_adopt import M1, M4, PLAY, SETUP_DONE, STOP, AdoptBase, seeder

from xy_forever import usb_proto as P
from xyf_dev import sim

M2, KNOB1, KNOB2 = M1 + 1, 10, 11


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class Tutorial(AdoptBase):
    def offered(self):
        self.start(play=False, seed=seeder({}))
        self.connect()
        self.wait(lambda: self.setup_record() == SETUP_DONE, 'the setup done')
        self.wait(lambda: self.shown()[-1:] == ['tutorial'], 'the tutorial offered')
        self.sim.settle()

    def from_settings(self):
        self.offered()
        self.skip_tutorial()
        self.open_settings()

    def open_settings(self):
        self.turn(1, 3)  # settings, the last row
        self.real_key(KNOB1)
        self.turn(1, 5)
        self.real_key(KNOB1)
        self.assertEqual(self.at(), '2 step 1')

    def turn(self, knob, rows):
        for _ in range(abs(rows)):  # one detent at a time, slowly: one row each
            self.sim.control('knob %d %d' % (knob, 2 if rows > 0 else -2))
            self.sim.advance(300)

    def at(self):
        return self.lines('tutorial: page ')[-1]

    def held(self):
        """Every file on the OP-XY but the menu's log."""
        return {path: data for path, data in tree(self.root).items() if not path.startswith('xy-forever/log/')}

    def press(self, *keys):
        """Keys in one key poll: the clock stands still while they come."""
        self.sim.set('hold_clock', 1)
        self.sim.advance(1)
        self.tap(*keys)
        self.sim.set('hold_clock', 0)

    def tap(self, *keys):
        for key in keys:
            for down in (1, 0):
                self.assertTrue(self.sim.control('realkey %d %d' % (key, down)).get('ok'))

    def acts(self):
        """What each step asks for."""
        return (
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
        )

    @pytest.mark.gate
    def test_a_first_setup_offers_it_and_all_of_it_changes_nothing(self):
        self.offered()
        before, status = self.held(), self.sim.status()
        self.real_key(M4)
        for step, act in enumerate(self.acts(), 1):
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
    def test_settings_start_it_and_no_screen_saver_covers_it(self):
        self.from_settings()
        idle = 61_000  # past the screen saver's time
        self.sim.advance(idle)
        self.assertEqual((self.at(), self.shown()[-1]), ('2 step 1', 'tutorial'))
        for act in self.acts():
            act()
        self.wait(lambda: self.at() == '5 step 11', 'the page about PLAY')
        self.sim.advance(idle)
        self.assertEqual((self.at(), self.shown()[-1]), ('5 step 11', 'tutorial'))
        self.sim.control('realkey %d 1' % PLAY)
        self.wait(lambda: self.at().startswith('6 '), 'the last page')
        self.sim.control('realkey %d 0' % PLAY)
        self.sim.advance(idle)
        self.assertEqual(self.lines('saver: on'), [])
        self.real_key(STOP)
        self.assertEqual(self.shown()[-1], 'menu')
        self.wait(lambda: self.lines('saver: on'), 'the screen saver, over Home again', most=80)

    def steps(self, last):
        """The tutorial offered, taken, and its steps before last done."""
        self.offered()
        self.real_key(M4)
        for act in self.acts()[: last - 1]:
            act()
        self.assertEqual(self.at(), '2 step %d' % last)

    @pytest.mark.gate
    def test_a_stuck_usb_link_does_not_end_it(self):
        """The step that asks for m4: the tutorial gone by itself, that m4 would start the firmware."""
        self.steps(10)
        self.sim.set('stall_replies', 1)
        self.dev.t.write(P.encode(P.STATUS, 7, b''))
        self.wait(lambda: 'USB is stuck: reconnect the cable.' in str(self.lines('menu: usb line: ')), 'the stuck link')
        self.sim.advance(1000)
        self.assertEqual((self.at(), self.shown()[-1]), ('2 step 10', 'tutorial'))
        self.press(M4)
        self.wait(lambda: self.at() == '5 step 11', 'the page about PLAY')
        self.assertFalse(self.in_os())

    def test_m4_right_behind_stop_starts_nothing(self):
        """Both in one key poll: the display still shows the tutorial."""
        self.from_settings()
        self.press(STOP, M4)
        self.wait(lambda: self.shown()[-1] == 'menu', 'home')
        self.sim.advance(3000)
        self.assertFalse(self.in_os())
        self.assertEqual(self.shown()[-1], 'menu')

    @pytest.mark.gate
    def test_a_press_that_boots_counts_once_home_was_read(self):
        """m4 (done) pressed twice, or m4 soon after STOP, starts nothing, also not later; once Home was on the
        display for 400 ms it starts the firmware."""
        self.steps(10)
        self.real_key(M4)
        self.wait(lambda: self.at() == '5 step 11', 'the page about PLAY')
        self.sim.control('realkey %d 1' % PLAY)
        self.wait(lambda: self.at().startswith('6 '), 'the last page')
        self.sim.control('realkey %d 0' % PLAY)
        self.sim.advance(100)

        def early(close):  # on a clock that only moves here
            self.sim.set('hold_clock', 1)
            self.tap(close, M4)
            for _ in range(3):
                self.sim.advance(100)
                self.tap(M4)
            self.assertEqual(self.shown()[-1], 'menu')
            self.sim.set('hold_clock', 0)
            self.sim.advance(2000)
            self.assertFalse(self.in_os())
            self.assertEqual((self.at()[0], self.shown()[-1]), ('0', 'menu'))

        early(M4)
        self.open_settings()
        early(STOP)
        self.press(M4)
        self.wait(self.in_os, 'the OS')

    @pytest.mark.gate
    def test_a_boot_a_computer_asked_for_that_fails_ends_it(self):
        """Home then says why, not covered by the tutorial."""
        self.steps(2)
        for image in (self.root / 'xy-forever/firmware').glob('*/os.ldr'):
            data = bytearray(image.read_bytes())
            data[-1] ^= 0xFF  # its CRC no longer matches its manifest
            image.write_bytes(bytes(data))
        self.assertEqual(self.dev.call(P.CONTINUE)[0], P.OK)
        self.wait(lambda: 'its file is damaged' in self.lines('menu (home): ')[-1], 'the refusal')
        self.sim.settle()
        self.assertEqual((self.at()[0], self.shown()[-2:]), ('0', ['starting', 'menu']))
        self.assertEqual(self.lines('menu: line: ')[-1].strip(), '')  # nothing over that reason

    def asked(self):
        """A computer's first request on a new connection: the question shows, and counts keys."""
        if self.dev:
            self.dev.t.close()
            self.dev = None
            self.sim.control('unplug')
        before = len(self.lines('trust: its keys count'))
        self.connect()
        self.assertEqual(self.dev.once(P.ids.JOB_STATUS, struct.pack('<I', 0))[0], P.ids.S_WAITING)
        self.wait(lambda: len(self.lines('trust: its keys count')) > before, 'the question read')
        self.assertEqual(self.shown()[-1], 'ask')

    def answered(self):
        self.press(M4)
        self.wait(lambda: self.shown()[-1] == 'tutorial', 'the step again')
        self.sim.advance(300)

    @pytest.mark.gate
    def test_the_usb_question_over_a_step_takes_what_is_pressed_and_turned(self):
        """A turn the step asks for solves nothing under it, m4 answers it alone, PLAY held across it ends nothing; the
        step comes back as it was."""
        self.offered()
        self.skip_tutorial()
        self.sim.ask = self.sim.play = True
        self.dev.t.close()
        self.dev = None
        self.sim.stop()
        (self.root / 'xy-forever/settings.json').write_bytes(sim.settings_text(confirm=True))
        self.sim.start()
        self.sim.settle()
        self.open_settings()
        acts = self.acts()
        for act in acts[:6]:
            act()
        self.turn(1, -1)
        self.assertEqual(self.at(), '2 step 7')
        self.asked()
        self.turn(2, 1)
        self.answered()
        self.assertEqual(self.at(), '2 step 7')
        self.turn(2, 1)
        for act in acts[7:9]:
            act()
        self.assertEqual(self.at(), '2 step 10')
        self.asked()
        self.answered()
        self.assertEqual(self.at(), '2 step 10')
        self.real_key(M4)
        self.wait(lambda: self.at() == '5 step 11', 'the page about PLAY')
        self.sim.control('realkey %d 1' % PLAY)
        self.sim.advance(200)
        self.asked()
        self.sim.advance(5000)
        self.answered()
        self.sim.advance(5000)
        self.sim.control('realkey %d 0' % PLAY)
        self.sim.advance(300)
        self.assertEqual((self.at(), self.shown()[-1]), ('5 step 11', 'tutorial'))
        self.assertFalse(self.in_os())

    @pytest.mark.gate
    def test_an_uninstall_a_computer_started_covers_the_step(self):
        """Its screen has the keys; one that fails leaves the step as it was."""
        self.steps(2)
        self.sim.set('a_slow_ms', 300)
        self.assertEqual(self.dev.call(P.ids.UNINSTALL_START, struct.pack('<I', 1))[0], P.OK)
        self.wait(lambda: self.shown()[-1] == 'uninstall', 'its screen')
        self.press(KNOB1)
        self.sim.advance(100)
        self.assertEqual((self.at(), self.shown()[-1]), ('2 step 2', 'uninstall'))
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: self.lines('menu: uninstall end: '), 'its end')
        self.press(M1)
        self.wait(lambda: self.shown()[-1] == 'tutorial', 'the step again')
        self.assertEqual(self.at(), '2 step 2')
        self.real_key(KNOB1)
        self.assertEqual(self.at(), '2 step 3')


if __name__ == '__main__':
    unittest.main()
