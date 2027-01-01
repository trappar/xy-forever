"""`xyf`, the developer package's command (clients/python/src/xy_forever/xyf.py, dev_entry.py): the protocol check at connect;
`xyf dev`'s check that a build is Open-XY's assembly of stock OS 1.2.1, the library entry it makes, its refusals
before any device work and its hand-over to the connection; `--watch` on new and rebuilt builds; `xyf stock-os`
copying the checked stock image; `xyf logs` copying only what is new and printing the tail of the OS's newest log
, and whether it is the last `xyf dev` boot's; the Windows serial port. No device; two tests run against the
simulator (skipped without the private stock images): `xyf logs`, and `xyf menu` started during a boot; the push
and the boot once in the simulator: test_sim_xyf_dev.py."""

import json
import os
import plistlib
import shutil
import struct
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import pytest
from sim_base import UNAVAILABLE, profile_for, stock
from test_ldr import header, image

from xy_forever import (
    dev_entry,
    device_client,
    device_jobs,
    host_trust,
    menu_log,
    midi_menu,
    open_xy_zip,
    package_records,
    transport,
    xyf,
    xyf_entry,
)
from xy_forever import device_settings as xyf_settings
from xy_forever import usb_proto as P
from xy_forever.common import sha256_hex
from xy_forever.ldr import parse_ldr
from xyf_dev import sim

HELLO = 'XYF1;service=usb;role=b;proto=%s;version=0.1.0;image=00000000;mode=product'


def assemble(base, profile, module=b'\x11' * 64):
    """Open-XY's assembly (tooling/firmware.py assemble): base with the profile's edits, the module record before
    FINAL, FIRST's length fixed."""
    patched = bytearray(base)
    for patch in profile['patches']:
        offset, length = int(patch['file_offset'], 16), patch['length']
        after = bytes.fromhex(patch['after']) if len(patch.get('after', '')) == 2 * length else b'\xee' * length
        patched[offset : offset + length] = after
    blocks = parse_ldr(base)
    at = blocks[-1].offset
    body = bytes(patched[16:at]) + header(4, profile['module_base'], len(module)) + module + bytes(patched[at:])
    return header(0x5004, blocks[0].target, 0, len(body)) + body


class Synthetic:
    """A synthetic stock image and its profile (sim_base's), standing in for OS 1.2.1 (the pin patched)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='xyf-test-'))
        self.addCleanup(shutil.rmtree, self.tmp)
        self.stock = stock()
        self.profile = profile_for(self.stock)
        self.image = assemble(self.stock, self.profile)
        for name, value in (('STOCK_SHA256', self.profile['stock_sha256']), ('STOCK_BYTES', len(self.stock))):
            patcher = mock.patch.object(dev_entry, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.sdk = self.tmp / 'open-xy'
        (self.sdk / 'profiles').mkdir(parents=True)
        (self.sdk / 'profiles' / 'opxy-1.2.1.json').write_text(json.dumps(self.profile))
        self.stock_path = self.tmp / 'stock-1.2.1' / 'os.ldr'
        self.stock_path.parent.mkdir()
        self.stock_path.write_bytes(self.stock)

    def build(self, name='mine-001', image=None, content=None, done=True):
        """An `sdk.py build --out` folder."""
        folder = self.tmp / 'builds' / name
        (folder / 'candidate').mkdir(parents=True, exist_ok=True)
        (folder / 'candidate' / 'os.ldr').write_bytes(self.image if image is None else image)
        for rel, data in (content or {'op1_factory.json': b'{"catalog": 1}', 'display/mine.svg': b'<svg/>'}).items():
            path = folder / 'candidate' / 'content' / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        if done:
            files = {
                path.relative_to(folder).as_posix(): sha256_hex(path.read_bytes())
                for path in (folder / 'candidate').rglob('*')
                if path.is_file()
            }
            files['analysis/module.bin'] = sha256_hex(b'not uploaded')
            manifest = dict(schema=1, target=dev_entry.PROFILE, files=files)
            verified = dict(
                target=dev_entry.PROFILE,
                fresh_source_rebuild_matches=True,
                original_entry_preserved=True,
                os_sha256=files['candidate/os.ldr'],
            )
            (folder / 'manifest.json').write_text(json.dumps(manifest))
            (folder / 'verification.json').write_text(json.dumps(verified))
        return folder


def dev_args(**kw):
    values = dict(sdk=None, stock_os=None, wait=1.0, verbose=False, watch=False)
    values.update(kw)
    return SimpleNamespace(**values)


class ProtocolTest(unittest.TestCase):
    def test_the_range_and_the_lines(self):
        for proto in ('1.48', '1.49', '1.99'):  # 0.5.0's protocol, or a later 1.x
            self.assertIsNone(xyf.protocol_problem(HELLO % proto))
        older = xyf.protocol_problem(HELLO % '1.47')
        self.assertEqual(
            older,
            'the OP-XY speaks XY Forever protocol 1.47; xyf needs 1.48 or a later 1.x. Update XY Forever at '
            'https://xy-forever.trappar.com (Connect device, then Update on the Device page)',
        )
        self.assertIn('protocol 1; xyf needs 1.48', xyf.protocol_problem('XYF1;service=usb;role=b;proto=1'))
        newer = xyf.protocol_problem(HELLO % '2.0')
        self.assertIn('protocol 2.0; xyf needs 1.48 or a later 1.x. Update xyf: pip install -U xy-forever', newer)

    def test_a_mismatch_closes_the_port(self):
        port = mock.Mock()
        dev = SimpleNamespace(t=port)
        with mock.patch('xy_forever.device_client.connect', return_value=(dev, 'sim', HELLO % '1.29')):
            with self.assertRaisesRegex(xyf.Incompatible, 'protocol 1.29'):
                xyf.checked_connect(1.0)
        port.close.assert_called_once()


class CheckTest(Synthetic, unittest.TestCase):
    def test_what_the_device_admits_passes(self):
        for data in (self.image, self.stock):  # Open-XY's build, and any other image the device boots
            dev_entry.check_image(data)

    def test_what_the_device_refuses_is_refused_first(self):
        entry = parse_ldr(self.stock)[-1].target
        cases = [
            (b'not an image', 'is 12 bytes: XY Forever boots 32 to'),
            (b'\0' * 64, 'is not an OS image'),
            (image([(4, 0x8A000000, 4, 0, b'\0\0\0\0'), (4, entry, 4, 0, b'\0' * 4)], entry), 'never loads an image'),
            (image([(4, 0x70000000, 4, 0, b'\0\0\0\0'), (4, entry, 4, 0, b'\0' * 4)], entry), 'never loads an image'),
            (image([(4, 0x11A10000, 4, 0, b'\0' * 4)], 0x11A10000), 'starts at 0x11a10000'),
        ]
        for data, pattern in cases:
            with self.subTest(pattern=pattern), self.assertRaisesRegex(dev_entry.Refused, pattern):
                dev_entry.check_image(data)

    def test_which_it_is(self):
        self.assertTrue(dev_entry.open_xy_build(self.image, self.stock, self.profile))
        changed = bytearray(self.image)
        changed[112 + 0x90] ^= 1  # a byte of the stock text record outside every edit (sim_base's TEXT_AT)
        for other in (bytes(changed), self.stock, assemble(self.stock, dict(self.profile, module_base=0x8D000000))):
            self.assertFalse(dev_entry.open_xy_build(other, self.stock, self.profile))
        self.assertEqual(dev_entry.which(self.image, self.stock_path, self.sdk), dev_entry.OPEN_XY)
        self.assertEqual(dev_entry.which(bytes(changed), self.stock_path, self.sdk), dev_entry.OTHER)
        self.assertEqual(dev_entry.which(self.image, self.tmp / 'none', self.sdk), dev_entry.UNKNOWN)  # no stock here
        self.assertEqual(dev_entry.which(self.image, self.stock_path, self.tmp), dev_entry.UNKNOWN)  # no profile

    def test_the_kind_of_an_added_firmware(self):
        """One rule for xyf dev and the website: an Open-XY build is open-xy and may ship content; any other image is
        custom (it boots as given), and content with it is refused, whether it is told apart or can't be."""
        assets = {'op1_factory.json': b'{}'}
        known, none = (self.stock_path, self.sdk), (self.tmp / 'none', self.sdk)
        for data, given, where, kind in (
            (self.image, assets, known, 'open-xy'),
            (self.image, {}, known, 'open-xy'),
            (self.stock, {}, known, 'custom'),
            (self.stock, assets, known, 'remove content/'),
            (self.image, {}, none, 'custom'),  # can't tell, bare: custom
            (self.image, assets, none, "can't tell.*xyf stock-os.*--sdk"),
        ):
            with self.subTest(kind=kind, content=bool(given), where=where[0].name):
                if kind in ('open-xy', 'custom'):
                    self.assertEqual(dev_entry.entry_kind(data, given, *where), kind)
                else:
                    with self.assertRaisesRegex(dev_entry.Refused, kind):
                        dev_entry.entry_kind(data, given, *where)

    def test_a_build_the_comparison_cannot_tell_is_known_by_its_own_list(self):
        """Full memory and fast memory move and add boot records; sdk.py build's manifest.json lists what it wrote."""
        assets, where = {'display/mine.svg': b'<svg/>', 'op1_factory.json': b'{}'}, (self.stock_path, self.sdk)
        other, changed = self.stock, bytearray(self.stock)  # images the comparison calls another one
        changed[112 + 0x90] ^= 1
        files = {'candidate/os.ldr': sha256_hex(other), 'analysis/module.elf': '0' * 64}
        files.update(('candidate/content/' + n, sha256_hex(d)) for n, d in assets.items())
        good = {'schema': 1, 'target': 'opxy-1.2.1', 'files': files}
        build = self.tmp / 'full-memory'
        build.mkdir()

        def kind(manifest, data=other, content=assets):
            (build / 'manifest.json').write_text(manifest if isinstance(manifest, str) else json.dumps(manifest))
            return dev_entry.entry_kind(data, content, *where, build)

        self.assertEqual(kind(good), 'open-xy')
        for name, args in {
            'another target': ({**good, 'target': 'opxy-1.2.0'},),
            'another schema': ({**good, 'schema': 2},),
            'no list': ({**good, 'files': None},),
            'another image': (good, changed),
            'another content file': (good, other, {**assets, 'op1_factory.json': b'[]'}),
            'a file it does not list': (good, other, {**assets, 'display/more.svg': b'<svg/>'}),
            'a file missing': (good, other, {'op1_factory.json': b'{}'}),
            'not JSON': ('{',),
        }.items():
            with self.subTest(name), self.assertRaisesRegex(dev_entry.Refused, 'remove content/'):
                kind(*args)
        (build / 'manifest.json').unlink()
        with self.assertRaisesRegex(dev_entry.Refused, 'remove content/'):
            dev_entry.entry_kind(other, assets, *where, build)

    def test_the_build_and_the_entry(self):
        image, content = dev_entry.read_build(self.build())
        self.assertEqual((image, sorted(content)), (self.image, ['display/mine.svg', 'op1_factory.json']))
        self.assertEqual(dev_entry.read_build(self.build() / 'candidate')[0], self.image)  # the candidate folder too
        self.assertEqual(dev_entry.read_build(self.build() / 'candidate' / 'os.ldr'), (self.image, {}))  # a file
        files = dev_entry.entry_files(image, content, dev_entry.KIND_OPEN_XY)
        self.assertEqual(
            sorted(files),
            ['content/display/mine.svg', 'content/op1_factory.json', 'files.sha256', 'manifest.json', 'os.ldr'],
        )
        fields = package_records.parse(files['manifest.json'], 'manifest.json')
        digest = sha256_hex(self.image)
        self.assertEqual(
            {k: fields[k] for k in ('type', 'kind', 'needs_os', 'generation', 'profile', 'sha256', 'version')},
            dict(
                type='firmware',
                kind='open-xy',
                version=digest[:12],
                needs_os=dev_entry.STOCK_SHA256,
                generation='dev-' + digest[:12],
                profile='opxy-1.2.1',
                sha256=digest,
            ),
        )
        plain = dev_entry.entry_files(self.stock, {}, dev_entry.KIND_CUSTOM)  # any other image: a plain firmware entry
        self.assertEqual(sorted(plain), ['files.sha256', 'manifest.json', 'os.ldr'])
        fields = package_records.parse(plain['manifest.json'], 'manifest.json')
        self.assertEqual((fields['kind'], 'generation' in fields, 'needs_os' in fields), ('custom', False, False))
        with self.assertRaisesRegex(dev_entry.Refused, 'only an Open-XY build ships content'):
            dev_entry.entry_files(self.stock, content, dev_entry.KIND_CUSTOM)
        with self.assertRaisesRegex(dev_entry.Refused, 'cannot be a library entry'):
            dev_entry.entry_files(image, {'bootloader.dev': b'x'}, dev_entry.KIND_OPEN_XY)
        (self.build() / 'candidate' / 'notes.txt').write_text('?')
        with self.assertRaisesRegex(dev_entry.Refused, 'files xyf dev does not know: notes.txt'):
            dev_entry.read_build(self.build())
        with self.assertRaisesRegex(dev_entry.Refused, 'holds no candidate/os.ldr or os.ldr'):
            dev_entry.read_build(self.tmp)


