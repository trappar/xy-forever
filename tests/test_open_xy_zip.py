"""Open-XY builder ZIP import (`clients/python/src/xy_forever/open_xy_zip.py`, `xyf add`, `xyf dev <zip>`)."""

import hashlib
import io
import json
import shutil
import struct
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import pytest
from sim_base import UNAVAILABLE, stock
from test_ldr import image

from xy_forever import dev_entry, open_xy_mods, open_xy_zip, package_records, package_store, xyf, xyf_entry
from xy_forever.common import sha256_hex
from xy_forever.transport import unless_busy
from xyf_dev import sim
from xyf_dev.host import xyf_host as host


def make_zip(members, compression=zipfile.ZIP_STORED):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w', compression=compression) as zf:
        for name, data in members:
            zf.writestr(name, data)
    return buf.getvalue()


def xymod(mod_id):
    """A .xymod package holding only its header and manifest (format 4)."""
    manifest = {'schema': 'open-xy.module', 'schema_version': 1, 'id': mod_id, 'kind': 'synth', 'device': 'op-xy'}
    body = json.dumps(manifest).encode()
    body += b' ' * (-len(body) % 4)
    head = b'XYMD' + struct.pack('<HHI', 4, 32, 32 + len(body)), struct.pack('<HHIII', 0, 0, 32, len(body), 0)
    crc = zlib.crc32(head[0] + bytes(4) + head[1] + body)
    return head[0] + struct.pack('<I', crc) + head[1] + body


def mod_settings(*ids, version=1):
    return json.dumps(
        {'schema': 'open-xy.settings', 'schema_version': version, 'modules': {i: {'enabled': True} for i in ids}}
    ).encode()


def open_xy_bundle_bytes(
    os_ldr=None,
    content=None,
    *,
    version='0.0.8',
    source_sha256=None,
    build_format='opxy-kit-build/1',
    layout='default',
    interface=None,
    loader=None,
    extra=None,
    compression=zipfile.ZIP_STORED,
):
    os_ldr = stock() if os_ldr is None else os_ldr
    content = (
        {
            'op1_factory.json': b'{"openxy": 1}\n',
            'display/fm2op.svg': b'<svg id="fm2op"/>',
            'aux_presets/conductor/init.json': b'{"init": true}\n',
        }
        if content is None
        else content
    )
    files = {'os.ldr': sha256_hex(os_ldr)}
    members = [('os.ldr', os_ldr)]
    for rel, data in content.items():
        files['content/' + rel] = sha256_hex(data)
        members.append(('content/' + rel, data))
    for rel, data in (loader or {}).items():
        files['open-xy/' + rel] = sha256_hex(data)
        members.append(('open-xy/' + rel, data))
    build = {
        'format': build_format,
        'source_sha256': dev_entry.STOCK_SHA256 if source_sha256 is None else source_sha256,
        'files': files,
    }
    if version is not None:
        build['version'] = version
    if interface is not None:
        build['interface'] = interface
    members.append(('build.json', json.dumps(build).encode('utf-8')))
    if layout == 'default':
        layout_doc = {
            'format': 'opxy-layout/1',
            'profile': 'opxy-1.2.1',
            'selected': ['fm2op', 'conductor'],
            'extensions': ['capture'],
        }
        members.append(('layout.json', json.dumps(layout_doc).encode('utf-8')))
    elif layout is not None:
        members.append(('layout.json', json.dumps(layout).encode('utf-8')))
    for name, data in (extra or {}).items():
        members.append((name, data))
    return make_zip(members, compression=compression)


