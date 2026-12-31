"""What asking for the progress screen's next picture costs the work under it, in the simulator's time (it draws none):
the measuring build imports the same pack with it and with nothing that moves (injected key 4, docs/operating/paces.md)."""

import random
import struct
import unittest
from unittest import mock

import pytest
from sim_base import UNAVAILABLE
from test_sim_pack_import import PREFIX, ROWS, PackSetup
from test_sound_pack_archive import package
from test_tfw import container
from test_tfw_os import signed

from xy_forever import menu_log
from xy_forever.usb_proto import ids
from xyf_dev import sim
from xyf_dev.host.xyf_host import KEYS

STILL = 4
SPREAD = 0.2  # two equal runs differ by up to a tenth here; the pictures' own limit: tests/native/present_test.cpp


def pack():
    noise = random.Random(1).randbytes(1 << 20)
    return signed(container(package([*ROWS, (PREFIX + 'dlc/fixture/samples/noise.wav', noise)])))


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class AnimationCost(PackSetup):
    def setUp(self):
        with mock.patch.object(sim, 'build', return_value=sim.build(mode='xyf-frames')):
            super().setUp()

    def seeded(self):
        (self.inbox / 'test.tfw').write_bytes(pack())

    def key(self, key, pressed):
        self.assertEqual(self.taken(lambda: self.dev.call(ids.KEY, struct.pack('<II', key, pressed))[0]), ids.S_OK)

    def imports(self):
        """test.tfw turned on and applied, the menu staying (SHIFT + m4): its import step's ms."""
        self.assertEqual(self.change('enable', 'test.tfw'), ids.S_OK)
        self.until(lambda: self.saved()[0], 'saved', 100)
        for key, pressed in ('shift', 1), ('m4', 1), ('m4', 0), ('shift', 0):
            self.key(KEYS[key], pressed)
        self.until((self.live / 'samples/noise.wav').exists, 'imported', 50)
        self.plan_ended()
        at = {}
        for line in menu_log.live(self.dev)[3]:
            _, when, text = line.split(' ', 2)
            if '| Importing ' in text:
                at[text.split(' | ')[0]] = float(when)
        return (at['plan: done'] - at['plan: step']) * 1000

    @pytest.mark.gate
    def test_an_import_takes_as_long_as_with_nothing_that_moves(self):
        moves = self.imports()
        self.setUp()  # another OP-XY, the same but for what moves
        self.key(STILL, 1)
        still = self.imports()
        self.assertGreater(still, 100)
        self.assertLessEqual(moves, still * (1 + SPREAD), 'without the animation: %d ms' % still)