class DevTest(Synthetic, unittest.TestCase):
    def dev(self, folder, connect=None, menu=lambda log, last=True: False, **kw):
        lines = []
        args = dev_args(**{'sdk': self.sdk, 'stock_os': self.stock_path, **kw})
        code = xyf.dev_build(args, folder, lines.append, connect or (lambda *a, **k: self.fail('connected')), menu)
        return code, lines

    def test_a_refusal_before_the_device(self):
        self.assertEqual(
            self.dev(self.build('broken', image=b'\0' * 64)),
            (2, ['xyf dev: refused: the os.ldr is not an OS image (Invalid header/checksum at 0x0)']),
        )

    def test_persist_refuses_mixed_sdk_inputs_before_connecting(self):
        for problem in ('image', 'catalog', 'extra', 'missing', 'empty', 'manifest', 'receipt', 'stale', 'unfinished'):
            with self.subTest(problem=problem):
                build = self.build(problem)
                candidate = build / 'candidate'
                content = candidate / 'content'
                record = build / 'verification.json'
                if problem == 'image':
                    (candidate / 'os.ldr').write_bytes(self.stock)  # valid, but not this build
                elif problem == 'catalog':
                    (content / 'op1_factory.json').write_bytes(b'{}')
                elif problem == 'extra':
                    (content / 'extra.svg').write_bytes(b'extra')
                elif problem == 'missing':
                    (content / 'display/mine.svg').unlink()
                elif problem == 'empty':
                    shutil.rmtree(content)
                elif problem == 'manifest':
                    (build / 'manifest.json').unlink()
                elif problem == 'receipt':
                    record.unlink()
                elif problem == 'stale':
                    record.write_text(
                        json.dumps({**json.loads(record.read_bytes()), 'fresh_source_rebuild_matches': False})
                    )
                else:
                    record.write_text('{')
                for path in (build, candidate):
                    code, lines = self.dev(path, persist=True)
                    self.assertEqual(code, 2)
                    self.assertIn('Open-XY', lines[0])

    def test_persist_accepts_standalone_inputs_and_complete_sdk_builds(self):
        build = self.build()
        standalone = self.build('standalone', done=False) / 'candidate'
        reached = mock.Mock(side_effect=xyf.Incompatible('connection reached'))
        for path in (build, build / 'candidate', standalone, standalone / 'os.ldr'):
            with self.subTest(path=path):
                self.assertEqual(self.dev(path, reached, persist=True)[1], ['xyf dev: connection reached'])
        self.assertEqual(reached.call_count, 4)

    def test_persist_refuses_sdk_candidate_before_either_record_is_written(self):
        build = self.build(done=False)
        (build / 'analysis').mkdir()
        code, lines = self.dev(build / 'candidate', persist=True)
        self.assertEqual(code, 2)
        self.assertIn('incomplete Open-XY build', lines[0])

    @staticmethod
    def link_folder(alias, target):
        if os.name == 'nt':
            import _winapi

            _winapi.CreateJunction(str(target), str(alias))
        else:
            alias.symlink_to(target, target_is_directory=True)

    def test_candidate_alias_still_checks_the_sdk_records(self):
        build = self.build()
        alias = self.tmp / 'latest'
        self.link_folder(alias, build / 'candidate')
        self.assertEqual(dev_entry.read_build(alias, persist=True)[0], self.image)
        root_alias = self.tmp / 'current'
        self.link_folder(root_alias, build)
        self.assertEqual(dev_entry.read_build(root_alias, persist=True)[0], self.image)
        (build / 'candidate/content/op1_factory.json').write_bytes(b'{}')
        code, lines = self.dev(alias, persist=True)
        self.assertEqual(code, 2)
        self.assertIn('manifest does not match', lines[0])

    def test_chained_alias_cannot_hide_a_builds_modified_catalog(self):
        candidate = self.build() / 'candidate'
        partial = candidate.rename(self.tmp / 'partial')
        alias = self.tmp / 'latest'
        self.link_folder(candidate, partial)
        self.link_folder(alias, candidate)
        (partial / 'content/op1_factory.json').write_bytes(b'{}')
        code, lines = self.dev(alias, persist=True)
        self.assertEqual(code, 2)
        self.assertIn('chained directory links', lines[0])
        self.assertEqual(dev_entry.read_build(alias)[1]['op1_factory.json'], b'{}')
        self.assertEqual(dev_entry.read_build(alias / 'os.ldr', persist=True), (self.image, {}))

    def test_candidate_link_to_plain_folder_keeps_the_supplied_build_checks(self):
        build = self.build()
        candidate = build / 'candidate'
        partial = candidate.rename(self.tmp / 'partial')
        self.link_folder(candidate, partial)
        (partial / 'content/op1_factory.json').write_bytes(b'{}')
        for path in (build, candidate):
            code, lines = self.dev(path, persist=True)
            self.assertEqual(code, 2)
            self.assertIn('manifest does not match', lines[0])

    def test_candidate_link_between_builds_checks_both_record_sets(self):
        build = self.build()
        other = self.build('other', content={'op1_factory.json': b'{}', 'display/mine.svg': b'<svg/>'})
        candidate = build / 'candidate'
        original = candidate.rename(self.tmp / 'original')
        self.link_folder(candidate, other / 'candidate')
        for catalog in (b'{}', (original / 'content/op1_factory.json').read_bytes()):
            # First only the destination's records match. Then only the source's records match.
            (other / 'candidate/content/op1_factory.json').write_bytes(catalog)
            for path in (build, candidate):
                code, lines = self.dev(path, persist=True)
                self.assertEqual(code, 2)
                self.assertIn('manifest does not match', lines[0])

    def test_persist_refuses_ambiguous_targets_before_startup_or_any_write(self):
        build = self.build()
        for ports, alone in ((['COM1', 'COM2'], True), (['COM1'], False), (['COM2'], True), ([], True)):
            dev = mock.Mock()
            with (
                self.subTest(ports=ports, alone=alone),
                mock.patch.object(device_client, 'SIM', None),
                mock.patch.object(device_client, 'device_ports', return_value=ports),
                mock.patch('xy_forever.dev_persist.single_usb_unit', return_value=alone),
                mock.patch.object(device_jobs, 'ready') as ready,
            ):
                connect = mock.Mock(return_value=(dev, 'COM1', HELLO % '1.48'))
                code, lines = self.dev(build, connect, persist=True)
                self.assertEqual(code, 2)
                self.assertIn('connect only', lines[0])
                ready.assert_not_called()
                dev.call.assert_not_called()
                dev.t.close.assert_called_once_with()

    def test_sim_persist_never_looks_for_physical_targets(self):
        from xy_forever import dev_persist

        with mock.patch.object(device_client, 'SIM', '127.0.0.1:1,2'):
            dev_persist.check_target('sim:127.0.0.1:1,2')  # no_device refuses either enumeration

    def test_persist_does_not_restart_an_os_beside_a_silent_menu(self):
        def connect(timeout, log, waiting):
            self.assertFalse(waiting())
            raise SystemExit('no reply')

        menu = mock.Mock()
        with (
            mock.patch.object(device_client, 'SIM', None),
            mock.patch.object(device_client, 'device_ports', return_value=['COM1']),
        ):
            self.assertEqual(self.dev(self.build(), connect, menu, persist=True)[0], 1)
        menu.assert_not_called()

    def test_persist_does_not_restart_two_units_without_serial_ports(self):
        def connect(timeout, log, waiting):
            self.assertFalse(waiting())
            raise SystemExit('no reply')

        menu = mock.Mock()
        with (
            mock.patch.object(device_client, 'SIM', None),
            mock.patch.object(device_client, 'device_ports', return_value=[]),
            mock.patch('xy_forever.dev_persist.single_usb_unit', return_value=False) as census,
        ):
            self.assertEqual(self.dev(self.build(), connect, menu, persist=True)[0], 1)
        census.assert_called_once()
        menu.assert_not_called()

    def test_mac_counts_physical_devices_behind_a_hub_regardless_of_midi_name(self):
        from xy_forever import dev_persist

        units = [dict(idVendor=0x2367, idProduct=0x0021), dict(idVendor=0x2367, idProduct=0x1234)]
        registry = [{'IORegistryEntryChildren': [{'IORegistryEntryChildren': units}]}]
        self.assertEqual(dev_persist.mac_units(plistlib.dumps(registry)), 1)
        units.append(dict(idVendor=0x2367, idProduct=0x8021, name='Custom name'))
        self.assertEqual(dev_persist.mac_units(plistlib.dumps(registry)), 2)
        # ioreg -a puts one dict at the root (the IOUSB plane), as on a real Mac
        self.assertEqual(dev_persist.mac_units(plistlib.dumps(registry[0])), 2)

    def test_windows_counts_devices_not_interfaces(self):
        from xy_forever import dev_persist

        menu = [r'USB\VID_2367&PID_0021\fake', r'USB\VID_2367&PID_0021&MI_00\fake', r'USB\VID_2367&PID_1234\fake']
        self.assertEqual(dev_persist.windows_units(menu), 1)
        self.assertEqual(dev_persist.windows_units([*menu, r'usb\vid_2367&pid_8021\other']), 2)

    def test_any_image_reaches_the_connection(self):
        def connect(timeout, log, waiting):
            waiting()
            raise xyf.Incompatible('the OP-XY speaks XY Forever protocol 1.21; ...')

        user = 'xyf dev: not an Open-XY build on 1.2.1 as far as xyf can tell: it ' + dev_entry.AS_GIVEN
        bare = self.tmp / 'os.ldr'
        bare.write_bytes(self.stock)
        for build, stock_os, said in ((self.build(), self.stock_path, []), (bare, self.tmp / 'none', [user])):
            with self.subTest(build=build.name):
                code, lines = self.dev(build, connect, stock_os=stock_os)  # can't tell, without content: still pushed
                self.assertEqual(
                    (code, lines),
                    (
                        2,
                        [
                            *said,
                            'xyf dev: ' + device_jobs.POWER,
                            'xyf dev: the OP-XY speaks XY Forever protocol 1.21; ...',
                        ],
                    ),
                )

    def test_the_os_asked_to_restart_into_the_menu(self):
        """An OP-XY MIDI port: its OS asked to restart (dev and menu), never the power line."""

        def connect(timeout, log, waiting):
            waiting()
            raise xyf.Incompatible('...')

        asked = []
        menu = lambda log, last: asked.append(1) or True
        self.assertEqual(self.dev(self.build(), connect, menu)[1], ['xyf dev: ' + midi_menu.SENT, 'xyf dev: ...'])
        lines = []
        args = SimpleNamespace(wait=1.0, verbose=False)
        self.assertEqual(xyf.menu(args, lines.append, connect, menu), 2)
        self.assertEqual((lines, len(asked)), (['xyf menu: ' + midi_menu.SENT, 'xyf menu: ...'], 2))

    def test_windows_restart_then_persist(self):
        """The installed command's menu handoff, protocol gate and save use one synthetic build and fake device."""
        from test_dev_persist import Memory
        from test_midi_menu import GREET_ANSWER

        from xy_forever import dev_persist, package_store

        dev = Memory()
        dev.t = mock.Mock()
        dev.list_dir = lambda folder: (0, [])
        rt = mock.Mock(API_WINDOWS_MM=4, RtMidiError=RuntimeError)
        inp, out = rt.MidiIn.return_value, rt.MidiOut.return_value
        inp.get_ports.return_value = out.get_ports.return_value = ['OP-XY 1']
        inp.get_message.return_value = (list(GREET_ANSWER), 0)

        def connect(timeout, log, waiting):
            self.assertFalse(waiting())  # sent: xyf now follows the OS's MIDI port until the menu answers
            self.assertEqual(out.send_message.call_args_list, [mock.call(list(msg)) for msg in midi_menu.MESSAGES])
            inp.close_port.assert_called_once_with()
            self.assertEqual(out.close_port.call_count, 2)  # the request's port and the look for the OS's port
            return dev, 'sim', HELLO % '1.48'

        build, lines = self.build(), []
        args = xyf.parser().parse_args(
            ['dev', '--persist', str(build), '--stock-os', str(self.stock_path), '--sdk', str(self.sdk)]
        )
        with (
            mock.patch.object(midi_menu.sys, 'platform', 'win32'),
            mock.patch.object(midi_menu, '_windows_backend', return_value=rt),
            mock.patch.object(device_client, 'connect', connect),
            mock.patch.object(device_client, 'SIM', None),
            mock.patch.object(device_client, 'device_ports', side_effect=[[], ['sim']]),
            mock.patch('xy_forever.dev_persist.single_usb_unit', side_effect=[True, True]) as census,
            mock.patch.object(package_store, 'Session', return_value=dev),
            mock.patch.object(device_jobs, 'ready'),
            mock.patch.object(xyf, 'remember_dev') as remembered,
        ):
            self.assertEqual(xyf.dev(args, lines.append), 0, lines)
        self.assertEqual(census.call_count, 2)
        self.assertEqual(lines[0], 'xyf dev: ' + midi_menu.SENT)
        self.assertEqual(dev_persist.default(dev), dev_persist.BUILDS[0])
        self.assertEqual(dev.data['/yaffs2/content/display/mine.svg'], b'<svg/>')
        self.assertEqual(dev.calls[-2:], [P.CONTINUE, P.ids.MENU_CONVERGE])  # then it follows the saved plan
        dev.t.close.assert_called_once_with()
        remembered.assert_called_once_with(build, [])

    def test_the_midi_port_or_its_answer_comes_late(self):
        """Right after xyf dev the OS's MIDI port is not up (then does not answer the greet yet): looked for
        again within --wait, no sleeps; the menu's own port coming first ends it too."""
        for tries, port in ((4, 'late'), (1, 'menu')):
            asked, lines = [], []

            def menu(log, last):
                asked.append(last)
                return len(asked) >= tries

            def connect(timeout, log, waiting):
                for _ in range(5):
                    if waiting():
                        break
                if port == 'menu':
                    return SimpleNamespace(t=SimpleNamespace(close=lambda: None)), '/dev/cu.usbmodem1', 'hello'
                raise xyf.Incompatible('...')

            args = SimpleNamespace(wait=600.0, verbose=False)
            with mock.patch.object(device_jobs, 'ready'):
                self.assertEqual(xyf.menu(args, lines.append, connect, menu), 0 if port == 'menu' else 2)
            self.assertEqual(asked, [False] * (tries - 1) + [False])
            self.assertEqual(lines[0], 'xyf menu: ' + (device_jobs.POWER if tries > 1 else midi_menu.SENT))


