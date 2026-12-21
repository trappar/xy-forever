"""Firmware goes into the inbox intact. The boot plan owns extraction and library publication."""

import hashlib
import json
import struct
import unittest

import pytest
import test_sim_pack_import as packs
from test_sim_startup import Startup
from test_sound_pack_archive import package
from test_tfw import container
from test_tfw_os import BOOTLOADER, GOOD_OS, GOOD_VERSION, OS, VERSION

from xy_forever.usb_proto import ids

FACTORY = {'op1_factory.json': b'{}', 'samples/hat.wav': packs.SAMPLE, 'samples/hat2.wav': packs.SAMPLE}


def firmware(version=(1, 2, 6, 0), image=GOOD_OS, extra=()):
    members = [(OS, image), (VERSION, GOOD_VERSION), (BOOTLOADER, b'never applied')]
    members.extend((packs.PREFIX + key, value) for key, value in FACTORY.items())
    data = bytearray(container(package(members + list(extra))))
    data[0x44] = 1
    for offset in (8, 0x110):
        struct.pack_into('<4H', data, offset, *version)
    return data


@pytest.mark.sim
@unittest.skipIf(packs.UNAVAILABLE, packs.UNAVAILABLE)
class FirmwareInbox(packs.PackSetup):
    pick = Startup.pick
    written = Startup.written

    def seeded(self):
        self.file = self.inbox / 'renamed.tfw'
        self.file.write_bytes(firmware())
        self.library = self.root / 'xy-forever/firmware'
        self.entry = self.library / 'opxy-126'

    def test_plain_import(self):
        self.assertFalse(self.entry.exists())
        self.boot()
        self.assertFalse(self.file.exists())
        self.assertTrue((self.inbox / 'test.tfw').exists())
        self.assertEqual((self.entry / 'os.ldr').read_bytes(), GOOD_OS)
        self.assertEqual(json.loads((self.entry / 'manifest.json').read_bytes())['version'], '1.2.6')
        self.assertEqual(
            sorted(p.name for p in self.entry.iterdir()),
            ['content.sha256', 'files.sha256', 'firmware.version', 'manifest.json', 'os.ldr'],
        )
        refs = []
        for path, data in sorted(FACTORY.items()):
            key = hashlib.sha256(data).hexdigest()
            refs.append(f'{key}  {path}\n')
            self.assertEqual((self.root / 'xy-forever/blobs' / key).read_bytes(), data)
        self.assertEqual((self.entry / 'content.sha256').read_text(), ''.join(refs))

    def test_select_before_import(self):
        self.assertEqual(self.pick('opxy-126'), ids.S_OK)
        self.written('opxy-126')
        self.assertFalse(self.entry.exists())
        self.assertTrue(self.file.exists())

    def test_corrupt_ldr(self):
        self.file.write_bytes(firmware(image=b'bad image' * 100))
        self.assertIn('Importing OP-XY 1.2.6', self.stopped())
        self.assertTrue(self.file.exists())
        self.assertFalse(self.entry.exists())
