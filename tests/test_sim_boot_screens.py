"""A boot from the menu goes straight from home, or from its progress screen, into the OS (#455), in the simulator:
every frame drawn from the boot press to the OS start (the simulator's frame log, as key_ui draws: "frame: KIND").
The plan is worked out before anything is drawn; a plan with only settings to save shows no progress screen; nothing
is drawn after a progress screen. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device
access."""

import json
import struct
import time
import unittest

import pytest
import test_sim_pack_import as I

from xy_forever import bounds, native_json, sim
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document

M1, M4, KNOB1 = 6, 9, 10  # back, boot, knob 1's push
MINE = 'mine'  # sorted before opxy-121: knob 2 back picks it
TURN = 56  # diag.key: 56 + 2 (n - 1) turns knob n one row back, the next key forward (injected only)


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class BootScreens(I.PackSetup):
    def press(self, key):
        for pressed in (1, 0):
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', key, pressed))[0], ids.S_OK)

    def turn(self, knob, n):
        for _ in range(abs(n)):
            self.press(TURN + 2 * (knob - 1) + (n > 0))

    def log(self):
        return self.sim.log.read_text(errors='replace').splitlines()

    def frames(self, since):
        return [x.split('frame: ', 1)[1].split(' at ')[0] for x in self.log()[since:] if 'frame: ' in x]

    def boot(self, by_name=None):
        """m4 on home (or library.boot of by_name: xyf-host boot), then the device time moves until the OS runs: the
        frames drawn from the press on."""
        since = len(self.log())
        if by_name:
            self.assertEqual(self.dev.library_boot(by_name), ids.S_OK)
        else:
            self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', M4, 1))[0], ids.S_OK)  # m4 boots on its press
        deadline = time.monotonic() + bounds.WAIT_S
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            self.assertLess(time.monotonic(), deadline, '\n'.join(self.log()[since:][-80:]))
            self.sim.advance(20)
        return self.frames(since)

    def seeded(self):
        entry = self.root / 'xy-forever/firmware' / MINE  # a firmware the user added: no content to install
        entry.mkdir(parents=True)
        image = sim.STOCK_OS.read_bytes()
        (entry / 'os.ldr').write_bytes(image)
        (entry / 'manifest.json').write_bytes(firmware_document('Mine', '', 'user', image))

    def saver(self):
        """Settings (home's last row), the screen saver (section screen) turned once, then back home: settings.json
        saved on its own once quiet."""
        self.turn(1, 9)
        self.press(KNOB1)
        self.turn(1, 2)
        self.turn(3, 1)
        self.press(M1)
        self.sim.advance(150)  # a person's time between two keys: the save still waits for its quiet moment

    def pick(self):
        """Home's firmware row, knob 2 turned back once: the user's firmware picked (saved once quiet)."""
        self.turn(1, -5)
        self.turn(2, -1)
        self.sim.advance(150)  # a person's time between two keys: the save still waits for its quiet moment

    def test_nothing_changed_boots_from_home(self):
        self.assertEqual(self.boot(), ['starting'])

    def test_nothing_changed_boots_by_name_from_home(self):
        self.assertEqual(self.boot('opxy-121'), ['starting'])  # its content installed: no switch, nothing to show

    def test_a_pack_turned_on_shows_its_progress_then_the_os(self):
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.assertEqual(self.boot(), ['progress'])
        self.assertTrue(self.live.exists())

    def test_a_setting_changed_just_before_boot_shows_nothing_more(self):
        self.saver()
        self.assertEqual(self.boot(), ['starting'])
        settings = self.root / 'xy-forever/settings.json'
        self.assertEqual(native_json.parse(settings.read_bytes(), native_json.SETTINGS_SCHEMA)['saver'], '2')
        self.assertEqual([x for x in self.plan_lines() if x.startswith('plan: ')], [])  # no plan, no pack step

    def test_a_firmware_picked_just_before_boot_saves_it_without_a_progress_screen(self):
        self.pick()
        self.assertEqual(self.boot(), ['starting'])
        self.assertEqual(json.loads((self.root / I.CONFIG).read_bytes())['desired']['base'], MINE)  # in this boot


if __name__ == '__main__':
    unittest.main()