class TestOpenXyZip(unittest.TestCase):
    def test_parses_stored_and_deflated_zips(self):
        for compression in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            raw = open_xy_bundle_bytes(compression=compression)
            self.assertTrue(open_xy_zip.is_zip_data(raw))
            bundle = open_xy_zip.parse_zip_bytes(raw)
            self.assertEqual(bundle.version, '0.0.8')
            self.assertEqual(bundle.machines, ('fm2op', 'conductor'))
            self.assertEqual(bundle.extensions, ('capture',))
            self.assertEqual(
                sorted(bundle.content),
                ['aux_presets/conductor/init.json', 'display/fm2op.svg', 'op1_factory.json'],
            )

    def test_a_default_name_has_no_version_and_the_owners_own_stays(self):
        """The table of clients/ts/test/open-xy-zip.spec.ts."""
        self.assertEqual(open_xy_zip.default_name(), 'Open-XY')
        self.assertEqual(open_xy_zip.default_name(['open-xy', 'Mine', 'Open-XY 3']), 'Open-XY 2')
        self.assertEqual(open_xy_zip.default_name(['Open-XY', 'OPEN-XY 2']), 'Open-XY 3')
        for name in ('Open-XY 0.0.9', 'Open-XY 0.0.9 beta', 'Open-XY 0.3.0-beta.2', 'Open-XY beta'):
            self.assertEqual(open_xy_zip.updated_name(name, ['Mine']), 'Open-XY')
            self.assertEqual(open_xy_zip.updated_name(name, ['Open-XY']), 'Open-XY 2')
        for name in ('Open-XY', 'Open-XY 2', 'Open-XY 0.0.9 live', 'My Open-XY 0.0.9', 'Mine 0.0.9', 'Open-XY Live'):
            self.assertEqual(open_xy_zip.updated_name(name, ['Open-XY']), name)

    def test_refuses_invalid_zips(self):
        cases = [
            (b'not a zip', 'not a ZIP'),
            (make_zip([('os.ldr', stock())]), 'missing build.json'),
            (open_xy_bundle_bytes(build_format='other/1'), 'unsupported Open-XY build format'),
            (open_xy_bundle_bytes(source_sha256='0' * 64), 'stock OP-XY OS 1.2.1'),
            (open_xy_bundle_bytes(content={'display/fm2op.svg': b'<svg/>'}), 'missing content/op1_factory.json'),
            (open_xy_bundle_bytes(extra={'notes.txt': b'hi'}), 'unexpected files: notes.txt'),
            (open_xy_bundle_bytes(os_ldr=b'bad image' * 10), 'not an OS image'),
            (
                open_xy_bundle_bytes(content={'op1_factory.json': b'{}', 'dlc/p/a.wav': b'x'}),
                'may not touch dlc/',
            ),
            (
                open_xy_bundle_bytes(content={'op1_factory.json': b'{}', 'user/a.wav': b'x'}),
                'may not touch user/',
            ),
            (
                open_xy_bundle_bytes(content={'op1_factory.json': b'{}', 'a/b/c/deep.json': b'{}'}),
                'too deep',
            ),
            (
                open_xy_bundle_bytes(content={'op1_factory.json': b'{}', 'BootLoader.bin': b'x'}),
                'not allowed',
            ),
            (
                open_xy_bundle_bytes(layout={'format': 'opxy-layout/1', 'profile': 'opxy-1.2.5'}),
                'targets opxy-1.2.5',
            ),
        ]
        for raw, pattern in cases:
            with self.subTest(pattern=pattern), self.assertRaisesRegex(dev_entry.Refused, pattern):
                open_xy_zip.parse_zip_bytes(raw)

    def test_entry_files_valid_manifest_and_sorted_list(self):
        bundle = open_xy_zip.parse_zip_bytes(open_xy_bundle_bytes())
        files = open_xy_zip.entry_files(bundle, 'Open-XY 0.0.8')
        fields = package_records.parse(files['manifest.json'])
        self.assertEqual(fields['version'], '0.0.8')
        self.assertEqual(fields['kind'], 'open-xy')
        self.assertEqual(fields['content'], 'open-xy')
        self.assertEqual(fields['name'], 'Open-XY 0.0.8')
        self.assertEqual(fields['machines'], 2)
        self.assertEqual(fields['loader'], 'no')
        # a build with the loader and no mod yet still brings its settings
        bundle = open_xy_zip.parse_zip_bytes(open_xy_bundle_bytes(loader={'settings.json': mod_settings()}))
        with_loader = open_xy_zip.entry_files(bundle, 'Open-XY 0.0.8')
        self.assertEqual(package_records.parse(with_loader['manifest.json'])['loader'], 'yes')
        self.assertIn('content/aux_presets/conductor/init.json', files)
        self.assertIn('files.sha256', files)

    def test_a_0_4_0_previous_or_upgrade_entry_reads_as_unverified(self):
        """0.4.0 wrote kind custom (today's unverified) for its previous and upgrade entries: never ones xyf add
        replaces; an added firmware's custom stays."""
        record = xyf_entry.firmware_document('OP-XY', '1.2.5', 'custom', b'x')

        class Dev:
            def list_dir(self, path):
                return 0, [(1, 0, b'previous'), (1, 0, b'upgrade'), (1, 0, b'user-a')]

            def read_all(self, path, limit):
                return 0, record

        kinds = {i: f['kind'] for i, f in open_xy_zip.library_entries(Dev())}
        self.assertEqual(kinds, {'previous': 'unverified', 'upgrade': 'unverified', 'user-a': 'custom'})
        self.assertEqual([i for i in kinds if open_xy_zip._replaceable(i, kinds[i])], ['user-a'])


