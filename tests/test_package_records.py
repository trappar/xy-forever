"""Native metadata precedence through host admission: saved configuration, package records, their integrity."""

import json
import unittest
from pathlib import Path
from types import SimpleNamespace

from xy_forever import native_json, package_store
from xy_forever import package_records as R
from xy_forever import usb_proto as P
from xyf_dev.host import config_records

ROOT = Path(__file__).resolve().parents[1]
REFUSED = object()  # config_records.read raises ValueError


class PackageRecords(unittest.TestCase):
    def test_saved_config_precedence_and_errors(self):
        native = native_json.config_document(dict(base='stock', mods='alpha,missing', safe='1'))
        legacy = b'base=other\nmods=beta\nsafe=1\n'
        for files, want in (
            ({'config.json': native}, ['alpha', 'missing']),
            ({'config.json': native, 'config.json.old': b'{', 'config.txt': legacy}, ['alpha', 'missing']),
            ({'config.json.part': b'{', 'config.json.old': native, 'config.txt': legacy}, ['alpha', 'missing']),
            ({'config.json.part': b'{', 'config.old': legacy}, None),  # the old names are not read
            ({'config.json.part': b'{'}, None),
            ({'config.json': b'{', 'config.txt': legacy}, REFUSED),
            ({'config.json.old': None, 'config.txt': legacy}, REFUSED),
            ({'config.txt': legacy, 'config.old': legacy}, None),
        ):
            with self.subTest(names=list(files)):
                reads = []

                def read(path, **_):
                    name = path.rsplit('/', 1)[1]
                    reads.append(name)
                    data = files[name]
                    return (P.ids.S_NOT_FOUND, b'') if data is None else (0, data)

                dev = SimpleNamespace(
                    list_dir=lambda _: (
                        0,
                        [(2 if data is None else 0, 0, name.encode()) for name, data in files.items()],
                    ),
                    read_all=read,
                )
                if want is REFUSED:
                    with self.assertRaisesRegex(ValueError, r'config\.json'):
                        config_records.read(dev)
                elif want is None:
                    self.assertIsNone(config_records.read(dev))
                else:
                    desired = config_records.read(dev)[2]['desired']
                    self.assertEqual((desired['mods'], desired['safe']), (want, True))
                name = next((name for name in config_records.NAMES if name in files), None)
                self.assertEqual(reads, [name] if name else [])
                if name and want is not REFUSED:
                    self.assertEqual(config_records.read(dev)[:2], (name, files[name]))

    def test_shared_selection_and_semantic_admission(self):
        for case in json.loads((ROOT / 'tests/package-records.json').read_text()):
            with self.subTest(case=case['name']):
                files = {name: text.encode() for name, text in case['files'].items()}
                name = R.record_name(iter(files))
                self.assertEqual(name, case['record'])
                before = dict(files)
                if case['fields'] is None:
                    with self.assertRaises(ValueError):
                        R.parse(files[name], name)
                else:
                    self.assertEqual(R.parse(files[name], name), case['fields'])
                self.assertEqual(files, before)
        self.assertIsNone(R.record_name(iter(())))
        self.assertIsNone(R.record_name(iter(('info.txt',))))  # no longer a package record

    def test_integrity_precedes_native_semantics_and_covers_selected_file(self):
        # A checked file never authorizes an unchecked manifest.
        files = {'other.txt': b'type=mod\nname=Old\nmachine=synth\ngeneration=v1\n'}
        files['files.sha256'] = package_store.list_text(files)
        files['manifest.json'] = b'{'
        with self.assertRaisesRegex(package_store.StoreError, 'exactly'):
            package_store.validate(files)
        files['files.sha256'] = package_store.list_text({p: b for p, b in files.items() if p != 'files.sha256'})
        files['manifest.json'] = b'wrong hash and invalid JSON'
        with self.assertRaisesRegex(package_store.StoreError, 'SHA-256'):
            package_store.validate(files)
        files['files.sha256'] = package_store.list_text({p: b for p, b in files.items() if p != 'files.sha256'})
        with self.assertRaises(native_json.RecordError):
            package_store.validate(files)


if __name__ == '__main__':
    unittest.main()
