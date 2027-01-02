"""tfw.check: the native verdict (native/tfw_check) on synthetic packages and cuts, the
official packages with the private keys, and the command on the simulator, whose boot-ROM stand-in
answers B's OTP reads with the private keys (xyf_dev/sim.py otp_fields) or fails on request.

Synthetic packages use the public test AES vector and a synthetic P-224 key (test_tfw_os.py). The
private parts skip without ../private/keys and the official packages; nothing here prints a key.
"""

import hashlib
import os
import struct
import tempfile
import unittest
from pathlib import Path

import p224_reference as ecdsa
import packed
import pytest
from sim_base import UNAVAILABLE as SIM_UNAVAILABLE
from source_text import usb_menu_text
from test_tfw import KEY, container
from test_tfw_os import BOOTLOADER, KEYS, OS, PUBLIC_KEY, SIGNING_KEY, Extractor, build_zip, package, signed, standard

from xy_forever import bounds
from xy_forever import usb_proto_ids as ids
from xyf_dev import paths, sim, tfw_extract
from xyf_dev.build import otp_audit
from xyf_dev.build import xyf_build as builder
from xyf_dev.host import xyf_host as host

ROOT = Path(__file__).resolve().parents[1]

OFFICIAL = sorted((paths.FIRMWARE / 'official').glob('opxy_firmware_*.tfw'))
PRIVATE = (
    None
    if tfw_extract.KEYS.is_file() and tfw_extract.PUBLIC_KEY.is_file() and OFFICIAL
    else 'private keys or official packages absent'
)
REASONS = ('pass', 'read', 'not_package', 'key_index', 'no_otp', 'public_key', 'signature', 'decrypt', 'directory')