class RestartOutcomeTest(unittest.TestCase):
    """After the restart request xyf follows the OS's MIDI port (the menu has none): the OS back, an OS that never
    restarts, or nothing at all gives up at once with the power line; the menu answering ends it as before. A device
    clock stands in for time: each look moves it 0.5 s (the device: the port went 1.3 s after the request)."""

    WAITING = 'xyf menu: waiting for the XY Forever menu'
    LOOKING = "xyf menu: looking for the OP-XY's OS on USB MIDI"

    def run_menu(self, ports, menu_after=None, answers_at=0):
        """ports: the OS's port on each look (the last one repeats); the menu answers at look menu_after. The request
        is answered from look answers_at on. Returns (exit code, lines, the requests' last flags)."""
        clock, looks, asked, lines = [1000.0], [], [], []
        self.said = {}  # line: the device clock when it was said (seconds from the start)

        def out(line):
            lines.append(line)
            self.said.setdefault(line, clock[0] - 1000.0)

        def os_port():
            return ports[min(len(looks), len(ports) - 1)]

        def request(log, last):
            asked.append(last)
            return len(looks) >= answers_at or last

        def connect(timeout, log, waiting):
            while clock[0] < 1000.0 + timeout:
                if menu_after is not None and len(looks) >= menu_after:
                    return SimpleNamespace(t=SimpleNamespace(close=lambda: None)), '/dev/cu.usbmodem1', 'hello'
                if waiting():
                    break
                looks.append(1)
                clock[0] += 0.5
            raise SystemExit('no menu')

        args = SimpleNamespace(wait=600.0, verbose=False)
        with mock.patch.object(xyf.time, 'monotonic', lambda: clock[0]), mock.patch.object(device_jobs, 'ready'):
            code = xyf.menu(args, out, connect, request, os_port)
        return code, lines, asked, clock[0] - 1000.0

    def test_the_os_back_instead_of_the_menu_gives_up_at_once(self):
        code, lines, _, took = self.run_menu([True, True, False, False, True])
        self.assertEqual(code, 1)
        self.assertEqual(
            lines,
            [
                'xyf menu: ' + midi_menu.SENT,
                self.WAITING,
                'xyf menu: the OP-XY restarted into its OS, not the XY Forever menu; ' + device_jobs.POWER,
            ],
        )
        self.assertLess(took, 5)

    def test_an_os_that_never_restarts_or_a_menu_that_never_comes(self):
        code, lines, _, took = self.run_menu([True])
        self.assertEqual(
            (code, lines[-1]), (1, 'xyf menu: the OS did not restart within 10 s of the request; ' + device_jobs.POWER)
        )
        self.assertLess(took, xyf.GONE_S + 1)
        code, lines, _, took = self.run_menu([True, False])
        self.assertEqual(
            (code, lines[-1]),
            (1, 'xyf menu: the XY Forever menu did not answer within 60 s of the restart; ' + device_jobs.POWER),
        )
        self.assertLess(took, xyf.MENU_S + 1)

    def test_the_menu_answering_ends_it(self):
        code, lines, asked, _ = self.run_menu([True, True, False], menu_after=6)
        self.assertEqual(
            (code, lines),
            (0, ['xyf menu: ' + midi_menu.SENT, self.WAITING, 'xyf menu: the XY Forever menu answers']),
        )
        self.assertEqual(asked, [False])

    def test_an_os_port_that_comes_late_gets_no_power_line(self):
        """Right after an OS boot its MIDI port is not up yet (4.5 s into the start on the device): one line saying what
        xyf looks for, never the power line, then the restart as usual."""
        code, lines, asked, _ = self.run_menu([False] * 9 + [True, True, False], menu_after=14)
        self.assertEqual(
            (code, lines),
            (0, [self.LOOKING, 'xyf menu: ' + midi_menu.SENT, self.WAITING, 'xyf menu: the XY Forever menu answers']),
        )
        self.assertEqual(asked, [False])  # no request while there is no port

    def test_an_os_that_never_answers_the_greet_gets_the_reboot_alone_then_gives_up(self):
        """Not --wait (600 s) of greets: the reboot goes alone once the port was there GREET_PATIENCE_S."""
        code, lines, asked, took = self.run_menu([True] * 46 + [False, False, True], answers_at=10**6)
        self.assertEqual(asked, [False] * 40 + [True])
        self.assertEqual(
            lines,
            [
                self.LOOKING,
                'xyf menu: ' + midi_menu.SENT,
                self.WAITING,
                'xyf menu: the OP-XY restarted into its OS, not the XY Forever menu; ' + device_jobs.POWER,
            ],
        )
        self.assertLess(took, xyf.GREET_PATIENCE_S + 5)

    def test_a_boot_that_closes_usb_under_the_first_check_is_followed(self):
        """xyf menu sent as a boot (m4) closes USB to start its OS: the menu is reached again from there, not
        "connection lost"; a connection that closes twice, or a menu that does not answer, still ends with that line. A
        command's own work, once begun, is never run again."""

        def run(*checks):
            lines, connects = [], []

            def connect(timeout, log=None, waiting=None):
                connects.append(1)
                return mock.Mock(), 'port', 'hello'

            args = SimpleNamespace(wait=5.0, verbose=False)
            with mock.patch.object(device_jobs, 'ready', side_effect=list(checks)):
                return xyf.menu(args, lines.append, connect=connect), len(connects), lines

        self.assertEqual(run(ConnectionResetError('reset'), None), (0, 2, ['xyf menu: the XY Forever menu answers']))
        for checks, connects in (([OSError('gone')] * 2, 2), ([TimeoutError('no reply')], 1)):
            code, connected, lines = run(*checks)
            self.assertEqual((code, connected), (1, connects))
            self.assertIn('connection lost', lines[-1])
        begun, lines = [], []

        def work(dev, detail):
            begun.append(1)
            raise ConnectionResetError('reset')

        args = SimpleNamespace(wait=5.0, verbose=False)
        with mock.patch.object(device_jobs, 'ready'):
            code = xyf.session('xyf add', args, work, lines.append, lambda *a, **k: (mock.Mock(), 'port', 'hello'))
        self.assertEqual((code, len(begun)), (1, 1))
        self.assertIn('connection lost', lines[-1])

    def test_no_os_port_waits_for_the_power_cycle_as_before(self):
        """No OP-XY MIDI port (the OP-XY off, or an OS without one): the power line once PORT_S passed, then --wait."""
        code, lines, asked, _ = self.run_menu([False], answers_at=10**6)
        self.assertEqual(code, 1)
        self.assertEqual(lines[:2], [self.LOOKING, 'xyf menu: ' + device_jobs.POWER])
        self.assertEqual(self.said['xyf menu: ' + device_jobs.POWER], xyf.PORT_S)
        self.assertEqual(asked, [])

    def test_each_line_leaves_at_once_into_a_pipe(self):
        """An agent reads xyf through a pipe: a block buffer kept every line until the exit (minutes of silence while packs were taken over)."""
        import io

        stdout, stderr = io.TextIOWrapper(io.BytesIO()), io.TextIOWrapper(io.BytesIO())
        with mock.patch.object(xyf.sys, 'stdout', stdout), mock.patch.object(xyf.sys, 'stderr', stderr):
            with self.assertRaises(SystemExit):
                xyf.main(['--version'])
        self.assertTrue(stdout.line_buffering and stderr.line_buffering)

    def test_version_from_a_checkout_names_the_floor(self):
        import xyf_dist

        self.assertEqual(xyf.version(), xyf_dist.floor() + ' (checkout)')  # this checkout's editable install
        with mock.patch('importlib.metadata.distribution', side_effect=ImportError):
            self.assertEqual(xyf.version(), '?')


