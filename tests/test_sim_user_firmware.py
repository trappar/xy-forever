"""A firmware the user added (manifest.json kind user: the web app's custom firmware) is picked as any base and boots as
it is: its plan runs no content switch (content/'s other files as they are) and no mod build. The content packs are
global: a pack turned on is imported, one turned off or marked goes, whatever the base; a firmware marked for deletion
goes too. Picking OP-XY 1.2.1 again keeps the packs as they are. Needs clang++ and the private stock 1.2.1 images
(skipped without them). No device access."""

import json
import struct
import time
import unittest

import pytest
import test_sim_pack_import as I

from xy_forever import bounds, sim, xyf_host
from xy_forever import pack_change as packs
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document

KNOB1_BACK = xyf_host.KEYS['knob1-']
MINE, BASE, OLD = 'mine', 'opxy-121', 'a-old'  # sorted: a-old, mine, opxy-121
ONLY_MINE = b'only in content/: never removed for a user firmware'


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class UserFirmware(I.PackSetup):
    def seeded(self):
        entry = self.root / 'xy-forever/firmware' / MINE
        entry.mkdir(parents=True)
        image = sim.STOCK_OS.read_bytes()  # a stand-in: any image the simulator boots
        (entry / 'os.ldr').write_bytes(image)
        (entry / 'manifest.json').write_bytes(firmware_document('Mine', '', 'user', image))
        old = self.root / 'xy-forever/firmware' / OLD  # one to delete
        old.mkdir()
        (old / 'os.ldr').write_bytes(image)
        (old / 'manifest.json').write_bytes(firmware_document('Old', '', 'user', image))
        self.extra = self.root / 'content/mine.txt'  # a file content/ holds that no list names
        self.extra.write_bytes(ONLY_MINE)

    def pick(self, base, turn):
        """Home's firmware row: knob 2 picks the next or previous base; saved once config.get says so."""
        for k in [KNOB1_BACK] * 5 + [xyf_host.KEYS[turn]]:
            for pressed in (1, 0):
                self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', k, pressed))[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while (f := packs.saved(self.dev))[0] or f[1]['base'] != base:
            self.assertLess(time.monotonic(), deadline, f)
            self.sim.advance(100)

    def default(self):
        slots = [json.loads((self.root / 'xy-forever' / n).read_bytes()) for n in ('state-a.json', 'state-b.json')]
        return max(slots, key=lambda s: s['seq'])['default']

    def test_picked_it_boots_as_it_is_and_its_packs_change_as_on_any_base(self):
        self.save('enable', 'test.tfw', ('test.tfw', None))  # a pack turned on, not imported yet
        self.pick(MINE, 'knob2-')
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])  # no switch
        self.assertEqual(self.default(), MINE)
        self.assertTrue(self.live.exists())
        self.assertEqual(self.extra.read_bytes(), ONLY_MINE)
        self.assertEqual(self.boot(shown=False), [])  # converged: nothing to do
        # a firmware marked and the pack turned off: both applied at the next boot, the base still the user's
        self.save('delete', OLD, ('fixture', OLD))
        self.save('disable', 'fixture', ('', OLD))
        self.assertEqual(
            self.boot(),
            [(1, 4, 'Deleting Old'), (2, 4, 'Freeing space'), (3, 4, 'Turning off fixture'), (4, 4, 'Saving settings')],
        )
        self.assertFalse((self.root / 'xy-forever/firmware' / OLD).exists())
        self.assertTrue(self.retained.exists() and not self.live.exists())
        self.assertEqual(self.saved(), ('', None))
        self.assertEqual(self.extra.read_bytes(), ONLY_MINE)
        # OP-XY 1.2.1 again: the packs as they are
        self.pick(BASE, 'knob2+')
        self.boot(shown=False)
        self.assertEqual(self.default(), BASE)
        self.assertTrue(self.retained.exists() and not self.live.exists())
