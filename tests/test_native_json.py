"""Shared native/Python/browser schema cases, source preservation and freestanding budgets."""

import json
import tempfile
import unittest
from pathlib import Path

import pytest
import xyf_hosttest
from conftest import blackfin

from xy_forever import native_json as J
from xyf_dev.build import toolchain

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / 'tests/native-json.json'


@pytest.mark.gate
class NativeJson(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-json-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.work = Path(cls.tmp.name)
        cls.lib = xyf_hosttest.module('json')
        cls.packages = xyf_hosttest.module('package_record')

    def config(self, source):
        """The device's read of a configuration record: {base, packs, deleted, off} (names as text), None refused."""
        status, fields = self.lib.config(source)
        self.assertEqual(status == 0, fields is not None)
        return fields and {
            k: v if v is None else (v.decode() if isinstance(v, bytes) else [n.decode() for n in v])
            for k, v in fields.items()
        }

    def package(self, source):
        """Whether the device's package record reader takes the record (its JSON and field rules)."""
        return self.packages.decode(source)[0] == 0

    @staticmethod
    def twin(root):
        """The same read from the host twin's (config_read's) root."""
        desired = root['desired']
        return dict(
            base=desired['base'],
            packs=desired.get('packs'),
            deleted=desired.get('deleted') or None,
            off=desired.get('off') or None,
        )

    def test_shared_schema_fixtures(self):
        """Each case read by the device and its twin: refused alike, else the fields its text (the web client's
        view, clients/ts) names."""
        for case in json.loads(FIXTURES.read_text()):
            with self.subTest(case=case['name']):
                source, config = case['source'].encode(), case['kind'] == 'config'
                lines = None if case['text'] is None else dict(line.split('=', 1) for line in case['text'].splitlines())
                if not config:
                    try:
                        python = J.package_fields(source)
                    except ValueError:
                        python = None
                    self.assertEqual(python, lines)
                    self.assertEqual(self.package(source), lines is not None)
                    continue
                try:
                    python = self.twin(J.config_read(source))
                except ValueError:
                    python = None
                want = lines and dict(
                    base=lines['base'],
                    packs=lines['packs'].split(',') if 'packs' in lines else None,
                    deleted=lines['deleted'].split(',') if 'deleted' in lines else None,
                    off=lines['off'].split(',') if 'off' in lines else None,
                )
                if want and want['packs'] == ['']:
                    want['packs'] = []
                self.assertEqual(python, want)
                self.assertEqual(self.config(source), want)
                if case.get('canonical'):
                    self.assertEqual(J.config_document(lines), source + b'\n')

    def test_python_record_bytes_and_printable_ascii(self):
        def read(value):
            data = bytearray(b'{"schema":"xy-forever.package","schema_version":1,"type":"' + value + b'"}')
            before = bytes(data)
            try:
                return J.package_fields(data)['type']
            finally:
                self.assertEqual(data, before)

        for value in (b'', b' ~', rb'\\u0041'):
            self.assertEqual(read(value), json.loads(b'"' + value + b'"'))
        for value in (rb'\t', b'\x7f', 'é'.encode()):
            with self.assertRaisesRegex(J.RecordError, 'JSON field text'):
                read(value)
        with self.assertRaisesRegex(J.RecordError, 'Unicode escapes unsupported'):
            read(rb'\\\u0041' + b'\0')
        with self.assertRaisesRegex(J.RecordError, 'JSON syntax'):
            read(b'\0' + rb'\u0041')

    def test_document_writers_use_native_types_and_round_trip(self):
        package = J.package_document(
            dict(
                type='mod',
                name='Example "quoted" \\u literal',
                machine='synth',
                generation='v1',
                order='2',
                services='synth,delay',
                engine='-',
                module_base='0x8d2d0380',
                catalog_number='11,12',
            )
        )
        root = json.loads(package)
        self.assertEqual(root['services'], ['synth', 'delay'])
        self.assertEqual(root['module_base'], 0x8D2D0380)
        self.assertIsNone(root['engine'])
        self.assertTrue(self.package(package))
        self.assertEqual(J.package_fields(package)['module_base'], '0x8d2d0380')
        config = J.config_document(
            dict(
                base='stock',
                profile='p',
                generation='v1',
                memory='expanded',
                unverified='1',
                mods='a,ext-b',
                slot='mods-a',
                stamp='a' * 64,
                built='stock v1 00001234 2 expanded',
                packs='x,y',
                deleted='y',
            )
        )
        root = json.loads(config)
        self.assertTrue(root['desired']['unverified'])
        self.assertEqual(root['desired']['mods'], ['a', 'ext-b'])
        self.assertEqual(root['built']['set'], 0x1234)
        self.assertEqual(self.config(config), self.twin(J.config_read(config)))
        self.assertEqual(self.config(config), dict(base='stock', packs=['x', 'y'], deleted=['y'], off=None))

    def test_explicit_capacity_and_numeric_limits(self):
        # The record's field budget (4096 bytes as name=value lines) holds even when JSON quoting doubles its
        # values: this measured 8202-byte document is exactly at it, one byte more is refused.
        fields = dict(type='firmware', **{'x%02d' % i: '"' * 127 for i in range(31)})
        fields['x30'] = fields['x30'][:-10]
        escaped = J.package_document(fields)
        self.assertEqual(len(escaped), 8202)
        self.assertTrue(self.package(escaped))
        over = escaped.replace(b'"x30":"', b'"x30":"\\"')
        self.assertFalse(self.package(over))
        with self.assertRaises(J.RecordError):
            J.package_fields(over)
        data = J.package_document(dict(type='firmware', bytes=0xFFFFFFFF, machines=65535))
        self.assertTrue(self.package(data))
        for value in (-1, 0x100000000, True, 1.5, '1'):
            source = json.dumps(dict(schema=J.PACKAGE_SCHEMA, schema_version=1, type='firmware', bytes=value)).encode()
            self.assertFalse(self.package(source))
            with self.assertRaises(J.RecordError):
                J.package_fields(source)
        for data in (b'x' * (J.DOCUMENT_BYTES + 1), b'{}\0{}'):
            self.assertFalse(self.package(data))
            with self.assertRaises(J.RecordError):
                J.package_fields(data)

    def test_bounded_selection_properties_and_nesting(self):
        root = dict(
            schema=J.CONFIG_SCHEMA,
            schema_version=1,
            desired=dict(
                base='stock',
                profile='p',
                generation='v1',
                memory='standard',
                unverified=False,
                mods=['m%02d' % i for i in range(96)],
            ),
            built=None,
        )
        source = json.dumps(root).encode()
        self.assertEqual(self.config(source), self.twin(J.config_read(source)))
        root['desired']['mods'].append('overflow')
        source = json.dumps(root).encode()
        self.assertIsNone(self.config(source))
        with self.assertRaises(J.RecordError):
            J.config_read(source)
        for nested in ({'a': {'b': {'c': {}}}}, {'a': list(range(97))}):
            source = json.dumps(
                dict(schema=J.PACKAGE_SCHEMA, schema_version=1, type='firmware', nested=nested)
            ).encode()
            self.assertFalse(self.package(source))
            with self.assertRaises(J.RecordError):
                J.package_fields(source)

    def test_configuration_field_budget(self):
        """2048 bytes as name=value lines: 79 for these fields, the rest the mods (61 of 31 bytes, one of 17,
        commas); one byte more is refused by both readers. The packs have their own room: every one the OP-XY lists, with
        the longest name, on and marked; then no more than the record's bytes."""
        mods = ['%02d' % i + 'm' * 29 for i in range(61)] + ['z' * 17]
        root = dict(
            schema=J.CONFIG_SCHEMA,
            schema_version=1,
            desired=dict(base='stock', profile='p', generation='v1', memory='standard', unverified=False, mods=mods),
            built=None,
        )
        exact = json.dumps(root).encode()
        self.assertEqual(self.config(exact), self.twin(J.config_read(exact)))
        root['desired']['mods'][-1] += 'z'
        over = json.dumps(root).encode()
        self.assertIsNone(self.config(over))
        with self.assertRaises(J.RecordError):
            J.config_read(over)
        packs = ['%03d' % i + 'p' * 60 for i in range(256)]
        root['desired'].update(mods=[], packs=packs, deleted=packs)
        source = json.dumps(root, separators=(',', ':')).encode()
        self.assertEqual(self.config(source), self.twin(J.config_read(source)))
        self.assertEqual(self.config(source)['deleted'], packs)
        source += b' ' * (J.CONFIG_BYTES + 1 - len(source))
        self.assertIsNone(self.config(source))
        with self.assertRaises(J.RecordError):
            J.config_read(source)

    @pytest.mark.toolchain
    def test_blackfin_code_stack_and_workspace(self):
        asm = self.work / 'json.s'
        commands = [
            ['g++', *toolchain.CXX_FLAGS, '-fstack-usage', '-S', ROOT / 'native/json.cpp', '-o', asm],
            ['as', '-mcpu=bf707', '-o', 'json.o', asm],
            ['objdump', '-t', 'json.o'],
            ['objdump', '-h', 'json.o'],
        ]
        _, _, (_, symbols, _), (_, sections, _) = blackfin(self, commands, self.work)
        self.assertNotIn('*UND*', symbols)
        self.assertNotRegex(sections, r'\.(?:data|bss)\s+0*[1-9a-f]')
        frames = [int(line.split('\t')[1]) for line in asm.with_suffix('.su').read_text().splitlines()]
        self.assertLessEqual(max(frames), 256)
        # The Blackfin ABI uses 20 bytes/property and four-byte structure alignment.
        self.assertEqual(8452 + 20 * J.PROPERTY_COUNT, 11012)


if __name__ == '__main__':
    unittest.main()
