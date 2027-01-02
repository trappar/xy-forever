"""XY Forever product build (--xyf-product): the wide cold layout, the product mode's features,
the host's build checks and the payload-free outer stream. No device access."""

import hashlib
import io
import json
import re
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from xyf_dev import paths
from xyf_dev.build import xyf_build as builder
from xyf_dev.paths import DECRYPTED


class ProductLayoutTest(unittest.TestCase):
    def test_wide_layout_is_a_544k_window_then_the_stack_below_the_stage2_window(self):
        base, stack, end = builder.MODULE, builder.WIDE_STACK, builder.WIDE_STACK_END
        self.assertEqual(base, 0x8AB00000)
        self.assertEqual(stack - base, 544 * 1024)  # the code window
        self.assertEqual(end - stack, 0x4000)  # same 16 KiB stack, above the code
        self.assertEqual(builder.STAGE2_WINDOW, (0x8AB90000, 0x8AC00000))
        self.assertLessEqual(end, builder.STAGE2_WINDOW[0])  # below the (dormant) window, no overlap

    def test_only_zero_words_in_the_boot_zero_region_can_be_omitted(self):
        at = builder.BOOT_ZERO_REGION[0]
        section = dict(address=at, size=16, flags=3, type=1, data=bytes(16))
        symbols = dict(__boot_zero_start=dict(value=at), __boot_zero_end=dict(value=at + 16))
        builder.check_boot_zero(section, symbols)
        for patch in (
            dict(data=bytes(15) + b'X'),
            dict(type=8),
            dict(flags=7),
            dict(size=12, data=bytes(12)),
            dict(size=0, data=b''),
        ):
            with self.assertRaises(ValueError):
                builder.check_boot_zero(section | patch, symbols)
        for bad_at in (at - 4, at + 1, builder.BOOT_ZERO_REGION[1] - 12):
            bounds = dict(__boot_zero_start=dict(value=bad_at), __boot_zero_end=dict(value=bad_at + 16))
            with self.assertRaises(ValueError):
                builder.check_boot_zero(section | dict(address=bad_at), bounds)

    def test_boot_heads_write_only_cleared_words_each_once(self):
        zero = builder.BOOT_ZERO_REGION[0]
        symbols = dict(
            __boot_zero_start=dict(value=zero),
            __boot_zero_end=dict(value=zero + 64),
            __boot_heads_start=dict(value=builder.MODULE + 4),
            __boot_heads_end=dict(value=builder.MODULE + 28),
        )

        def check(*rows):
            builder.check_boot_heads(struct.pack('<7I', 0, *rows[0], *rows[1]), symbols)

        check((zero + 56, 7, 0), (zero, 5, 1))
        for bad in (
            (0, 5, 0),  # never filled in by the linker
            (zero - 4, 5, 0),
            (zero + 60, 5, 0),
            (zero + 2, 5, 0),
            (zero, 0, 5),
            (zero + 52, 5, 0),  # over the other row's word
        ):
            with self.assertRaises(ValueError):
                check((zero + 56, 7, 0), bad)

    def test_memory_map_audit(self):
        builder.check_memory_map()  # the real layout passes
        self.assertEqual(builder.FREE_GAP, (0x8AA65BF4, 0x8B000000))
        bad = {'WIDE_STACK': 0x8AFFF000, 'WIDE_STACK_END': 0x8B003000}  # into A's job region
        for patch in (
            bad,
            {'STAGE2_WINDOW': (0x8AB88000, 0x8AC00000)},  # over the stack
            {'STAGE2_WINDOW': (0x8AFE0000, 0x8B010000)},  # into the job region
            {'MODULE': 0x8AA00000},  # into the stock arena
            {'WIDE_STACK_END': 0x8AB90000},  # not a 16 KiB stack
            {'WIDE_STACK': 0x8AB90000, 'WIDE_STACK_END': 0x8AB94000},  # a larger module: into the stage-2 window
            {'BOOT_ZERO_REGION': (0x8AD70000, 0x8AD90000)},  # into MTP_TABLE
            {'FILE_STAGING': (0x8B800000, 0x8CC00000)},
        ):  # boot copy reaches the module
            saved = {k: getattr(builder, k) for k in patch}
            try:
                for k, v in patch.items():
                    setattr(builder, k, v)
                with self.assertRaises(ValueError, msg=repr(patch)):
                    builder.check_memory_map()
            finally:
                for k, v in saved.items():
                    setattr(builder, k, v)


class FrameLogSwitchTest(unittest.TestCase):
    """The frame log only in the measuring build (installable)."""

    def test_the_frame_log_is_never_in_the_product(self):
        self.assertEqual(builder.FRAMES_DEFINES, ('-DXYF_FRAME_LOG=1',))
        self.assertEqual(builder.FRAMES_IN, (builder.FRAMES_MODE, builder.SIGNAL_MODE))
        self.assertNotIn('xyf-product', builder.FRAMES_IN)
        self.assertLess(set(builder.FRAMES_IN), set(builder.MODES))
        for name in ('key_ui.hpp', 'key_ui.cpp', 'key_ui_present.ipp', 'menu.cpp', 'usb_menu_home.cpp'):
            self.assertIn('#if defined(XYF_FRAME_LOG)', builder.target_source(name), name)

    def test_only_the_signal_test_has_the_probes(self):
        """PLAY uses the panel's pin. The test keys and bars stay in the signal build."""
        source = Path(builder.__file__).read_text()
        self.assertEqual(source.count("'-DXYF_DISPLAY_SYNC=1'"), 1)
        self.assertIn('-DXYF_DISPLAY_SYNC=1', builder.DISPLAY_DEFINES)
        self.assertEqual(builder.SIGNAL_DEFINES, (*builder.FRAMES_DEFINES, '-DXYF_SIGNAL_PROBE=1'))
        self.assertEqual(source.count("'-DXYF_SIGNAL_PROBE=1'"), 1)
        text = builder.target_source('key_ui.cpp')
        before = text[: text.index('0x2004000cu')]
        self.assertGreater(before.rfind('#if defined(XYF_DISPLAY_SYNC)'), before.rfind('#endif'))
        for name in ('key_ui_display.ipp', 'key_ui_present.ipp', 'key_ui_menu.ipp', 'key_ui_keys.ipp'):
            self.assertNotIn('0x200400', builder.target_source(name), name)


