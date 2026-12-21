"""Stock OS and factory data are verified and retained independently."""

import hashlib
import os
import struct
import unittest
from unittest.mock import patch

import pytest
import test_sim_adopt as adopt
import test_sim_pack_import as packs

from xy_forever.usb_proto import ids


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class StockRecovery(packs.PackSetup):
    def setUp(self):
        env = patch.dict(os.environ, {adopt.ENV: adopt.official_env(adopt.OFFICIAL)})
        env.start()
        self.addCleanup(env.stop)
        super().setUp()
        self.sim.settle()

    def seeded(self):
        self.base = self.root / 'xy-forever'
        self.recovery = self.base / 'recovery'
        self.library = self.base / 'firmware'
        self.os = self.library / 'opxy-121/os.ldr'
        adopt.seeder({})(self.root)

    def check(self):
        for mode in [1] + [0] * 200:
            code, payload = self.dev.call(ids.RECOVERY, struct.pack('<I', mode))
            if not mode and code == ids.S_BUSY:
                self.sim.advance(50)
                continue
            self.assertEqual(code, 0, mode)
            job, checked, image, content, total = struct.unpack('<5I', payload)
            self.assertEqual(bool(job), bool(mode))
            self.assertEqual(total, 839)
            if checked:
                return image, content
            self.sim.advance(50)
        self.fail('stock check never completed')

    def test_verify_each_source(self):
        self.assertEqual(self.check(), (1, 1))
        self.assertEqual((self.recovery / 'os.ldr').read_bytes(), self.os.read_bytes())
        self.assertEqual((self.recovery / 'content.sha256').read_bytes(), adopt.official_list())
        for path, data in adopt.OFFICIAL.items():
            blob = self.base / 'blobs' / hashlib.sha256(data).hexdigest()
            self.assertTrue((self.root / 'content' / path).samefile(blob))
        (self.root / 'content' / path).unlink()
        blob.unlink()
        self.assertEqual(self.check(), (1, 0))
