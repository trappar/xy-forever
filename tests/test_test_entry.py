"""scripts/device/test_entry.py: the Open-XY entry it builds (its manifest's fields, files.sha256 over every file) and the
candidate folder it reads. No device access."""

import hashlib
import importlib.util
import tempfile
import unittest
from pathlib import Path

from xy_forever import package_records

ROOT = Path(__file__).resolve().parents[1]

spec = importlib.util.spec_from_file_location('test_entry', ROOT / 'scripts/device/test_entry.py')
te = importlib.util.module_from_spec(spec)
spec.loader.exec_module(te)
PROFILE, GENERATION = 'opxy-1.2.1', 'test-370a949e96aa'
CONTENT = {
    'op1_factory.json': b'{"test": "catalog with fm2op"}\n',
    'display/fm2op.svg': b'<svg/>\n',
    'presets/fm2op/default.json': b'{"p": 1}\n',
}


class EntryFiles(unittest.TestCase):
    def test_an_open_xy_entry_with_its_content(self):
        image, needs = b'\x01ldr' * 1000, 'ab' * 32
        mine = te.entry_files(image, CONTENT, 'Loader test', needs, GENERATION, PROFILE)
        fields = package_records.parse(mine[package_records.NATIVE], package_records.NATIVE)
        self.assertEqual(
            {k: fields[k] for k in ('type', 'name', 'kind', 'needs_os', 'generation', 'profile', 'sha256')},
            {
                'type': 'firmware',
                'name': 'Loader test',
                'kind': 'open-xy',
                'needs_os': needs,
                'generation': GENERATION,
                'profile': PROFILE,
                'sha256': hashlib.sha256(image).hexdigest(),
            },
        )
        self.assertEqual(
            [l.split('  ')[1] for l in mine['files.sha256'].decode().splitlines()],
            [
                'content/display/fm2op.svg',
                'content/op1_factory.json',
                'content/presets/fm2op/default.json',
                'manifest.json',
                'os.ldr',
            ],
        )

    def test_candidate_refuses_files_outside_loaded_id(self):
        with tempfile.TemporaryDirectory() as tmp:
            c = Path(tmp)
            (c / 'content').mkdir()
            (c / 'content/op1_factory.json').write_text('{}')
            (c / 'os.ldr').write_bytes(b'x')
            (c / 'xy-forever/loaded/other').mkdir(parents=True)
            (c / 'xy-forever/loaded/other/a.oxl').write_bytes(b'a')
            with self.assertRaises(ValueError):
                te.candidate(c, 'loader-test')


if __name__ == '__main__':
    unittest.main()