@pytest.mark.gate
class NativeCheck(Extractor):
    """The host build of the device's check (host/tools/tfw_extract.cpp check)."""

    def check(self, data, *args, keys=KEYS, public_key=PUBLIC_KEY, name='check'):
        path = self.root / (name + '.bin')
        path.write_bytes(data)
        return tfw_extract.run(self.binary, 'check', path, *args, keys=keys, public_key=public_key)

    def reason(self, data, reason, **options):
        report = self.check(data, **options)
        self.assertEqual((report['status'], report['reason']), ('pass' if reason == 'pass' else 'fail', reason), report)
        return report

    def test_reason_codes_match_the_spec(self):
        import json

        spec = json.loads((ROOT / 'protocol/v1.json').read_text())
        command = next(c for c in spec['commands'] if c['name'] == 'tfw.check')
        reason = next(f for f in command['reply']['fields'] if f['name'] == 'reason')
        self.assertEqual(sorted(map(int, reason['values'])), list(range(len(REASONS))))
        enum = (ROOT / 'native/tfw_check.hpp').read_text().split('enum class Reason')[1].split('};')[0]
        self.assertEqual(
            [
                line.split(',')[0].split()[0]
                for line in enum.splitlines()[1:]
                if line.strip() and not line.strip().startswith('//')
            ],
            list(REASONS),
        )

    def test_a_signed_package_passes_and_the_public_key_hash_is_reported(self):
        report = self.reason(signed(package()), 'pass')
        self.assertEqual(report['public_key_sha256'], hashlib.sha256(PUBLIC_KEY).hexdigest())
        self.assertEqual((report['public_key_calls'], report['key_calls'], report['entries']), (1, 1, 6))

    def test_keys_are_read_only_for_a_well_formed_header(self):
        for data in (
            b'',
            b'short',
            b'not a package at all, but longer than its header' * 30,
            signed(package()) + b'x',
            signed(package())[:-1],
            bytes(0x380) + bytes(288),
        ):
            with self.subTest(size=len(data)):
                report = self.reason(data, 'not_package')
                self.assertEqual(
                    (report['public_key_calls'], report['key_calls'], report['public_key_sha256']), (0, 0, '')
                )

    def test_the_device_public_key(self):
        good = signed(package())
        self.assertEqual(self.reason(good, 'no_otp', public_key=None)['key_calls'], 0)
        off_curve = PUBLIC_KEY[:-1] + bytes([PUBLIC_KEY[-1] ^ 1])
        report = self.reason(good, 'public_key', public_key=off_curve)
        self.assertEqual(report['public_key_sha256'], hashlib.sha256(off_curve).hexdigest())
        other = ecdsa.encode_point(ecdsa.public_key(SIGNING_KEY + 1))
        self.assertEqual(self.reason(good, 'signature', public_key=other)['key_calls'], 0)
        self.reason(package(), 'signature')  # r = s = 0
        changed = bytearray(good)
        changed[0x80 + 0x90] ^= 1  # a signed field (version)
        self.reason(bytes(changed), 'signature')

    def test_key_indexes_other_than_zero_are_refused_unread(self):
        sig = bytearray(package())
        sig[0x80 + 0x89] = 1  # signature key index: refused with the header
        report = self.reason(signed(bytes(sig)), 'not_package')
        self.assertEqual((report['public_key_calls'], report['key_calls']), (0, 0))
        payload, _, _ = build_zip(standard())
        report = self.reason(signed(container(payload, index=1)), 'key_index', keys=bytes([1]) + KEY)
        self.assertEqual((report['public_key_calls'], report['key_calls']), (1, 0))
        self.reason(signed(container(payload, index=0xFE)), 'key_index')

    def test_the_device_aes_key(self):
        good = signed(package())
        self.reason(good, 'no_otp', keys=b'')
        self.reason(good, 'decrypt', keys=bytes([0]) + bytes(32))
        self.reason(good, 'decrypt', keys=bytes([0, KEY[0] ^ 1]) + KEY[1:])

    def test_a_malformed_directory(self):
        no_os = [m for m in standard() if m['name'] != OS.encode()]
        two = standard() + [dict(standard()[2])]
        bad_record = [dict(m, flags=8) if m['name'] == BOOTLOADER.encode() else m for m in standard()]
        for name, members, options in (
            ('no os.ldr', no_os, {}),
            ('os.ldr twice', two, {}),
            ('comment', standard(), {'comment': b'x'}),
            ('flags', bad_record, {}),
            ('count', standard(), {'eocd': {'here': 5, 'total': 5}}),
        ):
            with self.subTest(name):
                payload, _, _ = build_zip(members, **options)
                self.reason(signed(container(payload)), 'directory')

    def test_a_cut_is_checked_as_its_package_and_nothing_outside_it_is_read(self):
        good = signed(package())
        piece = tfw_extract.cut(good, tail=len(good) - 0x480 - 16)
        self.assertEqual(struct.unpack_from('<4I', piece)[:2], (tfw_extract.CUT_MAGIC, len(good)))
        report = self.reason(piece, 'pass')
        self.assertEqual(report['public_key_sha256'], hashlib.sha256(PUBLIC_KEY).hexdigest())
        # The whole package, read only where a cut holds it: header, name block, then the tail.
        _, _, directory = build_zip(standard())
        start = (0x480 + directory) & ~15
        allow = ('--allow', '0:%d' % 0x480, '--allow', '%d:%d' % (start - 16, len(good) + 16))  # + the end probe
        report = self.check(good, *allow, name='allowed')
        self.assertEqual((report['reason'], report['refused_reads']), ('pass', 0), report)
        short_tail = tfw_extract.cut(good, tail=64)  # the directory is not in it
        self.reason(short_tail, 'read')
        wrong = bytearray(piece)
        struct.pack_into('<I', wrong, 4, len(good) + 16)  # its sizes disagree
        self.reason(bytes(wrong), 'not_package')
        self.reason(piece + b'x', 'not_package')


@unittest.skipIf(PRIVATE, PRIVATE)
class OfficialPackages(Extractor):
    """The three official packages (about 98 MB each; only the header and the directory are read)."""

    def run_check(self, path, keys=None, public_key=None):
        return tfw_extract.run(
            self.binary,
            'check',
            path,
            keys=tfw_extract.key_records() if keys is None else keys,
            public_key=tfw_extract.public_key() if public_key is None else public_key,
        )

    def test_each_official_package_and_its_cut_pass(self):
        expected = hashlib.sha256(tfw_extract.public_key()).hexdigest()
        for path in OFFICIAL:
            with self.subTest(package=path.name):
                report = self.run_check(path)
                self.assertEqual((report['reason'], report['public_key_sha256']), ('pass', expected))
                self.assertLess(report['reads'], 10000)
                piece = self.root / (path.name + '.cut')
                piece.write_bytes(tfw_extract.cut(path))
                self.assertEqual(self.run_check(piece)['reason'], 'pass')

    def test_a_corrupted_header_and_a_wrong_key_fail(self):
        piece = bytearray(tfw_extract.cut(OFFICIAL[-1]))
        piece[16 + 0x80 + 0x9C] ^= 1  # the signed ciphertext hash
        path = self.root / 'corrupt.cut'
        path.write_bytes(bytes(piece))
        self.assertEqual(self.run_check(path)['reason'], 'signature')
        path.write_bytes(tfw_extract.cut(OFFICIAL[-1]))
        self.assertEqual(self.run_check(path, keys=bytes([0]) + bytes(32))['reason'], 'decrypt')


