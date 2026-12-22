"""An official firmware's .tfw is sent in parts: the OP-XY names the bytes it needs (tfw.plan), and imports the parts as
it does the whole package."""

import random
import struct
import unittest
from unittest.mock import patch

import pytest
import test_sim_firmware_held as held
import test_sim_pack_import as packs
from test_sim_stock_recovery import OfficialSetup

from xy_forever import firmware_tfw, host_write, package_store, tfw_parts
from xy_forever.usb_proto import ids

HUGE = 'samples/huge.wav'


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class Parts(held.Held):
    files = {**OfficialSetup.files, HUGE: random.Random(1).randbytes(60_000)}

    def setUp(self):
        change = patch.object(tfw_parts, 'TAIL', 8192)  # these packages are small
        change.start()
        self.addCleanup(change.stop)
        super().setUp()
        self.hold()
        self.wanted = {**self.files, 'samples/new.wav': b'new' * 99}
        self.package = held.archive(self.wanted)
        self.queued = self.inbox / 'opxy-126.tfw'

    def send(self, data=None):
        said = []
        firmware_tfw.add_firmware(self.dev, data or self.package, out=said.append)
        self.sim.settle()
        return said[-1]

    def start(self):
        self.restart_menu()
        self.boot()

    def test_only_the_parts_it_needs_are_sent(self):
        self.assertIn('queued', self.send())
        parts = self.queued.read_bytes()
        self.assertLess(len(parts), 30_000)
        self.assertEqual(parts[:0x480], self.package[:0x480])
        self.assertEqual(
            tfw_parts.stored(self.dev, str(firmware_tfw.INBOX) + '/opxy-126.tfw', len(parts), self.package), parts
        )
        self.assertIn('already queued', self.send())
        self.blob(self.files['display/synth.svg']).unlink()  # it needs this one too by now
        self.assertNotIn('already', self.send())
        self.assertGreater(self.queued.stat().st_size, len(parts))
        self.start()
        self.entry('opxy-126', self.wanted)

    def test_a_file_gone_before_the_import_refuses_it_and_the_next_upload_has_it(self):
        self.send()
        for path in self.files:
            if path == 'display/synth.svg':
                (self.root / 'content' / path).unlink()
                self.blob(self.files[path]).unlink()
        self.start()
        self.assertFalse((self.library / 'opxy-126').exists())
        self.assertRegex(self.events(), r'file set aside \| opxy-126.tfw \| %d\n' % ids.S_IMAGE)
        self.assertIn('ready', self.send())  # imported at once: the start above saved the factory files
        self.entry('opxy-126', self.wanted)

    def test_a_staging_cut_short_ends_by_itself(self):
        self.assertEqual(self.dev.call(ids.PUT_BEGIN, host_write.Upload(self.package).header)[0], ids.S_OK)
        self.assertEqual(self.dev.call(ids.PUT_DATA, bytes(1000))[0], ids.S_OK)
        begin = struct.pack('<II', 1, 0) + bytes(32)
        self.sim.advance(20_000)
        self.assertEqual(self.dev.call(ids.PACKAGE_SESSION, begin)[0], ids.S_BUSY)
        self.sim.advance(11_000)
        self.assertEqual(self.dev.call(ids.PUT_DATA, struct.pack('<I', 996) + b'late')[0], ids.S_STATE)
        pack = self.inbox / 'test.tfw'
        self.assertEqual(host_write.put(self.dev, b'a sound pack', '/yaffs2/xy-forever/inbox/test.tfw', say=str), 0)
        self.assertEqual(pack.read_bytes(), b'a sound pack')
        with package_store.Session(self.dev, sweep=False):
            pass

    def test_a_busy_moment_does_not_send_it_whole(self):
        answers = iter([ids.S_BUSY])
        stage = self.dev.stage
        with patch.object(self.dev, 'stage', lambda data: next(answers, None) or stage(data)):
            self.send()
        self.assertLess(self.queued.stat().st_size, 30_000)

    def test_a_package_it_cannot_plan_is_sent_whole(self):
        damaged = bytearray(self.package)
        damaged[-20] ^= 1  # the end of the ZIP directory
        self.send(bytes(damaged))
        self.assertEqual(self.queued.read_bytes(), damaged)
        stock = held.archive(self.wanted, version=(1, 2, 1, 0))
        self.assertEqual(self.dev.stage(stock), 0)
        self.assertEqual(self.dev.call(ids.TFW_PLAN, struct.pack('<I', 1))[0], ids.S_UNSUPPORTED)


for name in [n for n in dir(held.Held) if n.startswith('test_')]:
    setattr(Parts, name, None)  # Held's own
