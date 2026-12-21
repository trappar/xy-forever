"""Helpers for the parked sweeps that drive the Settings page in the simulator (the tests that were here went when it
shrank to a fast core): Rows, its row and key constants."""

import tempfile
import time
import unittest
from pathlib import Path

from sim_base import CATALOG, MARK, OFFICIAL, Menu, mark_text, official_text, stock

from xy_forever import native_json
from xyf_dev import sim
from xyf_dev.host import xyf_host as host

MAIN, SETTINGS, SETTING, SECTION = 0, 3, 4, 8  # menu Screen
KNOB_TURN = 56  # diag.key: 56 + 2 (n - 1) turns knob n back, the next key forward
ACCESS_DENIED = 0x200F
NEWER = 'note=settings.json is from a newer XY Forever'


class Rows(Menu):
    base = 'modbase'

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-simrows-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.seed_base(stock(), CATALOG, official_text(OFFICIAL))
        (cls.seeded / 'xy-forever/state-a.json').write_bytes(sim.slot_text(cls.base, 2))  # the base is the default
        (cls.seeded / MARK).write_text(mark_text(cls.seeded, cls.base))  # converged once: plain boots at once

    real = False  # keys as the OP-XY's own (serial off)

    # -- helpers ---------------------------------------------------------------------------------
    def key(self, key, pressed):
        if self.real:
            self.assertTrue(self.sim.control('realkey %d %d' % (key, pressed)).get('ok'))
        else:
            super().key(key, pressed)

    def until(self, cond, what, timeout=30.0):
        deadline = time.monotonic() + timeout
        while True:
            got = cond()
            if got:
                return got
            self.assertLess(time.monotonic(), deadline, 'never ' + what)
            self.sim.advance(10)

    def count(self, marker):
        return len(self.lines(marker))

    def record(self):
        path = self.root / 'xy-forever/settings.json'
        return native_json.parse(path.read_bytes(), native_json.SETTINGS_SCHEMA)

    def stored(self, key):
        """record()[key] while a save may be replacing the file (None in between)."""
        try:
            return self.record().get(key)
        except FileNotFoundError:
            return None

    def pick(self, section, row, moves):
        """Settings (open, its first section selected): section `section`, its row `row`, then knob 3 turned `moves`
        values (back when negative), each set at once; back to the first section. The value set last."""
        sets = self.count('settings: set row ')
        for knob, n in ((1, section), (2, row), (3, moves)):
            for _ in range(abs(n)):
                self.press(KNOB_TURN + 2 * (knob - 1) + (n > 0))
        self.until(lambda: self.count('settings: set row ') > sets, 'the value set')
        for knob, n in ((2, row), (1, section)):
            for _ in range(n):
                self.press(KNOB_TURN + 2 * (knob - 1))
        return int(self.lines('settings: set row ')[-1].split(' to ')[1].split(':')[0])

    def in_os(self):
        return self.sim.status()['a'] == 'os' and self.sim.status()['b'] == 'os'

    def reconnect(self):
        self.dev.t.close()
        self.sim.wait_listening(30.0)
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.assertEqual(self.dev.hello()[0], 0)


if __name__ == '__main__':
    unittest.main()