DIR = '/yaffs2/xy-forever/packages/'


@unittest.skipIf(SIM_UNAVAILABLE, SIM_UNAVAILABLE)
class SimulatorCheck(unittest.TestCase):
    """tfw.check through the real B code on the simulator. The official packages are hard-linked
    into the simulated storage (a copy where a link is impossible) and removed with it."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='xyf-sim-tfw-')
        cls.addClassCleanup(cls.tmp.cleanup)
        root = sim.seed(Path(cls.tmp.name) / 'yaffs2')
        folder = root / 'xy-forever' / 'packages'
        folder.mkdir()
        (folder / 'note.txt').write_bytes(b'not a package\n' * 100)
        if not PRIVATE:
            for path in OFFICIAL:
                try:
                    os.link(path, folder / path.name)
                except OSError:
                    (folder / path.name).write_bytes(path.read_bytes())
            last = OFFICIAL[-1]
            (folder / 'good.cut').write_bytes(tfw_extract.cut(last))
            corrupt = bytearray(tfw_extract.cut(last))
            corrupt[16 + 0x80 + 0x9C] ^= 1
            (folder / 'corrupt.cut').write_bytes(bytes(corrupt))
        cls.otp = None if PRIVATE else sim.otp_fields()
        cls.sim = sim.Simulator(
            root, Path(cls.tmp.name) / 'bootpart.bin', otp=cls.otp, log=Path(cls.tmp.name) / 'log.txt'
        ).start()
        cls.addClassCleanup(cls.sim.stop)

    def setUp(self):
        # A new connection per test: the probe script's own connections replace any older one.
        self.dev = host.Device(host.TcpPort(self.sim.address), on_log=None)
        self.addCleanup(self.dev.t.close)
        self.assertEqual(self.dev.hello()[0], 0)

    def tearDown(self):
        self.sim.set('otp_fail', 0)

    def check(self, name, fail=0):
        self.sim.set('otp_fail', fail)
        before = self.sim.status()['otp_reads']
        code, body = self.dev.call(ids.TFW_CHECK, (DIR + name).encode() + b'\0', timeout=bounds.WAIT_S)
        self.assertEqual((code, len(body)), (0, 40))
        verdict, reason = struct.unpack_from('<II', body)
        return verdict, REASONS[reason], body[8:], self.sim.status()['otp_reads'] - before

    @pytest.mark.sim
    @unittest.skipIf(PRIVATE, PRIVATE)
    def test_official_packages_pass_with_the_otp_keys(self):
        """Kept: The OTP-key package check passes the official packages on the device code."""
        expected = hashlib.sha256(tfw_extract.public_key()).digest()
        for path in OFFICIAL + [Path('good.cut')]:
            with self.subTest(package=path.name):
                self.assertEqual(self.check(path.name), (0, 'pass', expected, 3))  # selectors 9, 3, 4


def line(address, code):
    return '%08x:\t00 00       \t%s;\t\t/* comment */' % (address, code)


class BuilderRules(unittest.TestCase):
    """xyf_build.py's OTP and boot-ROM rules on synthetic listings (the real one: every product build)."""

    WRAPPER_READ = '__ZN10xy_forever8otp_keys12_GLOBAL__N_15stockILj67108936EjJjPhEEET0_DpT1_'
    WRAPPER_INIT = '__ZN10xy_forever8otp_keys12_GLOBAL__N_15stockILj67108948EvJjEEET0_DpT1_'

    def listing(self, read_owner=None, caller='__ZN12_GLOBAL__N_113tfw_check_runEPKcPh', extra=()):
        read_owner = read_owner or self.WRAPPER_READ
        parts = [
            '8ab0f76c <%s>:' % self.WRAPPER_INIT,
            line(0x8AB0F76C, 'P2.H = 0x400'),
            line(0x8AB0F770, 'R0 = 0x0 (X)'),
            line(0x8AB0F772, 'P2.L = 0x54'),
            line(0x8AB0F776, 'JUMP (P2)'),
            '',
            '8ab0f778 <%s>:' % read_owner,
            line(0x8AB0F778, 'P2.L = 0x48'),
            line(0x8AB0F77C, 'P2.H = 0x400'),
            line(0x8AB0F780, 'JUMP (P2)'),
            '',
            '8ab0f784 <__ZN10xy_forever8otp_keys12_GLOBAL__N_17prepareEv>:',
            line(0x8AB0F784, 'P1.H = 0x11b0'),
            line(0x8AB0F788, 'P1.L = 0x1650'),
            line(0x8AB0F78C, 'CALL 0x8ab0f76c <%s>' % self.WRAPPER_INIT),
            '',
            '8ab0f7ac <__ZN10xy_forever8otp_keys10public_keyEPvPh>:',
            line(0x8AB0F7AC, 'CALL 0x8ab0f778 <%s>' % read_owner),
            '',
            '8ab0f8f0 <%s>:' % otp_audit.INSTALL_KEY,
            line(0x8AB0F8F0, 'R1.H = 0x8ab0'),
            '8ab0f8f4:\t00 00       \tR1.L = 0xf7ac;\t\t/* R1=0x8ab0f7ac <__ZN10xy_forever8otp_keys10public_keyEPvPh> */',
            '',
            '8ab0f900 <%s>:' % caller,
            line(0x8AB0F900, 'R1.H = 0x8ab0'),
            '8ab0f904:\t00 00       \tR1.L = 0xf7ac;\t\t/* R1=0x8ab0f7ac <__ZN10xy_forever8otp_keys10public_keyEPvPh> */',
            *extra,
        ]
        return otp_audit.ModuleListing('\n'.join(parts) + '\n')

    def symbols(self, listing):
        return {m: {} for m in __import__('re').findall(r'<([^>+]+)>:', listing.text)}

    def test_halves_in_either_order_build_a_constant(self):
        lines = [
            line(0, 'P2.H = 0x400'),
            line(2, 'P2.L = 0x48'),
            line(4, 'R0.L = 0x54'),
            line(6, 'R1 = R0'),
            line(8, 'R0.H = 0x400'),
            line(10, 'P0.L = 0x50'),
            line(12, 'P0 = [P1]'),
            line(14, 'P0.H = 0x400'),
        ]
        self.assertEqual(otp_audit.loaded_values(lines), {0x04000048, 0x04000054})
        stale = [
            line(0, 'P2.H = 0x8ab0'),
            line(2, 'P2.L = 0xb764'),
            line(4, 'IF CC JUMP 0x8ab0015c'),
            line(6, 'P2.H = 0x402'),
            line(8, 'P2.L = 0x1c4'),
            line(10, 'CALL (P2)'),
        ]
        self.assertEqual(otp_audit.loaded_values(stale), {0x8AB0B764, 0x040201C4})  # not 0x0402b764
        # Each function on its own: one's first half does not pair with the half the function before it set.
        boundary = '\n'.join(
            ['8ab3cfc4 <a>:', line(0x8AB3CFC8, 'P2.L = 0x75dc'), line(0x8AB3CFCE, 'RTS'), '']
            + ['8ab3cfd0 <b>:', line(0x8AB3CFD0, 'P2.H = 0x889f'), line(0x8AB3CFD4, 'P2.L = 0x4f10')]
        )
        self.assertEqual(otp_audit.ModuleListing(boundary).loaders, {0x889F4F10: {'b'}})
        listing = self.listing(extra=[line(0x8AB0F908, 'P3.L = 0x4c'), line(0x8AB0F90C, 'P3.H = 0x400')])
        self.assertEqual(listing.rom_references(), {'04000048', '04000054', '0400004c'})

    def test_every_register_shows_the_provider_and_the_rom(self):
        """An OTP address built in any register a call can use, FP too, counts for the function that builds it."""
        name = '__ZN12_GLOBAL__N_19read_fileEhPKhj'
        provider = '/* X=0x8ab0f7ac <__ZN10xy_forever8otp_keys10public_keyEPvPh> */'
        frame = 'LINK 0xc', 'UNLINK', 'R7 = -0x1 (X)'  # the first two use FP without naming it
        for reg in 'P0', 'P2', 'P5', 'R1', 'FP':
            high, low = f'{reg}.H = 0x8ab0', f'{reg}.L = 0xf7ac'
            # Its other half set before, or never here: the first half's own label counts unless that half is replaced.
            for lines in (
                [line(0, high), line(4, low) + provider],
                [line(0, low), line(4, high) + provider],
                [line(0, high) + provider, line(4, f'CALL ({reg})')],
                [line(0, high) + provider, line(4, 'IF CC JUMP 0x8ab0015c'), line(8, f'{reg}.L = 0x0')],
                [line(0, high) + provider, line(4, f'R0 = {reg}'), line(8, f'{reg}.L = 0x0')],
                [line(0, high) + provider, line(4, high)],
                *([[line(0, high) + provider, line(4, x), line(8, low)] for x in frame] if reg == 'FP' else []),
            ):
                with self.subTest(reg=reg, lines=lines):
                    good = self.listing()
                    text = '\n'.join([good.text, f'8ab10000 <{name}>:', *lines, ''])
                    listing = otp_audit.ModuleListing(text)
                    self.assertIn(name, listing.referencing_symbols('8otp_keys'))
                    with self.assertRaisesRegex(ValueError, 'outside the tfw.check handler'):
                        builder.check_otp_rules(listing, self.symbols(listing))
            for address in otp_audit.OTP_READ, otp_audit.OTP_INIT, otp_audit.OTP_INIT_FLAG:
                with self.subTest(reg=reg, address=hex(address)):
                    halves = [f'{reg}.L = {address & 0xFFFF:#x}', 'R0 = 0x0 (X)', f'{reg}.H = {address >> 16:#x}']
                    self.assertEqual(otp_audit.loaded_values([line(i, h) for i, h in enumerate(halves)]), {address})
                    stray = self.listing(extra=[line(0x8AB0F908 + 4 * i, half) for i, half in enumerate(halves)])
                    with self.assertRaisesRegex(ValueError, 'loaded by 2 functions|init flag used outside'):
                        builder.check_otp_rules(stray, self.symbols(stray))

    def test_the_rom_and_forbidden_lists(self):
        self.assertEqual(builder.ROM_TARGETS, {'040201c4', '04000048', '04000054'})
        self.assertEqual(builder.OTP_CALLS, {'04000048', '04000054'})
        for entry in (
            '88a25d28',
            '88a25c6c',
            '88a2901a',
            '88a28cfc',
            '88a27d00',
            '88a196cc',
            '88a18cae',
            '88a1871c',
            '88a14820',
            '11a05340',
            '88a21456',
            '88a34ed0',
            '0400004c',
            '04000050',
        ):
            self.assertIn(entry, builder.FORBIDDEN_TARGETS)
        self.assertFalse(builder.ROM_TARGETS & builder.FORBIDDEN_TARGETS)

    def test_otp_rules(self):
        good = self.listing()
        builder.check_otp_rules(good, self.symbols(good))
        stray = self.listing(read_owner='__ZN12_GLOBAL__N_15stockILj67108936EjJjPhEEET0_DpT1_')
        with self.assertRaisesRegex(ValueError, 'loaded outside otp_keys'):
            builder.check_otp_rules(stray, self.symbols(stray))
        other = self.listing(caller='__ZN12_GLOBAL__N_19read_fileEhPKhj')
        with self.assertRaisesRegex(ValueError, 'outside the tfw.check handler'):
            builder.check_otp_rules(other, self.symbols(other))
        for caller in ('__ZN12_GLOBAL__N_116tfw_check_escapeEPKcPh', '__ZN12_GLOBAL__N_113tfw_check_runEPKcPh_extra'):
            with self.subTest(caller=caller), self.assertRaisesRegex(ValueError, 'outside the tfw.check handler'):
                listing = self.listing(caller=caller)
                builder.check_otp_rules(listing, self.symbols(listing))
        third = '__ZN11usb_service6statusEh'  # beside the two that may
        listing = self.listing(
            extra=[
                '',
                '8ab0f908 <%s>:' % third,
                line(0x8AB0F908, 'CALL 0x8ab0f7ac <%s>' % '__ZN10xy_forever8otp_keys10public_keyEPvPh'),
            ]
        )
        with self.assertRaisesRegex(ValueError, 'outside the tfw.check handler and the install: .*' + third):
            builder.check_otp_rules(listing, self.symbols(listing))
        twice = self.listing(extra=[line(0x8AB0F908, 'P3.L = 0x48'), line(0x8AB0F90C, 'P3.H = 0x400')])
        with self.assertRaisesRegex(ValueError, 'loaded by 2 functions'):
            builder.check_otp_rules(twice, self.symbols(twice))

    def test_old_reader_cannot_be_linked(self):
        from xyf_dev.build.otp_audit import OLD_READERS

        good = self.listing()
        for name in OLD_READERS:
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Old update-key'):
                builder.check_otp_rules(good, {**self.symbols(good), name: {}})

    def test_data_pointers_cannot_bypass_the_instruction_audit(self):
        symbol = '__ZN10xy_forever8otp_keys10public_keyEPvPh'
        symbols = {symbol: dict(value=0x8AB0F7AC, size=12, type=2)}
        for section in ('.data', '.rodata'):

            def data(*values):
                return {section: dict(address=0x8AB10000, data=struct.pack('<%dI' % len(values), *values))}

            for value in (
                0x04000000,
                0x04000048,
                0x0400004C,
                0x04000050,
                0x04000054,
                0x040001FC,
                0x8AB0F7AC,
                0x8AB0F7AE,
                0x8AB0F7B7,
            ):
                with self.subTest(section=section, value=hex(value)), self.assertRaises(ValueError):
                    builder.check_otp_data(data(0, value), symbols)
            builder.check_otp_data(data(0, 0x03FFFFFF, 0x04000200, 0x040201C4, 0x8AB0F7AB, 0x8AB0F7B8), symbols)
        builder.check_otp_data({}, symbols)

    def test_deflated_data_is_audited_as_it_is_unpacked(self):
        otp = {'__ZN10xy_forever8otp_keys10public_keyEPvPh': dict(value=0x8AB0F7AC, size=12)}

        def audit(*arrays, names=('font_data_deflated', 'shapes_deflated')):
            symbols, data = dict(otp), b''
            for name, array in zip(names, arrays, strict=True):
                symbols['__ZN12_GLOBAL__N_1L%sE' % name] = dict(value=0x8AB10000 + len(data), size=len(array))
                data += array
            builder.check_packed_otp_data({'.rodata': dict(address=0x8AB10000, data=data)}, symbols)

        good = packed.pack(b'@' * 64)
        audit(good, good)
        for value in 0x04000048, 0x8AB0F7B0:
            hidden = packed.pack(b'@' * 33 + struct.pack('<I', value) + b'@' * 32)
            with self.subTest(value=hex(value)), self.assertRaisesRegex(ValueError, 'Stored'):
                audit(good, hidden)
        with self.assertRaisesRegex(ValueError, 'whole deflate stream'):
            audit(good, good[:-1])
        with self.assertRaisesRegex(ValueError, 'Deflated arrays differ'):
            audit(good, names=('font_data_deflated',))

    def test_sources(self):
        keys = (ROOT / 'target/platform/otp_keys.cpp').read_text()
        self.assertIn('#if defined(__bfin__) || defined(XYF_SIM)\nnamespace xy_forever { namespace otp_keys {', keys)
        self.assertEqual(keys.count('stock<0x04000054u, void>(0u)'), 1)
        self.assertEqual(keys.count('stock<0x04000048u, U32>(selector, buffer)'), 1)
        self.assertNotRegex(keys, r'0x0400004c|0x04000050|selector, 5|5u, scratch|6u, scratch')
        for path in [*ROOT.glob('target/*/*.?pp'), *ROOT.glob('native/*.?pp')]:
            if path.name != 'otp_keys.cpp':
                self.assertNotIn('0x04000048', path.read_text(), path.name)
                self.assertNotIn('0x04000054', path.read_text(), path.name)
        service = usb_menu_text()
        self.assertIn('\n    {P::t_tfw_check, tfw_check},', service)
