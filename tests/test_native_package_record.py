"""The firmware's package record reader (package_record::parse) agrees with the host twin (package_records.parse)."""

import json
import random
import struct
import unittest
from pathlib import Path
from types import SimpleNamespace

import test_manifest as M
import xyf_hosttest

from xy_forever import native_json
from xy_forever import package_records as R
from xy_forever import xyf_entry as E

ROOT = Path(__file__).resolve().parents[1]
TEXT = (('name', 48), ('version', 32), ('content', 32), ('generation', 32), ('profile', 32), ('source', 128))
TEXT += (('licence', 64),)


def manifest(raw):
    """xyf::manifest::Manifest from its bytes (the host layout) as test_manifest.fields reads it."""
    head = struct.unpack_from('<6BHIH2x4I', raw)
    m = dict(zip(('status', 'type', 'kind', 'machine', 'key', 'loader', 'line', 'keys', 'lines'), head))
    m.update(bytes=head[9], crc32=head[10], machines=head[11], core=head[12])
    m.update(sha256=raw[32:64], needs_os=raw[64:96])
    at = 96
    for name, size in TEXT:
        m[name] = raw[at : at + size].split(b'\0', 1)[0]
        at += size
    assert at == len(raw), 'Manifest layout changed'
    return SimpleNamespace(**m)


class NativePackageRecord(unittest.TestCase):
    def test_device_reader_and_host_twin_agree(self):
        decode = xyf_hosttest.module('package_record').decode
        sources = [
            case['source'].encode()
            for case in json.loads((ROOT / 'tests/native-json.json').read_text())
            if case['kind'] == 'package'
        ]
        base = dict(
            schema='xy-forever.package',
            schema_version=1,
            type='firmware',
            name='Firmware',
            bytes=23,
            crc32='12345678',
            sha256='a' * 64,
        )
        cases = [
            base,
            dict(base, generation='kit', needs_os='b' * 64),
            dict(
                schema='xy-forever.package',
                schema_version=1,
                type='mod',
                name='Synth',
                machine='synth',
                generation='kit',
            ),
            dict(
                schema='xy-forever.package',
                schema_version=1,
                type='mod-base',
                profile='kit',
                generation='kit',
                needs_os='b' * 64,
            ),
        ]
        choices = dict(
            type=['firmware', 'mod', 'mod-base', 'companion', '', ' firmware '],
            name=['', ' padded ', 'x' * 47, 'x' * 48],
            bytes=[0, 2**32 - 1, 2**32, -1, 1.5, '1', True],
            crc32=['01234567', 'ABCDEF00', '0' * 7],
            sha256=['b' * 64, 'b' * 63, 'B' * 64],
            generation=['kit', '.kit', ' kit ', 'kit/name'],
            needs_os=['a' * 64, ''],
            machines=[65535, 65536, '3'],
            loader=['yes', 'no', 'maybe', 1],
            services=[[], ['synth'], ['bad,item'], [0]],
            catalog_number=[None, [0, 2**32 - 1], [1], [1, 2, 3], ['1', 2]],
            engine=[None, 3, -1],
            module_base=[0, 2**32 - 1, '0x1'],
            unknown=['', 'x' * 127, 'x' * 128, 1, None],
            machine=['synth', 'sample', 'nope'],
            profile=['kit', '_kit'],
            licence=['x' * 63, 'x' * 64],
        )
        for key, values in choices.items():
            for value in values:
                cases.append(dict(base, **{key: value}))
        rng = random.Random(95)
        for _ in range(300):
            case = dict(base)
            for key in rng.sample(list(choices), rng.randrange(1, 7)):
                case[key] = rng.choice(choices[key])
            cases.append(case)
        cases.append(dict(base, **{'x%02d' % i: 'x' * 127 for i in range(26)}))
        sources += [json.dumps(case, separators=(',', ':')).encode() for case in cases]
        for raw in sources:
            with self.subTest(raw=raw):
                status, m = decode(raw)
                try:
                    want = ('ok', 0, None, R.parse(raw))
                except E.ManifestError as error:
                    want = (error.status, error.line, error.key, {})
                except native_json.RecordError:
                    want = None
                if want is None:
                    self.assertNotEqual(status, 0)
                    continue
                self.assertEqual(status, 0)
                m = manifest(m)
                ok = M.STATUS[m.status] == 'ok'
                key = M.KEYS[m.key] if m.key < len(M.KEYS) else None
                self.assertEqual((M.STATUS[m.status], m.line, key, M.fields(m) if ok else {}), want)