class TestOpenXyUpdate(unittest.TestCase):
    def test_the_entry_a_loader_build_updates(self):
        """As findOpenXy picks it (clients/ts/test/files.spec.ts)."""
        ran, base = [], ''

        class Dev:
            def list_dir(self, path):
                return 0, [(0, 9, name) for name in ran]

            def call(self, _kind, _request):
                return 0, bytes(20) + base.encode() + b'\0\0\0packs=\n\0'

        def entry(loader=None, kind='open-xy', **more):
            return {'kind': kind, **({'loader': loader} if loader else {}), **more}

        def pick(**entries):
            found = open_xy_zip.find_open_xy(Dev(), list(entries.items()))
            return found and found[0]

        others = {
            'stock': entry(kind='official'),
            'mine': entry(kind='custom'),
            'whole': entry('no'),
            'slot': entry('yes', source='xyf-persist'),
            'xyf-dev': entry('yes'),
        }
        self.assertIsNone(pick(**others))
        self.assertIsNone(pick(**others, previous=entry()))
        self.assertEqual(pick(**others, previous=entry(), a=entry('yes'), b=entry('yes')), 'a')
        base = 'b'
        self.assertEqual(pick(**others, a=entry('yes'), b=entry('yes')), 'b')
        ran.append(b'status-audio.json')
        self.assertEqual(pick(**others, previous=entry()), 'previous')
        self.assertEqual(pick(**others, previous=entry(), a=entry('yes')), 'a')

    def test_a_choice_is_stored_once_the_op_xy_says_so(self):
        replies = []

        class Dev:
            t = SimpleNamespace(pause=lambda _seconds: None)

            def call(self, _kind, _request):
                code, saving = replies.pop(0) if len(replies) > 1 else replies[0]
                return code, struct.pack('<5I', 2, 1, 0, 0, saving) + b'\0\0\0'

        for given, ok in (
            ([(0, 0)], True),
            ([(0, 1), (host.P.ids.S_BUSY, 0), (0, 1), (0, 0)], True),
            ([(0, 1), (0, 2)], False),  # its writes failed
            ([(0, 1)], False),  # never written
            ([(host.P.ids.S_BUSY, 0)], False),
        ):
            replies[:] = given
            self.assertIs(open_xy_zip._stored(Dev())[0], ok, given)