class WatchTest(Synthetic, unittest.TestCase):
    def test_persist_watch_refuses_stale_marker_and_uses_completed_rebuild(self):
        build = self.build()
        lines = []
        image = build / 'candidate/os.ldr'

        def replace_image():
            image.write_bytes(self.stock)
            os.utime(image, ns=(1 << 62, 1 << 62))  # distinct even on a coarse filesystem clock

        steps = [replace_image, lambda: self.build(content={'op1_factory.json': b'{"catalog": 2}'})]

        def sleep(seconds):
            if not steps:
                raise KeyboardInterrupt
            steps.pop(0)()

        args = dev_args(folder=build, persist=True, watch=True, stock_os=self.stock_path, sdk=self.sdk)
        with mock.patch.object(device_client, 'connect', side_effect=xyf.Incompatible('connection reached')) as connect:
            self.assertEqual(xyf.watch(args, lines.append, sleep), xyf.STOPPED)
        self.assertEqual(
            lines[0],
            f'xyf dev: watching {build}; when builds arrive, the newest becomes the startup firmware (Ctrl-C stops)',
        )
        self.assertTrue(any('verification does not match' in line for line in lines), lines)
        connect.assert_called_once()

    def test_new_and_rebuilt_builds_only(self):
        old = self.build('mine-001')
        root, ran, lines = old.parent, [], []

        def finish_two():
            self.build('mine-003')
            os.utime(old / 'verification.json', ns=(1 << 62, 1 << 62))  # rebuilt in place, newest of the two

        steps = [
            lambda: self.build('mine-002', done=False),  # not finished yet
            lambda: (root / 'mine-002' / 'verification.json').write_text('{}'),
            lambda: None,  # nothing new: nothing runs
            finish_two,
        ]

        def sleep(seconds):
            self.assertEqual(seconds, xyf.POLL_S)
            if not steps:
                raise KeyboardInterrupt
            steps.pop(0)()

        def run(args, build, out):
            ran.append(build.name)
            return 0

        self.assertEqual(xyf.watch(dev_args(folder=root, watch=True), lines.append, sleep, run), xyf.STOPPED)
        self.assertEqual(ran, ['mine-002', 'mine-001'])
        self.assertEqual(
            lines,
            [
                'xyf dev: watching %s; when builds arrive, the newest boots once (Ctrl-C stops)' % root,
                'xyf dev: new build %s' % (root / 'mine-002'),
                'xyf dev: new build %s' % old,
                'xyf dev: stopped',
            ],
        )

    def test_a_stop_inside_a_run_ends_the_watch(self):
        root = self.tmp / 'builds'
        root.mkdir()
        sleeps = [lambda: self.build('k')]
        code = xyf.watch(
            dev_args(folder=root),
            lambda line: None,
            lambda s: sleeps.pop(0)() if sleeps else self.fail('watched on after a stop'),
            lambda args, build, out: xyf.STOPPED,
        )
        self.assertEqual(code, xyf.STOPPED)


