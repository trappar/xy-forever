"""A firmware the user added (manifest.json kind custom: the web app's custom firmware) is picked as any base and boots as
it is: its plan runs no content switch (content/'s other files as they are) and no mod build. The content packs are
global: a pack turned on is imported, one turned off or marked goes, whatever the base; a firmware marked for deletion
goes too. Picking OP-XY 1.2.1 again keeps the packs as they are. Needs clang++ and the private stock 1.2.1 images
(skipped without them). No device access."""

import hashlib
import json
import unittest

import pytest
import test_mtp_responder as R
import test_sim_pack_import as I
from test_sim_mtp_session import TunnelClient

from xy_forever import device_jobs, native_json
from xy_forever.usb_proto import ids
from xy_forever.xyf_entry import firmware_document
from xyf_dev import sim
from xyf_dev.host import xyf_host

KNOB1_BACK = xyf_host.KEYS['knob1-']
MINE, BASE, OLD = 'mine', 'opxy-121', 'a-old'  # sorted: a-old, mine, opxy-121
HASH = '60358afdaa9b'  # a firmware added from a host: its version field holds the image hash's first digits
ONLY_MINE = b'only in content/: never removed for a user firmware'
PLAN_ONCE = native_json.record(native_json.CONVERGED_SCHEMA, {'plan': 'once'}).decode()


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class UserFirmware(I.PackSetup):
    def seeded(self):
        entry = self.root / 'xy-forever/firmware' / MINE
        entry.mkdir(parents=True)
        image = sim.STOCK_OS.read_bytes()  # a stand-in: any image the simulator boots
        (entry / 'os.ldr').write_bytes(image)
        (entry / 'manifest.json').write_bytes(firmware_document('Mine', HASH, 'custom', image))
        old = self.root / 'xy-forever/firmware' / OLD  # one to delete
        old.mkdir()
        (old / 'os.ldr').write_bytes(image)
        (old / 'manifest.json').write_bytes(firmware_document('Old', HASH, 'custom', image))
        self.extra = self.root / 'content/mine.txt'  # a file content/ holds that no list names
        self.extra.write_bytes(ONLY_MINE)

    pick = I.PackSetup.pick_on_home

    def default(self):
        paths = [self.root / 'xy-forever' / n for n in ('state-a.json', 'state-b.json')]
        slots = [json.loads(p.read_bytes()) for p in paths if p.exists()]
        return max(slots, key=lambda s: s['seq'])['default']

    def refused(self, mtp):
        """While a boot runs (its plan, the clock held), the USB service takes nothing new: a file request answers
        booting, MTP Device_Busy (a session too); those that read RAM only answer. A answers late meanwhile, so a slow
        host does not find the OS started."""
        self.sim.set('a_slow_ms', 50)
        self.assertEqual(self.held(lambda: self.dev.list_dir('/yaffs2/xy-forever'))[0], ids.S_BOOTING)
        self.assertEqual(self.held(lambda: self.dev.call(ids.MAKE_DIR, b'/yaffs2/user/new\0'))[0], ids.S_BOOTING)
        self.assertEqual(self.held(lambda: self.dev.call(ids.STATUS))[0], ids.S_OK)
        self.assertEqual(self.held(lambda: device_jobs.job_status(self.dev))[0], ids.S_OK)
        # GetObjectHandles, then OpenSession: held too (an answer can need device time, and the clock is held)
        self.assertEqual(self.held(lambda: mtp.transaction(0x1007, R.STORAGE, 0, R.ROOT_PARENT))[0], R.BUSY)
        self.assertEqual(self.held(lambda: mtp.transaction(0x1002, 2))[0], R.BUSY)
        self.sim.set('a_slow_ms', 0)

    def test_its_changes_rows_name_it_alone(self):
        """The Changes rows name a firmware the user added as the Firmware page does: its name, never the hash its
        version field holds."""
        self.pick(MINE, 'knob2-')
        self.save('delete', OLD, (None, OLD))
        rows = 'Changes: 2: firmware=Mine; Old=delete'
        changes = lambda: self.lines('menu: changes ')
        self.until(lambda: changes()[-1] == rows, rows, 100)
        self.assertNotIn(HASH, '\n'.join(changes()))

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
        mtp = TunnelClient(self.dev, self.sim)
        self.assertEqual(mtp.tunnel(0)[0], ids.S_OK)  # the MTP session (the product's starts with the composite)
        self.assertEqual(mtp.transaction(0x1002, 1)[0], R.OK)
        self.assertEqual(
            self.boot(during=lambda: self.refused(mtp)),
            [(1, 4, 'Deleting Old'), (2, 4, 'Freeing space'), (3, 4, 'Turning off fixture'), (4, 4, 'Saving settings')],
        )
        self.assertFalse((self.root / 'xy-forever/firmware' / OLD).exists() or (self.root / 'user/new').exists())
        self.assertTrue(self.retained.exists() and not self.live.exists())
        self.assertEqual(self.saved(), ('', None))
        self.assertEqual(self.extra.read_bytes(), ONLY_MINE)
        # OP-XY 1.2.1 again: the packs as they are (a firmware change plans no pack step)
        self.pick(BASE, 'knob2+')
        self.assertEqual(self.boot(shown=False), [(1, 1, 'Saving settings')])
        self.assertEqual(self.default(), BASE)
        self.assertTrue(self.retained.exists() and not self.live.exists())
        # A boot once applies the saved pack changes too, whatever it boots, and keeps the default: xyf dev
        # (menu.converge mode 2), then by name (library.boot: an official firmware, its content installed). Each
        # comes right after a file write (its window still open: the request's id outlives the catalog fetch), and
        # its plan ends finished: no fingerprint, and the next menu start resumes nothing
        self.save('enable', 'fixture', ('fixture', None))
        self.once(MINE, written=True)
        self.assertTrue(self.live.exists())
        self.assertEqual(self.default(), BASE)
        self.save('disable', 'fixture', ('', None))
        self.once(BASE, by_name=True, written=True)
        self.assertTrue(self.retained.exists() and not self.live.exists())
        self.assertEqual((self.default(), self.saved()), (BASE, ('', None)))

    def once(self, entry, by_name=False, written=False):
        """menu.converge mode 2 (xyf dev), or library.boot (by_name: xyf-host boot): entry booted once, until the OS
        runs; then back to the menu. written: right after a file write; then its plan's record ends as a boot once's
        and the menu start resumes nothing."""
        if written:
            self.assertEqual(self.dev.stage(b'x'), 0)
            self.assertEqual(
                self.dev.file_write('/yaffs2/xy-forever/tmp/x.txt', hashlib.sha256(b'x').digest(), 10.0)[0], 0
            )
            logged = len(self.log())
        send = (
            (lambda: self.dev.library_boot(entry)) if by_name else (lambda: device_jobs.converge(self.dev, 2, entry)[0])
        )
        self.assertEqual(self.taken(lambda: self.held(send)), ids.S_OK)
        self.os_runs()
        if written:
            self.assertEqual((self.root / 'xy-forever/converged.json').read_text(), PLAN_ONCE)
        self.menu_again()
        if written:
            lines = self.log()[logged:]
            self.assertEqual([x for x in lines if 'unfinished' in x or 'Stopped changes' in x], [])
            self.assertEqual((self.root / 'xy-forever/converged.json').read_text(), PLAN_ONCE)
