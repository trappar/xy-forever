"""The first new name in blobs/ after a start makes yaffs read the header of every file there (1 s for 2,650). The idle
menu has them read before, a slice at a time (usb_menu_job_slot.cpp blobs_turn, storage_server_blobs.ipp load_blobs).
The simulator counts the headers read (status blob_loads), each once a mount."""

import hashlib
import unittest

import pytest
import test_sim_pack_import as I

from xy_forever.usb_proto import ids
from xyf_dev.host import xyf_host

FILES = 120
SHIFT = xyf_host.KEYS['shift']


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class BlobsLoaded(I.PackSetup):
    def seeded(self):
        blobs = self.root / 'xy-forever/blobs'
        pack = self.root / 'content/ours'
        for folder in blobs, pack:
            folder.mkdir(parents=True, exist_ok=True)
        for i in range(FILES):
            blob = blobs / hashlib.sha256(b'ours %d' % i).hexdigest()
            blob.write_bytes(b'x')
            if i % 4 == 0:  # some are links to a pack's files
                (pack / str(i)).hardlink_to(blob)
        self.files = len(list(blobs.iterdir()))

    def loads(self):
        return self.sim.status()['blob_loads']

    def tap(self, k):
        self.assertTrue(self.sim.control(f'realkey {SHIFT} {k}').get('ok'))

    def turn_on(self):
        """test.tfw turned on, a key kept in use meanwhile, then imported by SHIFT + m4 (the menu stays); the headers read
        when that began."""
        self.assertEqual(self.held(lambda: self.change('enable', 'test.tfw')), ids.S_OK)
        saved = lambda: (self.tap(1), self.tap(0), self.saved() == ('test.tfw', None))[2]
        self.sim.until(saved, 'the save', most=100)
        before = self.loads()
        for name, pressed in ('shift', 1), ('m4', 1), ('m4', 0), ('shift', 0):
            self.assertTrue(self.sim.control(f'realkey {xyf_host.KEYS[name]} {pressed}').get('ok'))
        self.sim.until(self.live.exists, 'the import', most=100)
        self.sim.settle()
        return before

    def test_the_idle_menu_reads_them_once_and_gives_way(self):
        """Kept: the first import after a start no longer waits for every stored file's header."""
        # Only advance moves the clock: else the slices themselves run it on, and all may be read before the host looks.
        self.sim.set('hold_clock', 1)
        self.sim.until(self.loads, 'the first slice', most=20)
        self.assertLess(self.loads(), self.files)  # not all at once
        self.tap(1)  # a key comes first, for half a second
        self.tap(0)
        self.sim.advance(20)
        held = self.loads()
        self.sim.advance(300)
        self.assertEqual(self.loads(), held)
        self.assertLess(held, self.files)
        self.sim.advance(3000)  # long before the idle cleanup, which looks at every name too
        self.assertEqual(self.loads(), self.files)  # on from there: none twice
        self.sim.set('hold_clock', 0)  # host requests wait on the device's own time again
        self.turn_on()
        self.assertEqual(self.loads(), self.files)  # the import's new names read none
        self.assertEqual(self.dev.change(ids.DELETE_FILE, '/yaffs2/xy-forever/log/menu.txt')[0], ids.S_OK)
        self.sim.advance(20000)
        self.assertEqual(self.loads(), self.files)

    def test_an_import_right_after_the_start_comes_first(self):
        self.sim.set('hold_clock', 1)  # as above: a slow host would find them all read before the import
        self.assertLess(self.turn_on(), self.files)
        self.assertEqual(self.loads(), self.files)


if __name__ == '__main__':
    unittest.main()