class StockOsTest(Synthetic, unittest.TestCase):
    def test_the_checked_copy(self):
        manifest = package_records.document(
            dict(
                type='firmware',
                name='OP-XY 1.2.1',
                kind='official',
                bytes=len(self.stock),
                crc32='00000000',
                sha256=dev_entry.STOCK_SHA256,
            )
        )
        lib = '/yaffs2/xy-forever/firmware/'
        dev = FakeDevice(
            {
                lib + 'opxy-121/manifest.json': manifest,
                lib + 'opxy-121/os.ldr': self.stock,
                lib + 'open-xy/manifest.json': b'{}',
                lib + 'open-xy/os.ldr': b'other',
            }
        )
        target, lines = self.tmp / 'out' / 'os.ldr', []
        args = SimpleNamespace(out=target, wait=1.0, verbose=False)
        with mock.patch.object(device_jobs, 'ready'):
            self.assertEqual(xyf.stock_os(args, lines.append, lambda *a, **k: (dev, 'sim', HELLO % '1.30')), 0)
        self.assertEqual(target.read_bytes(), self.stock)
        self.assertEqual(len(lines), 1)
        self.assertTrue(
            lines[0].startswith(
                'xyf stock-os: %s (%d bytes, SHA-256 checked, from library entry opxy-121) in '
                % (target, len(self.stock))
            ),
            lines[0],
        )
        lines.clear()
        self.assertEqual(xyf.stock_os(args, lines.append, lambda *a, **k: self.fail('connected')), 0)
        self.assertEqual(lines, ['xyf stock-os: %s is stock OS 1.2.1 already' % target])
        dev.files[lib + 'opxy-121/os.ldr'] = self.stock[:200] + b'?' + self.stock[201:]  # read back wrong
        lines.clear()
        args.out = self.tmp / 'again.ldr'
        with mock.patch.object(device_jobs, 'ready'):
            self.assertEqual(xyf.stock_os(args, lines.append, lambda *a, **k: (dev, 'sim', HELLO % '1.30')), 1)
        self.assertFalse(args.out.exists())

    def test_where_open_xy_keeps_it(self):
        with mock.patch.object(xyf.sys, 'platform', 'darwin'):
            self.assertEqual(
                xyf.default_stock(), Path.home() / 'Library/Application Support/OPXY-SDK/private/stock-1.2.1/os.ldr'
            )
        with mock.patch.object(xyf.sys, 'platform', 'win32'), mock.patch.dict(os.environ, LOCALAPPDATA='C:/L'):
            self.assertEqual(xyf.default_stock(), Path('C:/L/OPXY-SDK/private/stock-1.2.1/os.ldr'))


