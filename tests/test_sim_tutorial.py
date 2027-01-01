"""The tutorial in the simulator (target/ui/tutorial.hpp, key_ui) with a page that follows it (menu.tutorial): open once a
first setup ended, from Settings or for the page, and nothing done in it reaches the OP-XY."""

import hashlib
import struct
import unittest
import zlib

import pytest
from sim_base import UNAVAILABLE, tree
from test_sim_adopt import M1, M4, SETUP_DONE, STOP, AdoptBase, seeder
from test_sim_hand_over import version

from xy_forever import usb_proto as P
from xyf_dev import sim

M3, KNOB1, KNOB2 = M1 + 2, 10, 11
NONE, OPEN, STOPPING, STOPPED, OVER = range(5)  # menu.tutorial's state
FIELDS = ('state', 'step', 'page', 'line', 'chosen', 'seen', 'control', 'worked', 'uses')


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
        self.assertEqual((self.at()[:8], self.shown()[-1]), ('1 step 0', 'tutorial'))

    def turn(self, knob, rows):
        for _ in range(abs(rows)):  # one detent at a time, slowly: one row each
            self.sim.control('knob %d %d' % (knob, 2 if rows > 0 else -2))
            self.sim.advance(300)

    def at(self):
        return self.lines('tutorial: stage ')[-1]

    def asks(self, action=0, step=0):
        """menu.tutorial, as the page asks it."""
        code, body = self.dev.call(P.ids.MENU_TUTORIAL, struct.pack('<3I', 2, action, step))
        self.assertEqual((code, len(body)), (P.OK, 40))
        return dict(zip(FIELDS, struct.unpack('<9I', body[4:]), strict=True))

    def told(self):
        return self.asks()['state']

    def begin_step(self, step):
        now = self.asks(2, step)
        self.assertEqual((now['state'], now['step']), (OPEN, step))
        self.wait(lambda: self.shown()[-1] == 'tutorial', 'the tutorial')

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
        """What ends each step from the second on; the page begins the second."""
        return (
            lambda: self.real_key(KNOB1),
            lambda: (self.turn(1, 1), self.real_key(KNOB1)),
            lambda: (self.real_key(M1), self.turn(1, 2), self.real_key(KNOB1)),
            lambda: (self.turn(2, 1), self.real_key(KNOB2)),
            lambda: (self.real_key(M1), self.real_key(M1)),
            lambda: (self.real_key(M3), self.real_key(M4)),
        )

    @pytest.mark.gate
    def test_a_first_setup_opens_it_and_all_of_it_changes_nothing(self):
        self.offered()
        before, status = self.held(), self.sim.status()
        self.assertEqual(self.told(), OPEN)
        self.begin_step(1)
        self.turn(1, 2)
        self.assertEqual((self.asks()['seen'], self.asks()['uses']), (0b1011, 2))
        self.begin_step(2)
        self.turn(1, -2)
        for step, act in enumerate(self.acts(), 2):
            self.assertEqual(self.asks()['step'], step)
            act()
        now = self.asks()
        self.assertEqual((now['step'], now['page'], now['control'], now['worked']), (8, 0, 12, 1))
        self.real_key(M4)
        self.assertEqual((self.told(), self.at()), (OPEN, '1 step 8'))
        self.real_key(STOP)
        self.assertEqual(self.told(), STOPPING)
        self.real_key(STOP)
        self.assertEqual((self.told(), self.shown()[-1]), (STOPPED, 'menu'))
        self.assertFalse(self.in_os())
        self.assertEqual(self.held(), before)
        self.assertEqual(self.sim.status()['rw_mounts'], status['rw_mounts'])
        self.assertNotIn('progress', self.shown()[self.shown().index('tutorial') :])
        self.sim.control('power play')  # once
        self.wait(lambda: self.shown()[-1:] == ['menu'], 'home')
        self.sim.advance(1000)
        self.assertEqual(self.shown()[-1], 'menu')

    @pytest.mark.gate
    def test_settings_open_it_without_a_page_for_long_and_a_page_that_went_goes_on(self):
        self.from_settings()
        idle = 61_000  # past the screen saver's time
        self.sim.advance(idle)
        self.assertEqual((self.at()[:8], self.shown()[-1]), ('1 step 0', 'tutorial'))
        self.begin_step(3)
        for _ in range(8):
            self.sim.advance(8000)
            self.assertEqual((self.told(), self.at()), (OPEN, '1 step 3'))
        self.sim.advance(10_500)
        self.assertEqual((self.at(), self.shown()[-1]), ('1 step 3, no page', 'tutorial'))
        self.sim.advance(idle)
        self.assertEqual(self.lines('saver: on'), [])
        self.assertEqual((self.asks()['page'], self.at()), (2, '1 step 3'))
        self.sim.advance(10_500)
        self.real_key(M1)  # end
        self.assertEqual(self.shown()[-1], 'menu')
        self.wait(lambda: self.lines('saver: on'), 'the screen saver, over Home again', most=80)

    @pytest.mark.gate
    def test_a_stuck_usb_link_does_not_end_it(self):
        """The step that asks for m4: the tutorial gone by itself, that m4 would start the firmware."""
        self.offered()
        self.begin_step(7)
        self.sim.set('stall_replies', 1)
        self.dev.t.write(P.encode(P.STATUS, 7, b''))
        self.wait(lambda: 'USB is stuck: reconnect the cable.' in str(self.lines('menu: usb line: ')), 'the stuck link')
        self.sim.advance(1000)
        self.assertEqual(self.shown()[-1], 'tutorial')
        self.press(M4)
        self.sim.advance(1000)
        self.assertEqual(self.shown()[-1], 'tutorial')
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
        """m4 soon after the page or STOP ended it starts nothing, also not later; once Home was on the
        display for 400 ms it starts the firmware."""
        self.offered()
        self.begin_step(7)

        def early(close, state):  # on a clock that only moves here
            self.sim.set('hold_clock', 1)
            close()
            self.tap(M4)
            for _ in range(3):
                self.sim.advance(100)
                self.tap(M4)
            self.assertEqual(self.shown()[-1], 'menu')
            self.sim.set('hold_clock', 0)
            self.sim.advance(2000)
            self.assertFalse(self.in_os())
            self.assertEqual((self.told(), self.shown()[-1]), (state, 'menu'))

        early(lambda: self.asks(1), NONE)
        self.assertEqual(self.asks(1)['state'], NONE)  # nothing to end: nothing holds Home back
        self.open_settings()
        early(lambda: self.tap(STOP), STOPPED)
        self.press(M4)
        self.wait(self.in_os, 'the OS')

    @pytest.mark.gate
    def test_a_boot_a_computer_asked_for_that_fails_ends_it(self):
        """Home then says why, not covered by the tutorial."""
        self.offered()
        self.begin_step(3)
        for image in (self.root / 'xy-forever/firmware').glob('*/os.ldr'):
            data = bytearray(image.read_bytes())
            data[-1] ^= 0xFF  # its CRC no longer matches its manifest
            image.write_bytes(bytes(data))
        self.assertEqual(self.dev.call(P.CONTINUE)[0], P.OK)
        self.wait(lambda: 'its file is damaged' in self.lines('menu (home): ')[-1], 'the refusal')
        self.sim.settle()
        self.assertEqual((self.told(), self.shown()[-2:]), (OVER, ['starting', 'menu']))
        self.assertEqual(self.lines('menu: line: ')[-1].strip(), '')  # nothing over that reason

    @pytest.mark.gate
    def test_a_page_asks_in_the_middle_of_an_upload(self):
        """The transfer goes on as if nobody had asked."""
        self.offered()
        self.begin_step(5)
        data = bytes(range(256)) * 16
        begin = b'/yaffs2/sent.bin\0' + struct.pack('<2I', 2 * len(data), zlib.crc32(2 * data))
        self.assertEqual(self.dev.call(P.ids.WRITE_BEGIN, begin + hashlib.sha256(2 * data).digest())[0], P.OK)
        for at in (0, len(data)):
            self.assertEqual(self.dev.call(P.ids.WRITE_DATA, struct.pack('<I', at) + data)[0], P.OK)
            self.assertEqual(self.asks()['step'], 5)
        self.assertEqual(self.dev.call(P.ids.WRITE_END)[0], P.OK)
        self.assertEqual((self.root / 'sent.bin').read_bytes(), 2 * data)
        self.assertEqual(self.shown()[-1], 'tutorial')

    @pytest.mark.sim
    def test_an_update_while_it_is_open_ends_on_home(self):
        """After a start without a restart as after an ordinary one: no tutorial, no practice page left."""
        self.offered()
        self.begin_step(7)
        data = version('tutorial')
        self.assertEqual(self.dev.stage(data), 0)
        self.assertEqual(self.dev.install(hashlib.sha256(data).digest())[:2], (0, len(data)))
        logged = len(self.log())
        self.assertEqual(self.dev.call(P.REBOOT, struct.pack('<I', 2))[0], 0)
        self.until(lambda: any('] frame: menu at' in x for x in self.log()[logged:]), 'Home')
        self.assertTrue([x for x in self.log()[logged:] if 'cold entry (hand-over)' in x])
        self.reconnect()
        self.sim.settle()
        self.assertEqual((self.told(), self.shown()[-1]), (NONE, 'menu'))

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
        """What the step asks for does nothing under it, and m4 answers it alone; the step comes back as it was."""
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
        self.asked()
        self.answered()
        self.begin_step(5)
        self.turn(2, 1)
        before = self.asks()
        self.asked()
        self.press(KNOB2)
        self.turn(2, 1)
        self.answered()
        self.assertEqual(self.asks(), before)
        self.begin_step(7)
        self.asked()
        self.answered()
        self.assertEqual((self.at(), self.shown()[-1]), ('1 step 7', 'tutorial'))
        self.assertFalse(self.in_os())

    @pytest.mark.gate
    def test_an_uninstall_a_computer_started_covers_the_step(self):
        """Its screen has the keys; one that fails leaves the step as it was."""
        self.offered()
        self.begin_step(2)
        self.sim.set('a_slow_ms', 300)
        self.assertEqual(self.dev.call(P.ids.UNINSTALL_START, struct.pack('<I', 1))[0], P.OK)
        self.wait(lambda: self.shown()[-1] == 'uninstall', 'its screen')
        self.press(KNOB1)
        self.sim.advance(100)
        self.assertEqual((self.at(), self.shown()[-1]), ('1 step 2', 'uninstall'))
        self.sim.set('a_slow_ms', 0)
        self.wait(lambda: self.lines('menu: uninstall end: '), 'its end')
        self.press(M1)
        self.wait(lambda: self.shown()[-1] == 'tutorial', 'the step again')
        self.assertEqual(self.at(), '1 step 2')
        self.real_key(KNOB1)
        self.assertEqual(self.at(), '1 step 3')


if __name__ == '__main__':
    unittest.main()