class TestXyfAddAndDevZip(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='xyf-zip-test-'))
        self.addCleanup(shutil.rmtree, self.tmp)

    def test_xyf_add_refuses_bad_arguments_before_connecting(self):
        archive = self.tmp / 'open-xy.zip'
        archive.write_bytes(open_xy_bundle_bytes())
        lines = []
        connect = mock.Mock()
        args = SimpleNamespace(archive=archive, name='A', replace='user-a', wait=1.0, verbose=False)
        self.assertEqual(xyf.add_firmware_zip(args, out=lines.append, connect=connect), 2)
        self.assertIn('not both', lines[-1])
        connect.assert_not_called()

        lines.clear()
        args = SimpleNamespace(archive=archive, name='Development A', replace=None, wait=1.0, verbose=False)
        self.assertEqual(xyf.add_firmware_zip(args, out=lines.append, connect=connect), 2)
        self.assertIn('xyf dev --persist', lines[-1])
        connect.assert_not_called()

        bad = self.tmp / 'bad.zip'
        bad.write_bytes(b'not a zip at all')
        lines.clear()
        args = SimpleNamespace(archive=bad, name=None, replace=None, wait=1.0, verbose=False)
        self.assertEqual(xyf.add_firmware_zip(args, out=lines.append, connect=connect), 2)
        self.assertIn('not a ZIP', lines[-1])
        connect.assert_not_called()

    def test_state_json_keeps_what_a_later_open_xy_added(self):
        """The rest of the rule, the same in both clients: clients/ts/test/open-xy-mods.spec.ts."""
        was = (
            '{"schema": "open-xy.state", "schema_version": 1, "new": [1.50],\n'
            '"numbers": {"ape": {"engine": 20, "page": 40, "x": 21}, "cat": {"bank": 22}%s},\n'
            '"skipped": {%s"dog": "later"}}\n'
        )
        skip = '"ape": {"crc32": "00000001", "reason": "crashed"}, '
        numbers = {
            'bat': ('engine', 23, 41),
            'eel': ('engine', 21, 42),
            'fox': ('player', 22, 43),
            'cat': ('engine', 24, 44),
        }
        self.assertEqual(
            open_xy_mods.seed_state((was % ('', skip)).encode(), numbers).decode(),
            was % (',\n  "bat": {"engine": 23, "page": 41}', skip),
        )
        self.assertEqual(
            open_xy_mods.seed_state((was % ('', skip)).encode(), {}, unskip=True).decode(),
            (was % ('', '')).replace('{"dog": "later"}', '{\n  "dog": "later"\n}'),
        )

    def test_xyf_dev_accepts_open_xy_zip_without_sdk_or_stock(self):
        archive = self.tmp / 'open-xy.zip'
        loader = {'modules/karplus.xymod': xymod('karplus'), 'settings.json': mod_settings('karplus')}
        archive.write_bytes(open_xy_bundle_bytes(loader=loader, interface=open_xy_mods.UNLIMITED))
        lines = []
        captured = {}
        order = []

        def step(name):
            return lambda _dev, mods, *_: order.append((name, list(mods))) or (True, '')

        def fake_connect(*_args, **_kwargs):
            dev = SimpleNamespace(t=mock.Mock(), hello_info=SimpleNamespace(proto='1.58'))
            return dev, 'sim', 'XYF1;service=usb;role=b;proto=1.48;version=0.1.0;image=00000000;mode=product'

        def fake_run(_dev, files, _out, _detail, content_first=False):
            captured['files'] = files
            order.append('run')
            captured['content_first'] = content_first
            return 0

        args = SimpleNamespace(
            folder=archive,
            sdk=self.tmp / 'no-sdk',
            stock_os=self.tmp / 'no-stock.ldr',
            wait=1.0,
            verbose=False,
            watch=False,
            persist=False,
        )
        with (
            mock.patch('xy_forever.device_jobs.ready'),
            mock.patch('xy_forever.xyf.os_log_names', return_value=[]),
            mock.patch('xy_forever.xyf.remember_dev'),
            mock.patch('xy_forever.dev_entry.preflight', return_value=False),
            mock.patch('xy_forever.dev_entry.run', side_effect=fake_run),
            mock.patch('xy_forever.open_xy_mods.check') as check,
            mock.patch('xy_forever.open_xy_mods.send', side_effect=step('send')),
            mock.patch('xy_forever.open_xy_mods.enable', side_effect=step('enable')) as enable,
        ):
            rc = xyf.dev_build(args, archive, out=lines.append, connect=fake_connect, menu=lambda *_: False)
        self.assertEqual(rc, 0, lines)
        self.assertEqual(order, [('send', ['karplus']), ('enable', ['karplus']), 'run'])
        self.assertIn('stay on after the test. Update XY Forever', lines[0])
        # so they are no more than the Open-XY that is there takes, whatever the build tried does
        self.assertEqual((check.call_args.args[2], enable.call_args.args[3]), ('', ''))
        fields = package_records.parse(captured['files']['manifest.json'])
        self.assertEqual((fields['kind'], fields['loader']), (dev_entry.KIND_OPEN_XY, 'yes'))
        self.assertIn('content/op1_factory.json', captured['files'])
        self.assertIn('content/display/fm2op.svg', captured['files'])

    def test_parser_registers_add_subcommand(self):
        parsed = xyf.parser().parse_args(['add', 'open-xy.zip', '--name', 'My Open-XY'])
        self.assertEqual(parsed.command, 'add')
        self.assertEqual(parsed.archive, Path('open-xy.zip'))
        self.assertEqual(parsed.name, 'My Open-XY')
        self.assertIsNone(parsed.replace)


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class TestOpenXyZipSim(unittest.TestCase):
    @pytest.mark.gate
    def test_xyf_add_and_active_replace_on_simulator(self):
        """Kept: verifies xyf add, automatic content switching, active replace and a replace of a pick only against the
        simulator."""
        # removed once the simulator, a later cleanup, has stopped writing in it
        tmp = self.enterContext(tempfile.TemporaryDirectory(prefix='xyf-zip-sim-'))
        work = Path(tmp)
        seeded = sim.seed(work / 'seed')
        official_catalog = (seeded / 'content/op1_factory.json').read_bytes()
        official_sha = hashlib.sha256(official_catalog).hexdigest()
        base_dir = seeded / 'xy-forever/firmware/opxy-121'
        (base_dir / 'content.sha256').write_text('%s  op1_factory.json\n' % official_sha)
        (base_dir / 'firmware.version').write_text('1.2.1\n')

        os1 = image([(4, dev_entry.ENTRY_POINT, 4, 0, b'\x01\x00\x00\x00')], dev_entry.ENTRY_POINT)
        os2 = image([(4, dev_entry.ENTRY_POINT, 4, 0, b'\x02\x00\x00\x00')], dev_entry.ENTRY_POINT)
        zip1 = work / 'open-xy-1.zip'
        zip2 = work / 'open-xy-2.zip'
        mods = {'modules/karplus.xymod': xymod('karplus'), 'settings.json': mod_settings('karplus')}
        zip1.write_bytes(
            open_xy_bundle_bytes(
                os_ldr=os1,
                loader=mods,
                content={
                    'op1_factory.json': b'{"build":1}\n',
                    'display/fm2op.svg': b'<svg id="1"/>',
                    'aux_presets/conductor/init.json': b'{"v":1}\n',
                },
            )
        )
        zip2.write_bytes(
            open_xy_bundle_bytes(
                os_ldr=os2,
                content={
                    'op1_factory.json': b'{"build":2}\n',
                    'display/ether.svg': b'<svg id="2"/>',
                    'aux_presets/conductor/init.json': b'{"v":2}\n',
                },
            )
        )

        s = sim.Simulator(seeded, work / 'bootpart.bin', log=work / 'sim.log').start()
        self.addCleanup(s.stop)
        dev = host.Device(host.TcpPort(s.address), on_log=None)
        self.addCleanup(dev.t.close)
        self.assertEqual(dev.hello()[0], 0)
        s.settle()

        # Add Open-XY build 1, with the loader and a mod
        (seeded / 'open-xy').mkdir()
        (seeded / 'open-xy/settings.json').write_bytes(mod_settings('mine'))
        lines = []
        rc = open_xy_zip.add_bundle(dev, open_xy_zip.parse_zip(zip1), out=lines.append)
        self.assertEqual(rc, 0, lines)
        entry_id = 'user-open-xy'
        entry_dir = seeded / 'xy-forever/firmware' / entry_id
        self.assertTrue((entry_dir / 'os.ldr').is_file())
        self.assertEqual((entry_dir / 'content/display/fm2op.svg').read_bytes(), b'<svg id="1"/>')

        # Its mods are where the loader reads them, turned on beside the owner's own
        settings = seeded / 'open-xy/settings.json'
        self.assertEqual((seeded / 'open-xy/modules/karplus.xymod').read_bytes(), xymod('karplus'))
        self.assertEqual(
            json.loads(settings.read_text())['modules'], {'mine': {'enabled': True}, 'karplus': {'enabled': True}}
        )
        self.assertEqual(lines[0], 'xyf add: mod files sent: 1 of 1')
        self.assertEqual(lines[-1], 'xyf add: mods turned on: 1')
        bundle = open_xy_zip.parse_zip(zip1)
        self.assertEqual(open_xy_mods.send(dev, bundle.mods), (True, 'mod files sent: 0 of 1'))
        # The number its layout has, for projects made with an earlier build; then an interrupted send's copies
        numbers = {'karplus': ('engine', 191, 251)}
        state = seeded / 'open-xy/state.json'
        self.assertEqual(open_xy_mods.enable(dev, bundle.mods, numbers, bundle.interface), (True, 'mods turned on: 1'))
        self.assertEqual(state.read_bytes(), open_xy_mods.seed_state(None, numbers))
        for path in (state, settings):
            path.rename(path.with_suffix('.previous.json'))
        numbers['weave'] = ('engine', 7, 8)
        self.assertEqual(
            open_xy_mods.enable(dev, {'weave': b''}, numbers, bundle.interface), (True, 'mods turned on: 1')
        )
        self.assertEqual(sorted(json.loads(state.read_text())['numbers']), ['karplus', 'weave'])
        self.assertEqual(sorted(json.loads(settings.read_text())['modules']), ['karplus', 'mine', 'weave'])
        self.assertEqual(list((seeded / 'open-xy').glob('*.previous.json')), [])
        # An entry this client doesn't know, or a newer version's file: whole, so an old copy says nothing
        held, copy = state.read_bytes(), state.with_suffix('.previous.json')
        old = open_xy_mods.seed_state(None, {'karplus': ('engine', 191, 251)})
        for version, later in ((1, b'"later": {"bank": 1}, "weave": {"engine": 4, "page": 9}'), (2, b'"later": 1')):
            whole = b'{"schema":"open-xy.state","schema_version":%d,"numbers":{%s}}' % (version, later)
            state.write_bytes(whole)
            copy.write_bytes(old)
            self.assertEqual(open_xy_mods.keep_numbers(dev, {'weave': ('engine', 7, 8)}), (True, ''))
            self.assertEqual(state.read_bytes(), whole)
        copy.unlink()
        state.write_bytes(held)
        settings.write_bytes(mod_settings(version=2))  # a newer Open-XY's: left alone, and said so
        self.assertEqual(
            open_xy_mods.enable(dev, bundle.mods, bundle.numbers, bundle.interface), (True, open_xy_mods.KEPT)
        )
        self.assertEqual(settings.read_bytes(), mod_settings(version=2))

        # The same build again, after two crashes that name no mod: in place, and its mods can load
        (seeded / 'open-xy/logs').mkdir()
        crash = seeded / 'open-xy/crash.json'
        crash.write_text('{"schema":"open-xy.crash","schema_version":1,"unattributed_in_a_row":2}')
        next_start = seeded / 'open-xy/next-start.json'
        next_start.write_text('{"schema":"open-xy.next-start","schema_version":2}')
        for name in ('starting.json', 'starting-gui.json', 'status-audio.json', 'status-gui.json'):
            (seeded / 'open-xy/logs' / name).write_text('{"attempts":2}')
        held = json.loads(state.read_text())
        skipped = {'weave': {'crc32': '0012abcd', 'reason': 'crashed'}}
        state.write_text(json.dumps({**held, 'skipped': skipped}))
        newer = {'schema': 'open-xy.settings', 'schema_version': 2, 'modules': {'mine': {'enabled': False}}}
        settings.write_text(json.dumps(newer))
        lines.clear()
        self.assertEqual(open_xy_zip.add_bundle(dev, bundle, name='Other', out=lines.append), 0, lines)
        self.assertEqual(lines[0], 'xyf add: updates Open-XY (0.0.8) in place, keeping its name')
        self.assertEqual(
            lines[-1],
            "xyf add: mods turned on: 1; the newer Open-XY's mod settings are kept in open-xy/settings.newer.json",
        )
        self.assertEqual([i for i, _ in open_xy_zip.library_entries(dev) if i.startswith('user-')], [entry_id])
        self.assertEqual(json.loads(state.read_text()), {**held, 'skipped': {}})
        self.assertEqual(json.loads((seeded / 'open-xy/settings.newer.json').read_text()), newer)
        self.assertEqual(
            json.loads(settings.read_text())['modules'], {'karplus': {'enabled': True}, 'mine': {'enabled': False}}
        )
        self.assertFalse(crash.exists() or next_start.exists())
        self.assertEqual(list((seeded / 'open-xy/logs').iterdir()), [])

        # A mod that is there and off gets its file and stays off, as one with a switch that waits to turn it off;
        # one whose file is gone is turned on
        def modules(**on):
            doc = {'schema': 'open-xy.settings', 'schema_version': 1}
            doc['modules'] = {i: {'enabled': v} for i, v in on.items()}
            # by the OP-XY, whose menu then knows what a switch would change
            self.assertEqual(
                open_xy_mods._write_contract(dev, open_xy_mods.SETTINGS, json.dumps(doc).encode(), False)[0], True
            )

        def again():
            lines.clear()
            self.assertEqual(open_xy_zip.add_bundle(dev, bundle, out=lines.append), 0, lines)
            found = json.loads(settings.read_text())['modules']
            return {i: entry['enabled'] for i, entry in found.items()}, lines[-1]

        karplus = seeded / 'open-xy/modules/karplus.xymod'
        modules(karplus=False, mine=False)
        karplus.write_bytes(b'old')
        self.assertEqual(again(), ({'karplus': False, 'mine': False}, 'xyf add: mods turned on: 0; left off: 1'))
        self.assertEqual(karplus.read_bytes(), xymod('karplus'))
        karplus.unlink()
        self.assertEqual(again(), ({'karplus': True, 'mine': False}, 'xyf add: mods turned on: 1'))
        self.assertEqual(karplus.read_bytes(), xymod('karplus'))
        for switch, stored, want in ((b'-karplus', True, True), (b'+karplus', False, True)):
            modules(karplus=stored)
            request = struct.pack('<II', 2, 0) + b'\0' + switch + b'\0\0'
            request += hashlib.sha256(request).digest()
            self.assertEqual(unless_busy(dev, lambda r=request: dev.call(host.P.ids.CONFIG_SET, r))[0], 0, switch)
            self.assertEqual(again()[0], {'karplus': want})
            # one that turns it off still waits; '+' goes once the menu has read the settings again
            self.assertEqual('-karplus' in open_xy_mods._waiting(dev)[1], switch == b'-karplus')
            self.assertEqual(open_xy_mods._drop_switches(dev, ['karplus']), (True, ''))
        # one marked in the menu to be deleted counts as deleted: turned on, and the mark taken away by its switch
        modules(karplus=False)
        sent, call = [], dev.call
        with (
            mock.patch.object(open_xy_mods, '_waiting', lambda dev: (0, ['-karplus', '!+karplus'])),
            mock.patch.object(
                dev, 'call', lambda cmd, body=b'', **kw: sent.append((cmd, body)) or call(cmd, body, **kw)
            ),
        ):
            self.assertEqual(again()[0], {'karplus': True})
        self.assertIn(b'+karplus', b''.join(body for cmd, body in sent if cmd == host.P.ids.CONFIG_SET))

        # Switch to it: automatic content switch installs its files
        ok, note = open_xy_zip._prepare(dev, entry_id)
        self.assertTrue(ok, note)
        self.assertEqual((seeded / 'content/op1_factory.json').read_bytes(), b'{"build":1}\n')
        self.assertEqual((seeded / 'content/display/fm2op.svg').read_bytes(), b'<svg id="1"/>')
        self.assertEqual((seeded / 'content/aux_presets/conductor/init.json').read_bytes(), b'{"v":1}\n')

        # Replace while active: automatically restores official, publishes build 2, installs build 2's content
        lines.clear()
        rc = open_xy_zip.add_bundle(dev, open_xy_zip.parse_zip(zip2), replace=entry_id, out=lines.append)
        self.assertEqual(rc, 0, lines)
        self.assertFalse((seeded / 'content/display/fm2op.svg').exists())
        self.assertEqual((seeded / 'content/display/ether.svg').read_bytes(), b'<svg id="2"/>')
        self.assertEqual((seeded / 'content/aux_presets/conductor/init.json').read_bytes(), b'{"v":2}\n')
        self.assertEqual((seeded / 'content/op1_factory.json').read_bytes(), b'{"build":2}\n')

        # Switch back to opxy-121: removes Open-XY files and restores official catalog
        ok, note = open_xy_zip._prepare(dev, 'opxy-121')
        self.assertTrue(ok, note)
        self.assertFalse((seeded / 'content/display/ether.svg').exists())
        self.assertFalse((seeded / 'content/aux_presets/conductor/init.json').exists())
        self.assertEqual((seeded / 'content/op1_factory.json').read_bytes(), official_catalog)

        # Picked to boot next only (its content not in place): a replace sends the build alone, as the web app's
        # (the next start puts its content in place)
        self.assertEqual(dev.set_startup(entry_id), 0)
        lines.clear()
        rc = open_xy_zip.add_bundle(dev, open_xy_zip.parse_zip(zip1), replace=entry_id, out=lines.append)
        self.assertEqual(rc, 0, lines)
        self.assertEqual((entry_dir / 'content/display/fm2op.svg').read_bytes(), b'<svg id="1"/>')
        self.assertFalse((seeded / 'content/display/fm2op.svg').exists())
        self.assertEqual((seeded / 'content/op1_factory.json').read_bytes(), official_catalog)
        self.assertEqual(open_xy_zip._saved(dev)[0], entry_id)
        self.assertEqual(dev.set_startup('opxy-121'), 0)

        # In place while another firmware is the startup one: that choice stays. A mark to delete the entry goes
        self.assertTrue(open_xy_zip._prepare(dev, entry_id)[0])
        self.assertEqual(dev.set_startup('opxy-121'), 0)
        packs = 'packs=\ndeleted=%s\noff=\n' % entry_id
        request = struct.pack('<II', 2, 0) + b'opxy-121\0\0' + packs.encode() + b'\0'
        code, _ = dev.call(host.P.ids.CONFIG_SET, request + hashlib.sha256(request).digest())
        self.assertEqual(code, 0)
        self.assertIn(entry_id, open_xy_zip._saved(dev)[1])
        self.assertEqual(open_xy_zip.add_bundle(dev, bundle, out=lines.append), 0, lines)
        base, packs = open_xy_zip._saved(dev)
        self.assertEqual(base, 'opxy-121')
        self.assertNotIn(entry_id, packs)
        self.assertEqual((seeded / 'content/op1_factory.json').read_bytes(), official_catalog)

    @pytest.mark.gate
    def test_a_cut_before_each_step_of_an_update_is_finished_by_the_next(self):
        """Kept: what the OP-XY has stored when the power goes, which only the menu's own deferred writes show."""
        tmp = self.enterContext(tempfile.TemporaryDirectory(prefix='xyf-cut-sim-'))
        seeded = sim.seed(Path(tmp) / 'seed')
        base_dir = seeded / 'xy-forever/firmware/opxy-121'
        official = hashlib.sha256((seeded / 'content/op1_factory.json').read_bytes()).hexdigest()
        (base_dir / 'content.sha256').write_text('%s  op1_factory.json\n' % official)
        (base_dir / 'firmware.version').write_text('1.2.1\n')
        mods = {'modules/%s.xymod' % i: xymod(i) for i in ('dust', 'silt')}
        builds = []
        for word in (b'\1', b'\2'):
            os_ldr = image([(4, dev_entry.ENTRY_POINT, 4, 0, word + bytes(3))], dev_entry.ENTRY_POINT)
            loader = {**mods, 'settings.json': mod_settings('dust', 'silt')}
            data = open_xy_bundle_bytes(os_ldr, {'op1_factory.json': b'{"b":"%x"}\n' % word[0]}, loader=loader)
            builds.append(open_xy_zip.parse_zip_bytes(data))
        s = sim.Simulator(seeded, Path(tmp) / 'bootpart.bin', log=Path(tmp) / 'sim.log').start()
        self.addCleanup(s.stop)
        dev = host.Device(host.TcpPort(s.address), on_log=None)
        self.addCleanup(dev.t.close)
        self.assertEqual(dev.hello()[0], 0)
        s.settle()
        entry_id = 'user-open-xy'
        entry = seeded / 'xy-forever/firmware' / entry_id
        settings, silt = seeded / 'open-xy/settings.json', seeded / 'open-xy/modules/silt.xymod'
        self.assertEqual(open_xy_zip.add_bundle(dev, builds[0], out=str), 0)
        self.assertTrue(open_xy_zip._prepare(dev, entry_id)[0])
        self.assertTrue(open_xy_zip._stored(dev)[0])

        def cut(owner, name, nth=1):
            """The link goes before owner.name's nth call."""
            real, left = getattr(owner, name), [nth]

            def call(*args, **kwargs):
                left[0] -= 1
                if left[0] == 0:
                    raise OSError('cut')
                return real(*args, **kwargs)

            return mock.patch.object(owner, name, call)

        steps = [
            (open_xy_mods, 'send'),
            (open_xy_zip, '_prepare'),
            (package_store.Session, 'publish'),
            (package_store.Session, 'rename', 1),
            (package_store.Session, 'rename', 2),
            (open_xy_mods, 'keep_numbers'),
            (open_xy_mods, '_forget_starts'),
            (open_xy_mods, '_start_settings'),
            (open_xy_mods, 'enable'),
            (open_xy_mods, 'send', 2),
        ]
        config = seeded / 'xy-forever/config.json'
        set_startup = dev.set_startup

        def stored():
            return json.loads(config.read_text())['desired']['base']

        def set_later(chosen, prepare=False):
            # as an OP-XY does, which has stored the restored firmware as the choice by then
            if not prepare:
                s.until(lambda: stored() == 'opxy-121', 'the original OS stored')
            return set_startup(chosen, prepare)

        dev.set_startup = set_later
        for n, step in enumerate(steps, 1):
            with self.subTest(step=step[1:]):
                bundle = builds[n % 2]
                # dust is there and off; silt was deleted, its entry still off
                silt.unlink(missing_ok=True)
                off = {'schema': 'open-xy.settings', 'schema_version': 1}
                off['modules'] = {i: {'enabled': False} for i in ('dust', 'silt')}
                settings.write_text(json.dumps(off))
                manifest = entry / 'manifest.json'  # as an older version named it
                manifest.write_text(manifest.read_text().replace('"Open-XY"', '"Open-XY 0.0.8"'))
                self.assertIn('"Open-XY 0.0.8"', manifest.read_text())
                with cut(*step), self.assertRaisesRegex(OSError, 'cut'):
                    open_xy_zip.add_bundle(dev, bundle, out=str)
                self.assertEqual(stored(), entry_id, 'what a power cut leaves')
                self.assertEqual(open_xy_zip.add_bundle(dev, bundle, out=str), 0)
                self.assertEqual((entry / 'os.ldr').read_bytes(), bundle.os_ldr)
                self.assertEqual(json.loads(manifest.read_text())['name'], 'Open-XY')
                self.assertTrue(silt.is_file())
                on = {i: m['enabled'] for i, m in json.loads(settings.read_text())['modules'].items()}
                self.assertEqual(on, {'dust': False, 'silt': True})
                self.assertTrue(open_xy_zip._prepare(dev, entry_id)[0])
                self.assertTrue(open_xy_zip._stored(dev)[0])

        # one that is never written ends it before anything is replaced
        lines, before = [], (entry / 'os.ldr').read_bytes()
        with mock.patch.object(open_xy_zip, '_stored', return_value=(False, 'nothing was replaced')):
            self.assertEqual(open_xy_zip.add_bundle(dev, builds[1], out=lines.append), 1)
        self.assertIn('xyf add: nothing was replaced', lines)
        self.assertEqual((entry / 'os.ldr').read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