class WindowsPortTest(unittest.TestCase):
    def test_waiting_for_a_simulator_never_restarts_a_device(self):
        with (
            mock.patch.object(device_client, 'SIM', '127.0.0.1:7341,7342'),
            mock.patch.object(midi_menu, '_windows_backend') as windows,
            mock.patch.object(midi_menu, 'shared_midi') as mac,
        ):
            self.assertFalse(xyf.midi_request(self.fail))
            self.assertFalse(midi_menu.request(self.fail))
            windows.assert_not_called()
            mac.assert_not_called()

    def test_reads_and_writes_through_pyserial(self):
        import serial

        class Port:
            def __init__(self):
                self.timeout, self.waits, self.data, self.sent = None, [], b'XF', []

            def read(self, n):
                self.waits.append(self.timeout)
                out, self.data = self.data[:n], self.data[n:]
                return out

            def write(self, data):
                if data == b'stall':
                    raise serial.SerialTimeoutException('stalled')
                self.sent.append(data)

            def close(self):
                self.sent.append('closed')

        with self.assertRaisesRegex(BaseException, 'tests may not open a real device: COM3'):
            transport.WindowsSerialPort('COM3', opener=lambda *a, **k: Port())
        port = object.__new__(transport.WindowsSerialPort)
        port.port = Port()
        self.assertEqual(port.read(0.2), b'XF')  # the first byte waited for, the rest taken at once
        self.assertEqual(port.port.waits, [0.2, 0])
        self.assertEqual(port.read(0.1), b'')
        port.write(b'hello')
        with self.assertRaises(TimeoutError):
            port.write(b'stall')
        inner = port.port
        port.close()
        port.close()
        self.assertEqual(inner.sent, [b'hello', 'closed'])


class FakeDevice:
    """file.list and ranged reads over {device path: bytes}; folders are the paths' prefixes."""

    def __init__(self, files):
        self.files = files
        self.t = mock.Mock()

    def list_dir(self, folder):
        entries = {}
        for path, data in self.files.items():
            if path.startswith(folder + '/'):
                name, _, rest = path[len(folder) + 1 :].partition('/')
                entries[name] = (1, 0, name.encode()) if rest else (0, len(data), name.encode())
        return (0, list(entries.values())) if entries else (P.ids.S_NOT_FOUND, [])

    def read_all(self, path, limit):
        if path not in self.files:
            return P.ids.S_NOT_FOUND, b''
        data = self.files[path]
        return (0, data) if len(data) <= limit else (P.STATUS_NAMES.index('too_large'), data[:limit])


class SettingsTest(unittest.TestCase):
    def test_a_value_is_a_word_or_a_label_never_its_number(self):
        """The screen saver's words are numbers: "3" is no value of it (by position it would be 10 min), refused before
        connecting, as any other value it does not take."""
        for value in ('3', '4', '0', '15'):
            with self.subTest(value=value):
                lines = []
                args = SimpleNamespace(change=['set', 'saver', value], yes=False)
                self.assertEqual(xyf.settings(args, lines.append, connect=lambda *a, **k: self.fail('connected')), 2)
                self.assertEqual(lines, ['xyf settings: refused: saver takes 1, 2, 5, 10, off'])
        saver = xyf_settings.setting('saver')
        self.assertEqual([xyf_settings.value_index(saver, v) for v in ('1', '10', 'off', '5 min')], [0, 3, 4, 2])


class SessionTest(unittest.TestCase):
    def test_serial_off_declined_or_unsupported_is_one_line(self):
        """No traceback when a request is refused for the whole connection: the reason (with how to get serial back, or
        to be asked again), exit 2."""
        for error in (
            host_trust.SerialOff(host_trust.SERIAL_OFF),
            host_trust.NotAllowed(host_trust.NOT_ALLOWED),
            device_client.Unsupported('the device (XY Forever 0.4.0) does not answer settings.get (0x5a); update'),
        ):
            with self.subTest(error=type(error).__name__), mock.patch.object(device_jobs, 'ready'):
                lines = []

                def work(dev, detail):
                    raise error

                def connect(*_, **__):
                    return FakeDevice({}), 'port', 'hello'

                args = SimpleNamespace(wait=1.0, verbose=False)
                self.assertEqual(xyf.session('xyf settings', args, work, lines.append, connect), 2)
                self.assertEqual(lines, ['xyf settings: %s' % error])


class PreflightTest(unittest.TestCase):
    def test_a_new_xyf_dev_is_refused_when_the_library_is_full(self):
        """As xyf add: no new entry past LIBRARY_MAX (the menu's library scan would drop another one); xyf-dev already
        there is replaced, so it still goes."""

        class Dev(FakeDevice):
            def read_file(self, path, *_):
                return (0, self.files[path]) if path in self.files else (P.ids.S_NOT_FOUND, b'')

        folder = dev_entry.package_store.LIBRARY + '/%s/manifest.json'
        files = {folder % ('user-%02d' % n): b'{}' for n in range(dev_entry.LIBRARY_MAX - 1)}
        self.assertIs(dev_entry.preflight(Dev(files), kind=dev_entry.KIND_CUSTOM), False)
        files[folder % 'user-last'] = b'{}'
        with self.assertRaisesRegex(
            dev_entry.Refused, '^your OP-XY has %d firmwares, as many as it holds' % dev_entry.LIBRARY_MAX
        ):
            dev_entry.preflight(Dev(files), kind=dev_entry.KIND_CUSTOM)
        del files[folder % 'user-last']
        files[folder % dev_entry.ENTRY] = b'{}'
        self.assertIs(dev_entry.preflight(Dev(files), kind=dev_entry.KIND_CUSTOM), False)


class NameTest(Synthetic, unittest.TestCase):
    """xyf dev --name: the name the pushed build has in the menu."""

    FOLDER = dev_entry.package_store.LIBRARY + '/%s/manifest.json'

    def run_dev(self, library=(), **kw):
        """xyf dev of a build against a library of {id: name}: (exit code, lines, the names of the entries pushed)."""
        files = {
            self.FOLDER % entry: xyf_entry.firmware_document(name, '', 'custom', b'x')
            for entry, name in dict(library).items()
        }
        dev, lines, pushed = FakeDevice(files), [], []

        def run(_, entry, *a, **k):
            pushed.append(package_records.parse(entry[package_records.NATIVE])['name'])
            return 0

        def persist(*a):
            pushed.append(a[-1])
            return 0

        with (
            mock.patch.object(device_jobs, 'ready'),
            mock.patch.object(xyf, 'os_log_names', return_value=[]),
            mock.patch.object(xyf, 'remember_dev'),
            mock.patch.object(dev_entry, 'preflight', return_value=False),
            mock.patch.object(dev_entry, 'run', run),
            mock.patch('xy_forever.dev_persist.run', persist),
            mock.patch('xy_forever.dev_persist.check_target'),
        ):
            args = dev_args(sdk=self.sdk, stock_os=self.stock_path, **kw)
            connect = lambda *a, **k: (dev, 'COM1', HELLO % '1.48')
            code = xyf.dev_build(args, self.build(), lines.append, connect)
        return code, lines, pushed

    def test_the_name_reaches_the_entry(self):
        for slot, usual in ((None, dev_entry.NAME), ('xyf-keep-b', 'Development B')):
            for given, expected in ((None, usual), ('With Morph32', 'With Morph32')):
                with self.subTest(slot=slot, name=given):
                    files = dev_entry.entry_files(self.image, {}, dev_entry.KIND_OPEN_XY, slot=slot, name=given)
                    fields = package_records.parse(files[package_records.NATIVE])
                    self.assertEqual(fields['name'], expected)
                    # The name alone: no Open-XY that xyf add would update in place (that would be a second one)
                    entry = (slot or dev_entry.ENTRY, fields)
                    self.assertIsNone(open_xy_zip.find_open_xy(mock.Mock(), [entry]))
        self.assertEqual(self.run_dev()[2], [dev_entry.NAME])
        self.assertEqual(self.run_dev(name='With Morph32')[2], ['With Morph32'])
        self.assertEqual(self.run_dev(name='With Morph32', persist=True)[2], ['With Morph32'])

    def test_a_name_another_firmware_has(self):
        for persist in (False, True):
            with self.subTest(persist=persist):
                code, lines, pushed = self.run_dev({'user-mine': 'with morph32'}, name='With Morph32', persist=persist)
                self.assertEqual((code, pushed), (2, []))
                self.assertIn('has a firmware named with morph32 already', lines[-1])
                own = dict.fromkeys(('xyf-dev', 'xyf-keep-a', 'xyf-keep-b'), 'With Morph32')
                self.assertEqual(self.run_dev(own, name='With Morph32', persist=persist)[0], 0)

    def test_a_bad_name_before_connecting(self):
        for name, why in (
            ('', 'Give the firmware a name.'),
            ('x' * 48, 'A name has at most 47 characters.'),
            ('a=b', 'A name holds plain letters'),
            ('Development A', 'kept for xyf dev --persist'),
        ):
            for watch in (False, True):
                with self.subTest(name=name, watch=watch):
                    lines = []
                    args = dev_args(name=name, watch=watch, folder=self.tmp)
                    self.assertEqual(xyf.dev(args, lines.append), 2)
                    self.assertEqual(len(lines), 1, lines)
                    self.assertIn('xyf dev: refused: ', lines[0])
                    self.assertIn(why, lines[0])


