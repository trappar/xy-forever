"""A firmware the user added (manifest.json kind user: the web app's custom firmware) is picked as any base and boots as
it is: its plan runs no content switch and no pack step (a pack turned on or marked stays in the inbox, content/ as it
is), only the record and the default; a firmware marked for deletion still goes. Picking OP-XY 1.2.1 again converges
as before: the pack imported. Needs clang++ and the private stock 1.2.1 images (skipped without them). No device
access."""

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

    def test_picked_it_boots_as_it_is_then_official_converges_again(self):
        self.save('enable', 'test.tfw', ('test.tfw', None))  # a pack turned on, not imported yet
        self.pick(MINE, 'knob2-')
        self.assertEqual(self.boot(shown=False), [(1, 1, 'Saving settings')])  # no import, no content switch
        self.assertEqual(self.default(), MINE)
        self.assertTrue((self.inbox / 'test.tfw').exists())
        self.assertFalse(self.retained.exists() or self.live.exists())
        self.assertEqual(self.extra.read_bytes(), ONLY_MINE)
        self.assertEqual(self.saved(), ('test.tfw', None))  # the pack's choice kept for another base
        self.assertEqual(self.boot(shown=False), [])  # converged: nothing to do
        # marks: the firmware's applies, the pack's waits
        self.save('delete', OLD, ('test.tfw', OLD))
        self.save('delete', 'test.tfw', ('test.tfw', OLD + ',test.tfw'))
        self.assertEqual(self.boot(), [(1, 3, 'Deleting Old'), (2, 3, 'Freeing space'), (3, 3, 'Saving settings')])
        self.assertFalse((self.root / 'xy-forever/firmware' / OLD).exists())
        self.assertTrue((self.inbox / 'test.tfw').exists())
        self.assertEqual(self.saved(), ('test.tfw', 'test.tfw'))
        self.save('keep', 'test.tfw', ('test.tfw', None))
        # OP-XY 1.2.1 again: the pack imported as before
        self.pick(BASE, 'knob2+')
        self.assertEqual(self.boot(), [(1, 2, 'Importing a content pack'), (2, 2, 'Saving settings')])
        self.assertEqual(self.default(), BASE)
        self.assertTrue(self.live.exists())
