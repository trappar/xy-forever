"""scripts/web/web_release.py: the release pin and the staged image for the web app."""

import json
import tempfile
import unittest
from pathlib import Path

import web_release
from conftest import verified_build

from xy_forever import usb_proto


class StageTest(unittest.TestCase):
    def test_stage_pins_and_copies_a_verified_build(self):
        build = verified_build(self)
        with tempfile.TemporaryDirectory() as tmp:
            pin_path, staged = Path(tmp) / 'release.json', Path(tmp) / 'public/release/os.ldr'
            pin_path.write_text('{"schema": 1, "version": "", "image": "", "sha256": "", "bytes": 0}')
            with self.assertRaisesRegex(ValueError, 'give --notes'):
                web_release.stage(build, pin_path, staged)
            self.assertFalse(staged.exists())
            pin = web_release.stage(build, pin_path, staged, notes='  Faster updates.  ')
            self.assertEqual(pin['notes'], 'Faster updates.')
            self.assertEqual(pin['protocol'], usb_proto.ids.VERSION)  # read from the image's hello text
            self.assertEqual(web_release.stage(build, pin_path, staged), pin)
            self.assertEqual(json.loads(pin_path.read_text()), pin)
            self.assertEqual(staged.read_bytes(), (build / 'candidate.ldr').read_bytes())
            self.assertIsNone(web_release.check(pin_path, staged))
            pin_path.write_text(json.dumps(dict(pin, bytes=pin['bytes'] + 1)))
            self.assertIn('incorrect', web_release.check(pin_path, staged))
            pin_path.write_text(json.dumps(dict(pin, protocol='1.0')))
            self.assertIn('protocol', web_release.check(pin_path, staged))
            pin_path.write_text(json.dumps(pin))
            staged.write_bytes(b'other')
            self.assertIn('not the pinned', web_release.check(pin_path, staged))
            with self.assertRaisesRegex(ValueError, 'not a verified product build'):
                web_release.stage(Path(tmp), pin_path, staged)


class ProtocolTest(unittest.TestCase):
    def test_reads_the_protocol_from_the_hello_text(self):
        hello = b'XYF1;service=usb;role=b;proto=1.42;install=stock-88a06a7e;version=0.4.0\0'
        self.assertEqual(web_release.protocol_of(b'\0' * 64 + hello + b'\0' * 64), '1.42')
        self.assertEqual(web_release.pin_of(hello)['protocol'], '1.42')
        self.assertIsNone(web_release.protocol_of(b'no hello'))
        self.assertNotIn('protocol', web_release.pin_of(b'no hello'))
        self.assertIsNone(web_release.protocol_of(hello + hello.replace(b'1.42', b'1.43')))  # two: none


if __name__ == '__main__':
    unittest.main()
