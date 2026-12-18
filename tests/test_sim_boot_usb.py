"""No USB activity while a boot from the menu runs (#456), in the simulator: from the boot's key to the OS start, a serial
request answers busy (but those that read RAM only: a host that started the boot follows it), and an MTP operation
answers Device_Busy, its open session ended; the plan does what it would have done. Needs clang++ and the private
stock 1.2.1 images (skipped without them). No device access."""

import struct
import time
import unittest

import pytest
import test_mtp_responder as R
import test_sim_pack_import as I
from test_sim_mtp_session import TunnelClient

from xy_forever import bounds, modsend
from xy_forever.usb_proto import ids

M4 = 9  # boot


@pytest.mark.sim
@unittest.skipIf(I.UNAVAILABLE, I.UNAVAILABLE)
class BootUsb(I.PackSetup):
    def listing(self):
        return self.dev.call(ids.LIST_DIR, b'/yaffs2/xy-forever\0' + struct.pack('<I', 0))[0]

    def test_serial_and_mtp_requests_are_refused_while_a_boot_runs(self):
        self.save('enable', 'test.tfw', ('test.tfw', None))
        self.boot()  # imported and on
        self.save('disable', 'fixture', ('', None))  # the next boot's plan: the pack turned off
        mtp = TunnelClient(self.dev, self.sim)
        self.assertEqual(mtp.tunnel(0)[0], ids.S_OK)  # the MTP session (the product's starts with the composite)
        self.assertEqual(mtp.transaction(0x1002, 1)[0], R.OK)  # OpenSession
        self.assertEqual(self.listing(), ids.S_OK)
        self.sim.set('hold_clock', 1)  # the plan moves only with the test's advances
        self.addCleanup(self.sim.set, 'hold_clock', 0)
        self.assertEqual(self.dev.call(ids.KEY, struct.pack('<II', M4, 1))[0], ids.S_OK)
        deadline = time.monotonic() + bounds.WAIT_S
        while 'menu: apply' not in self.sim.log.read_text(errors='replace'):
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(1)
        self.assertEqual(self.listing(), ids.S_BUSY)  # storage: refused
        code, _ = self.dev.call(ids.MAKE_DIR, b'/yaffs2/user/new\0')
        self.assertEqual(code, ids.S_BUSY)
        self.assertEqual(self.dev.call(ids.STATUS)[0], ids.S_OK)  # RAM only: the host follows the boot
        self.assertEqual(modsend.job_status(self.dev)[0], ids.S_OK)
        self.assertEqual(mtp.transaction(0x1007, R.STORAGE, 0, R.ROOT_PARENT)[0], R.BUSY)  # GetObjectHandles
        self.assertEqual(mtp.transaction(0x1002, 2)[0], R.BUSY)  # a new session too
        self.sim.set('hold_clock', 0)
        while set(map(self.sim.status().get, 'ab')) != {'os'}:
            self.assertLess(time.monotonic(), deadline)
            self.sim.advance(20)
        self.assertTrue(self.retained.exists() and not self.live.exists())  # the plan's result as without the host
        self.assertFalse((self.root / 'user/new').exists())


if __name__ == '__main__':
    unittest.main()
