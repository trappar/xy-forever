"""A full firmware library (16 entries) on the menu: the Firmware page lists every entry (it scrolls), so knob 1
reaches each row, m4 marks each one (and takes the mark away again), knob 1's push and knob 2 pick the last
one, and knob 2 on home's firmware row steps through every entry to the last. Needs clang++ and the private stock
1.2.1 images (skipped without them). No device access."""

import os
import unittest

import pytest
import test_sim_firmware_delete as F
import test_sim_pack_import as I

from xyf_dev import sim
from xyf_dev.host import pack_change as packs
from xyf_dev.host import xyf_host

LIBRARY = 16  # library.hpp max_entries: the most the library holds
KNOB2_BACK, KNOB2_ON = xyf_host.KEYS['knob2-'], xyf_host.KEYS['knob2+']
KNOB2 = xyf_host.KEYS['click2']  # its push


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class FullLibrary(I.PackSetup):
    def seeded(self):
        """The seed's two stock entries, then copies of the same image (linked: no copy written) to 16."""
        firmware = self.root / 'xy-forever/firmware'
        image = firmware / 'opxy-121/os.ldr'
        data = image.read_bytes()
        for n in range(LIBRARY - 2):
            folder = firmware / ('row-%02d' % n)
            folder.mkdir()
            os.link(image, folder / 'os.ldr')
            (folder / 'manifest.json').write_bytes(sim.manifest_document(data, 'Row %02d' % n, '1.2.1'))
        self.ids = sorted(p.name for p in firmware.iterdir())

    press = F.FirmwareDelete.press
    logged = F.FirmwareDelete.logged
    home_row = F.FirmwareDelete.home_row

    def startup(self):
        return packs.saved(self.dev)[1]['base']

    def row_id(self):
        """The selected row's entry, as m4 on it says (marked, then the mark taken away; or why it stays)."""
        self.press(F.M4)
        said = self.logged('firmware: ')
        verb, entry = said.split(' | ')[:2]
        if verb == 'delete':
            self.press(F.M4)
            self.assertEqual(self.logged('firmware: '), 'keep | ' + entry)
        else:
            self.assertEqual(verb, 'stays', said)
        return entry

    def test_every_entry_reached_marked_picked_and_stepped_to(self):
        self.seen = {}
        self.assertEqual(len(self.ids), LIBRARY)
        # the Firmware page: knob 1 reaches every row, m4 marks each
        self.press(*self.home_row('firmware'), *[F.KNOB1_BACK] * LIBRARY)
        rows = [self.row_id()]
        for _ in range(LIBRARY - 1):
            self.press(F.KNOB1_ON)
            rows.append(self.row_id())
        self.assertEqual(sorted(rows), self.ids)
        # knob 1 clamped on the last row, its push picks it; knob 2 (turned, then pushed) the one before it, then
        # the last again
        self.press(F.KNOB1_ON, F.KNOB1)
        self.assertEqual(self.startup(), rows[-1])
        self.press(F.KNOB1_BACK)
        self.press(KNOB2_ON)
        self.assertEqual(self.startup(), rows[-2])
        self.press(F.KNOB1_ON, KNOB2)
        self.assertEqual(self.startup(), rows[-1])
        # home: knob 2 on the firmware row steps back through every entry to the first, then forward to the last
        self.press(F.M1, *self.home_row('firmware')[:-1])
        stepped = [self.startup()]
        for _ in range(LIBRARY - 1):
            self.press(KNOB2_BACK)
            stepped.append(self.startup())
        self.assertEqual(stepped, rows[::-1])
        for _ in range(LIBRARY - 1):
            self.press(KNOB2_ON)
        self.assertEqual(self.startup(), rows[-1])


if __name__ == '__main__':
    unittest.main()