class HostInstallTest(unittest.TestCase):
    def test_host_installs_only_builds_with_the_usb_menu(self):
        from xyf_dev.host import xyf_host as host

        self.assertEqual(
            host.USB_MODES,
            ('xyf-usb', *builder.MODES),
        )
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            data = bytes(70000)
            (d / 'candidate.ldr').write_bytes(data)
            (d / 'verification.json').write_text(json.dumps(dict(passed=True)))
            (d / 'manifest.json').write_text(
                json.dumps(dict(mode='xyf-boot', candidate_sha256=hashlib.sha256(data).hexdigest()))
            )
            with self.assertRaisesRegex(ValueError, 'no USB service'):
                host.load_build(d)
            with mock.patch('sys.stdout', io.StringIO()) as out:
                self.assertEqual(host.main(['install', tmp, '--yes-install']), 2)
            self.assertIn('refused: ', out.getvalue())

    def test_what_publishes_a_build_takes_the_product_alone(self):
        """A release and a Canary come from a product build: the workflow makes no other, and both scripts refuse one."""
        import web_canary
        import web_release

        action = (paths.REPO / '.github/actions/build-firmware/action.yml').read_text()
        self.assertEqual(set(re.findall(r'--xyf-[a-z-]+', action)), {'--xyf-product'})
        for mode in set(builder.MODES) - {'xyf-product'}:
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as tmp:
                d = Path(tmp)
                sha = hashlib.sha256(b'image').hexdigest()
                for name in 'os.ldr', 'candidate.ldr':
                    (d / name).write_bytes(b'image')
                (d / 'verification.json').write_text(json.dumps(dict(passed=True, mode=mode)))
                (d / 'manifest.json').write_text(json.dumps(dict(mode=mode, image=sha[:8], candidate_sha256=sha)))
                with self.assertRaisesRegex(ValueError, 'not the product build'):
                    web_canary.built(d)
                with self.assertRaisesRegex(ValueError, 'not a verified product build'):
                    web_release.stage(d, d / 'pin.json', d / 'staged')


class PlainImageTest(unittest.TestCase):
    """Official os.ldr images boot from the library."""

    def test_official_images_pass_the_product_policy(self):
        from xy_forever.ldr import parse_ldr, validate_memory

        allowed = [(0x08000000, 0x08040000), (0x11800000, 0x11C00000), (0x80000000, 0x90000000)]
        protected = [
            (0x0803E0C0, 0x0803E142),
            (0x11803000, 0x11804000),
            (0x8803D000, 0x8803D02A),
            (0x88A346A6, 0x88A3481C),
            (0x88A34AEC, 0x88A34D6C),
            (0x8A000000, 0x8A800000),
            (0x8AB00000, builder.WIDE_STACK_END),
            (0x8B000000, 0x8B800000),
        ]
        d = DECRYPTED
        images = [
            d / 'opxy_firmware_1_2_1/extracted/firmware/blackfin/bin/os.ldr',
            d / 'opxy_firmware_1_2_5/firmware/blackfin/bin/os.ldr',
        ]
        if not all(p.exists() for p in images):
            self.skipTest('official images absent')
        for p in images:
            records = parse_ldr(p.read_bytes())
            validate_memory(records, allowed, protected)
            self.assertEqual(records[-1].target, 0x11A00000)
            # no record of these images lands anywhere in the gap the module and stage 2 use.
            self.assertFalse(
                [
                    r
                    for r in records
                    if r.count and r.target < builder.FREE_GAP[1] and builder.FREE_GAP[0] < r.target + r.count
                ],
                p,
            )


class MenuOverUsbHostTest(unittest.TestCase):
    def test_host_commands(self):
        from xyf_dev.host import xyf_host as host

        self.assertEqual(host.KEYS['play'], 51)
        self.assertEqual(host.KEYS['minus'], 53)
        self.assertEqual(host.KEYS['plus'], 54)
        self.assertEqual(host.KEYS['track1'], 6)
        from xy_forever import usb_proto as P

        self.assertEqual(P.KEY, 0x34)


class NoEmbeddedOsTest(unittest.TestCase):
    """Project rule: the product carries no embedded OS."""

    def test_outer_stream_has_no_payload(self):
        from xyf_dev.build import outer
        from xyf_dev.build.build_formats import header

        module = bytes(range(256)) * 4
        candidate = outer.package(module, 0x8AB00000)
        checks = outer.verify_outer(candidate, module, 0x8AB00000)
        self.assertEqual(checks['records'], 4)
        with self.assertRaises(ValueError):  # a payload-carrying stream is not this layout
            body = candidate[16:-16] + header(4, 0x8B000000, 64, 0) + b'x' * 64 + candidate[-16:]
            outer.verify_outer(header(0x5004, 0x11A00000, 0, len(body)) + body, module, 0x8AB00000)


if __name__ == '__main__':
    unittest.main()