def os_log(name, lines):
    return '/yaffs2/logs/' + name, ''.join(
        '%9d.000.000: I main[%d]: %s\n' % (n, n, line) for n, line in enumerate(lines)
    )


class LogsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        patcher = mock.patch.object(xyf, 'state_root', lambda: self.tmp / 'state')
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_only_new_files_are_copied_and_report_text_is_shown(self):
        files = {
            '/yaffs2/logs/log_2026-11-25_19.11.45_0.txt': b'I main[1]: start\n',
            '/yaffs2/logs/old/trace.bin': b'\x00\x01\x02',
            '/yaffs2/xy-forever/log/notes.txt': b'assert failed\nat engine.cpp:42\n',
            '/yaffs2/xy-forever/log/prod-b.bin': b'\xff' * 10,
        }
        dev = FakeDevice(files)
        out, lines = self.tmp / 'xyf-logs', []
        new, read = xyf.copy_new(dev, out, lines.append)
        self.assertEqual((len(new), len(read)), (4, 4))
        self.assertEqual((out / 'xy-forever/log/prod-b.bin').read_bytes(), b'\xff' * 10)
        self.assertIn('/yaffs2/xy-forever/log/notes.txt (31 bytes): %s' % (out / 'xy-forever/log/notes.txt'), lines)
        self.assertIn('  at engine.cpp:42', lines)
        self.assertNotIn('  I main[1]: start', lines)  # the OS's logs: only the newest's tail, by newest_os_log
        self.assertEqual(lines[-1], 'xyf logs: copied 4 new of 4 files on the OP-XY')
        lines.clear()
        files['/yaffs2/xy-forever/log/prod-b.bin'] = b'\xee' * (xyf.LOG_LIMIT + 5)  # the next boot's report
        new, read = xyf.copy_new(dev, out, lines.append)
        self.assertEqual((new, len(read)), (['/yaffs2/xy-forever/log/prod-b.bin'], 4))  # every file read is offered
        self.assertEqual(
            lines,
            [
                '/yaffs2/xy-forever/log/prod-b.bin (%d bytes, the first %d): %s'
                % (xyf.LOG_LIMIT + 5, xyf.LOG_LIMIT, out / 'xy-forever/log/prod-b.bin'),
                'xyf logs: copied 1 new of 4 files on the OP-XY',
            ],
        )

    def test_the_menu_log_tail_then_what_ram_holds(self):
        """The file's last lines, then this boot's lines past what it holds, from diag.menu_log (as the device
        sends them: a reply ends mid-line, and older lines may have left RAM)."""
        ram = '1.000 start: XY Forever | v0.1.0\n2.500 screen: | Content switch FAILED.\n3.000 job | 4 | done\n'

        class Live(FakeDevice):
            def menu_log(self, start):
                at = max(start, 6)  # bytes 0..5 dropped from RAM
                return 0, 3, at, len(ram), 33, ram[at : at + 40]  # 40 bytes per reply; the first line in the file

        kept = ''.join('b2 %d.000 line %d\n' % (n, n) for n in range(50)) + 'b3 1.000 start: XY Forever | v0.1.0\n'
        files = {menu_log.PATH: kept.encode()}
        lines = []
        xyf.menu_tail(Live(files), {menu_log.PATH: (None, kept.encode())}, lines.append)
        self.assertEqual(lines[0], "%s, the XY Forever menu's log: its last 40 of 51 lines" % menu_log.PATH)
        self.assertEqual(lines[40], '  b3 1.000 start: XY Forever | v0.1.0')
        self.assertEqual(
            lines[41:],
            [
                'Not written to the OP-XY yet (this boot, from RAM):',
                '  b3 2.500 screen: | Content switch FAILED.',
                '  b3 3.000 job | 4 | done',
            ],
        )
        code, end, _, live = menu_log.live(Live(files))
        self.assertEqual((code, end, live[0]), (0, len(ram), '... (6 bytes of this boot dropped from RAM)'))
        lines.clear()
        xyf.menu_tail(Live(files), {}, lines.append)
        self.assertEqual(lines[0], 'No XY Forever menu log on the OP-XY yet (%s).' % menu_log.PATH)

    def test_the_order_of_the_os_logs(self):
        """By the clock fields, then _N as a number (the OS's first free number in that second); other names first."""
        names = [
            'log_2026-11-25_19.33.40_10.txt',
            'notes.txt',
            'log_2000-01-01_00.00.05_0.txt',
            'log_2026-11-25_19.33.40_2.txt',
            'log_2026-11-25_19.11.45_0.txt',
        ]
        self.assertEqual(
            sorted(names, key=xyf.os_log_order),
            [
                'notes.txt',
                'log_2000-01-01_00.00.05_0.txt',
                'log_2026-11-25_19.11.45_0.txt',
                'log_2026-11-25_19.33.40_2.txt',
                'log_2026-11-25_19.33.40_10.txt',
            ],
        )

    def read(self, *logs):
        return {path: (self.tmp / path[1:], text.encode()) for path, text in logs}

    def test_the_tail_of_the_newest_without_a_dev_boot(self):
        old = os_log('log_2026-11-25_19.33.40_9.txt', ['old'])
        newest = os_log('log_2026-11-25_19.33.40_10.txt', ['line %d' % n for n in range(xyf.TAIL + 2)])
        read = self.read(old, newest)
        lines = []
        self.assertEqual(xyf.newest_os_log(read, lines.append), newest[0])
        self.assertEqual(
            lines[0],
            "%s, the OS's newest log (its last start; no xyf dev boot noted on this computer): its last %d of %d lines "
            '(--all: every line; the whole file: %s)' % (newest[0], xyf.TAIL, xyf.TAIL + 2, read[newest[0]][0]),
        )
        self.assertEqual(lines[1:], ['  ' + line for line in newest[1].splitlines()[2:]])
        lines.clear()
        xyf.newest_os_log(read, lines.append, every=True)
        self.assertTrue(lines[0].endswith(': all %d lines' % (xyf.TAIL + 2)))
        self.assertEqual(len(lines), xyf.TAIL + 3)
        lines.clear()
        self.assertIsNone(xyf.newest_os_log({}, lines.append))
        self.assertEqual(
            lines, ['No OS log on the OP-XY (/yaffs2/logs): the OS writes one each start, once storage mounts.']
        )

    def test_which_start_was_the_dev_boot(self):
        before = os_log('log_2026-12-04_20.00.00_0.txt', ['before'])
        dev_run = os_log(
            'log_2026-12-04_21.00.00_0.txt', ['mod: hello', 'got request to reboot...', '[close log file]']
        )
        later = os_log('log_2026-12-04_22.00.00_0.txt', ['a plain start'])
        xyf.remember_dev(self.tmp / 'builds' / 'mine-002', ['log_2026-12-04_20.00.00_0.txt', 'gone.txt'])
        record = xyf.last_dev()
        self.assertEqual(
            (Path(record['build']).name, record['logs']), ('mine-002', ['log_2026-12-04_20.00.00_0.txt', 'gone.txt'])
        )
        when = 'the xyf dev boot of mine-002 at %s' % record['booted']
        xyf.remember_dev(self.tmp / 'stock' / 'os.ldr', [])  # an os.ldr given itself: named with its folder
        lines = []
        xyf.newest_os_log(self.read(before), lines.append, dev_run=xyf.last_dev())
        self.assertIn('the xyf dev boot of stock/os.ldr at', lines[0])
        lines = []
        xyf.newest_os_log(self.read(before, dev_run), lines.append, dev_run=record)
        self.assertEqual(
            lines,
            [
                "%s, the OS's newest log (every line is from %s): all 3 lines" % (dev_run[0], when),
                '          0.000.000: I main[0]: mod: hello',
                '          1.000.000: I main[1]: got request to reboot...',
                '          2.000.000: I main[2]: [close log file]',
            ],
        )
        lines.clear()
        read = self.read(before, dev_run, later)
        xyf.newest_os_log(read, lines.append, dev_run=record)
        self.assertEqual(
            lines[0],
            "%s, the OS's newest log (a later start than %s, whose log is %s (copied: %s)): all 1 lines"
            % (later[0], when, dev_run[0], read[dev_run[0]][0]),
        )
        lines.clear()
        self.assertEqual(xyf.newest_os_log(self.read(before), lines.append, dev_run=record), before[0])
        self.assertEqual(
            lines,
            [
                "No OS log since %s: that build did not reach the OS's log (it opens after storage mounts). The newest "
                'is from an earlier start: %s' % (when, before[0])
            ],
        )

    def test_a_dev_boot_notes_the_logs_before_it(self):
        """Only a build that booted is noted, with the OS's logs listed before its push."""
        dev = FakeDevice({'/yaffs2/logs/log_2026-12-04_20.00.00_0.txt': b'x', '/yaffs2/logs/old/a.txt': b'y'})
        build = self.tmp / 'mine-003'
        for code in (1, 0):
            with (
                mock.patch.object(dev_entry, 'read_build', return_value=(b'', {})),
                mock.patch.object(dev_entry, 'check_image'),
                mock.patch.object(dev_entry, 'which', return_value=dev_entry.OTHER),
                mock.patch.object(dev_entry, 'entry_files', return_value={}),
                mock.patch.object(dev_entry, 'preflight', return_value=False),
                mock.patch.object(dev_entry, 'run', return_value=code),
                mock.patch.object(device_jobs, 'ready'),
            ):
                args = SimpleNamespace(stock_os=None, sdk=None, wait=1.0, verbose=False)
                self.assertEqual(
                    xyf.dev_build(args, build, lambda line: None, lambda *a, **k: (dev, 'port', 'hello')), code
                )
            record = xyf.last_dev()
            self.assertEqual(record and record['logs'], None if code else ['log_2026-12-04_20.00.00_0.txt'])

    def test_a_menu_that_never_answers(self):
        """The OP-XY left in its OS past --wait: the power line once, then what to do."""
        lines = []

        def connect(timeout, log, waiting):
            waiting()
            raise SystemExit('XY Forever USB service not found within 5 s (...)')

        args = SimpleNamespace(out=Path('unused'), wait=5.0, verbose=False)
        self.assertEqual(xyf.logs(args, lines.append, connect), 1)
        self.assertEqual(
            lines,
            [
                'xyf logs: ' + device_jobs.POWER,
                'xyf logs: the XY Forever menu did not answer within 5 s (--wait): power the OP-XY on holding PLAY, '
                'then run it again',
            ],
        )

    def test_the_power_line_and_a_mismatch(self):
        lines = []

        def connect(timeout, log, waiting):
            waiting()
            raise xyf.Incompatible('the OP-XY speaks XY Forever protocol 1.21; ...')

        args = SimpleNamespace(out=Path('unused'), wait=1.0, verbose=False)
        self.assertEqual(xyf.logs(args, lines.append, connect), 2)
        self.assertEqual(
            lines, ['xyf logs: ' + device_jobs.POWER, 'xyf logs: the OP-XY speaks XY Forever protocol 1.21; ...']
        )


@unittest.skipIf(UNAVAILABLE, UNAVAILABLE)
class InTheSimulatorTest(unittest.TestCase):
    @pytest.mark.sim
    def test_xyf_logs_on_the_current_device(self):
        """Kept: the one run of xyf's own connect against the device's code: today's HELLO passes the protocol check,
        and the logs are listed and read through file.list and ranged reads."""
        with tempfile.TemporaryDirectory(prefix='xyf-logs-') as tmp:
            root = sim.seed(Path(tmp) / 'yaffs2')
            (root / 'logs').mkdir()
            (root / 'logs' / 'log_2026-12-04_21.00.00_0.txt').write_text('got request to reboot...\n')
            simulator = sim.Simulator(root, Path(tmp) / 'bootpart.bin', log=Path(tmp) / 'log.txt').start()
            self.addCleanup(simulator.stop)
            lines, args = [], SimpleNamespace(out=Path(tmp) / 'out', wait=5.0, verbose=False)
            with mock.patch.object(device_client, 'SIM', simulator.address):
                with mock.patch.object(xyf, 'last_dev', lambda: None):
                    self.assertEqual(xyf.logs(args, lines.append), 0, lines)
            path, local = (
                '/yaffs2/logs/log_2026-12-04_21.00.00_0.txt',
                Path(tmp) / 'out/logs/log_2026-12-04_21.00.00_0.txt',
            )
            menu = '/yaffs2/xy-forever/log/menu.txt'  # written at the menu's start, copied as a report
            self.assertEqual(
                lines[:7],
                [
                    '%s (25 bytes): %s' % (path, local),
                    lines[1],
                    'xyf logs: copied 2 new of 2 files on the OP-XY',
                    "%s, the OS's newest log (its last start; no xyf dev boot noted on this computer): all 1 lines"
                    % path,
                    '  got request to reboot...',
                    lines[5],
                    lines[6],
                ],
            )
            self.assertTrue(lines[1].startswith(menu + ' ('), lines)
            self.assertRegex(lines[5], "^%s, the XY Forever menu's log: all [0-9]+ lines$" % menu)
            self.assertRegex(lines[6], r'^  b1 [0-9.]+ start: XY Forever \| v')

    @pytest.mark.sim
    def test_xyf_menu_started_during_a_boot(self):
        """Kept: xyf menu started right after m4 (the boot's plan running, the menu answering only what follows a
        boot) follows the boot until the OS runs, asks it to restart (the simulator's OS stands in for USB MIDI), and
        ends at the menu."""
        with tempfile.TemporaryDirectory(prefix='xyf-menu-') as tmp:
            simulator = sim.Simulator(sim.seed(Path(tmp) / 'yaffs2'), Path(tmp) / 'bootpart.bin').start()
            self.addCleanup(simulator.stop)
            asked = []

            def in_os():
                # Until asked, the OS's port is there on the first look: the device's boot runs on the simulator's clock,
                # and a look before its end would add xyf menu's "looking for" line at the host's pace.
                def there():
                    status = simulator.status()
                    return status['a'] == status['b'] == 'os'

                return there() if asked else simulator.until(there, 'the OS')

            def request(log, last=True):
                if not in_os():
                    return False
                asked.append(1)
                simulator.set('hold_clock', 0)
                simulator.set('a_slow_ms', 0)
                return simulator.control('os greet')['ok'] and simulator.control('os reboot')['ok']

            dev = device_client.Device(transport.TcpPort(simulator.address), on_log=None)
            self.assertEqual(dev.hello()[0], 0)
            simulator.settle()  # the menu at rest, as a host finds it
            read = transport.TcpPort.read

            def stepped(port, timeout):  # the clock held: the boot goes on only as the host looks
                data = read(port, 0)
                if not data:
                    simulator.advance(1)
                return data

            lines, args = [], SimpleNamespace(wait=20.0, verbose=False)
            with (
                mock.patch.object(device_client, 'SIM', simulator.address),
                mock.patch.object(transport.TcpPort, 'read', stepped),
            ):
                simulator.set('hold_clock', 1)
                # The boot takes about 10 ms: a few looks more on a busy computer, and USB was off before the menu had
                # answered. Slow storage makes it last hundreds.
                simulator.set('a_slow_ms', 10)
                self.assertEqual(dev.call(P.KEY, struct.pack('<II', 9, 1))[0], 0)  # m4: the boot starts
                dev.t.close()
                self.assertEqual(xyf.menu(args, lines.append, request=request, os_port=in_os), 0, lines)
            self.assertEqual(
                lines,
                [
                    xyf.BOOTING % 'xyf menu',
                    'xyf menu: ' + midi_menu.SENT,
                    'xyf menu: waiting for the XY Forever menu',
                    'xyf menu: the XY Forever menu answers',
                ],
            )
            self.assertEqual((asked, simulator.status()['b_boots']), ([1], 2), lines)  # B restarted once: the menu


if __name__ == '__main__':
    unittest.main()
