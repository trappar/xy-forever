"""B's crash screen. Its text on the host (the device header), the screen it draws, and where the vector
is put in place and taken out again (source order; the vector itself runs only on the device)."""

import re
import subprocess
import unittest
from pathlib import Path

import pytest
import ui_preview as P
import xyf_hosttest
from source_text import unit_text

from xyf_dev.build.build_modules import target_file

ROOT = Path(__file__).resolve().parents[1]


@pytest.mark.gate
class CrashScreenTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        binary = xyf_hosttest.program('crash_screen')  # host/test/crash_screen_main.cpp, sanitized
        out = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
        cls.screens = [s.strip('\n').split('\n') for s in out.split('--\n') if s.strip()]
        cls.lib = P.build()
        cls.fb = P.framebuffer(cls.lib)

    def test_lines_name_the_cause_and_the_addresses(self):
        miss, undefined, software, unknown = self.screens
        self.assertEqual(
            miss,
            [
                'cause 0x26: data access to unmapped memory',
                'at 0x8ab03d14, called from 0x8ab05a20',
                'SEQSTAT 0x00000026, waiting in W1',
            ],
        )
        self.assertEqual(undefined[0], 'cause 0x21: undefined instruction')  # EXCAUSE is bits 0-5 only
        self.assertTrue(undefined[2].startswith('SEQSTAT 0x00002021, '))
        self.assertEqual(software[0], 'cause 0x03: software exception (EXCPT)')
        self.assertEqual(unknown[:2], ['cause 0x3f: unknown exception', 'at 0xffffffff, called from 0xffffffff'])

    def test_the_state_line_names_the_wait(self):
        # The wait B was in at the fault, else the last one it left, else none.
        self.assertEqual(
            [s[2].split(', ')[1] for s in self.screens],
            ['waiting in W1', 'last wait W12', 'no wait yet', 'waiting in W3'],
        )

    def test_screen_draws_within_the_visible_rows(self):
        self.lib.ui_render_crash(self.fb, 0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003)  # in the frame
        lit = hidden = 0
        for col in range(P.WIDTH):
            base = (P.WIDTH - 1 - col) * P.STRIDE
            for y in range(P.STRIDE):
                if self.fb[base + y]:
                    if y < P.HEIGHT:
                        lit += 1
                    else:
                        hidden += 1
        self.assertGreater(lit, 1000)
        self.assertEqual(hidden, 0)

    def test_what_to_do_comes_first_and_every_code_fits_the_body_face(self):
        """Every cause's line and the widest codes, uncut and at the body size (18 px rows, 23 apart), under a row
        left free after what to do."""
        excauses = [0x10, 0x11, *range(0x21, 0x29), *range(0x2A, 0x2F), 0x03, 0x3F]
        rows = lambda: [any(row) for row in P.pixels(self.fb)]
        self.lib.ui_cuts()
        for excause in excauses:
            self.lib.ui_render_crash(self.fb, 0xFFFFFFC0 | excause, 0xFFFFFFFF, 0xDDDDDDDD, 0x000C0000)
            lit = rows()
            for row in (0, 2, 3, 4, 5):
                self.assertTrue(any(lit[31 + 23 * row : 47 + 23 * row]), (excause, row))
            self.assertFalse(any(lit[52:76]), excause)  # the free row
            self.assertFalse(any(lit[168:]), excause)
            self.assertEqual(self.lib.ui_small(), 0, excause)
        self.assertEqual(self.lib.ui_cuts(), 0)

    def test_a_wait_draws_only_while_the_menu_has_the_screen(self):
        self.assertIn(
            'bool in_interrupt() { return (word(0x1fc02108u) & 0x7fe0u) != 0; }',
            (ROOT / 'target/ui/key_ui.cpp').read_text(),
        )
        crash = (ROOT / 'target/ui/key_ui_crash.ipp').read_text()
        on, off = crash[crash.index('void crash_on() {') :], crash[crash.index('void crash_off() {') :]
        self.assertLess(on.index('where_screen = 1;'), on.index('\n}\n'))  # crash_on: the menu has the screen
        self.assertLess(off.index('where_screen = 0;'), off.index('\n}\n'))  # crash_off: before the hand-off

    def test_every_blocking_wait_on_b_has_a_code(self):
        # Each code is set at exactly the waits it names; the USB log write never draws.
        def count(name, code):
            return unit_text(target_file(ROOT, name)).count('key_ui::Where where(xyf::where::%s);' % code)

        self.assertEqual(count('file_client.cpp', 'file_answer'), 1)
        for code, n in (
            ('link_settle', 1),
            ('command', 1),
            ('check_blob', 1),
            ('catalog_blob', 2),
            ('handshake', 1),
            ('catalog_first', 1),
            ('link_close', 1),
            ('boot_image', 1),
        ):
            self.assertEqual(count('file_boot.cpp', code), n, code)
        self.assertEqual(
            (count('usb_menu_transport.cpp', 'usb_reply'), count('usb_menu_transport.cpp', 'usb_log')), (1, 1)
        )
        log = (ROOT / 'target/menu/usb_menu_transport.cpp').read_text()
        log = log[log.index('bool raw_send(') : log.index('void log_line(')]
        self.assertNotIn('where.wait()', log)

    def test_vector_only_while_the_menu_has_the_screen(self):
        ui = unit_text(ROOT / 'target/ui/key_ui.cpp')
        body = ui[ui.index('extern "C" void xy_forever_key_ui() {') :]
        body = body[: body.index('\n}\n')]
        on, off = body.index('crash_on();'), body.index('crash_off();')
        self.assertEqual((body.count('crash_on();'), body.count('crash_off();')), (1, 1))
        self.assertLess(body.index('r.stages |= stage_displayed;'), on)  # after the first frame went out
        self.assertIn('if (r.stages & stage_displayed) crash_on();', body)
        self.assertLess(on, body.index('set_key_callback(on_key);'))
        self.assertLess(off, body.index('set_key_callback(0);'))  # before the stock teardown and the hand-off
        self.assertNotIn('return', body[on:off])  # no way out of the menu skips it
        home = (ROOT / 'target/menu/usb_menu_home.cpp').read_text()
        reset = home[home.index('void reset_self() {') :]
        self.assertLess(reset.index('key_ui::crash_disarm();'), reset.index('stock<0x11a03518u'))

    def test_vector_touches_only_its_record(self):
        part = (ROOT / 'target/ui/key_ui_crash.ipp').read_text()
        self.assertIn('const uint32_t evt3 = 0x1fc0200cu;', part)  # EVT3 only: EVT5, IMASK untouched
        self.assertEqual(re.findall(r'0x1fc0\w+', part), ['0x1fc0200cu', '0x1fc02000'])
        vector = part[part.index('"xyf_crash_vector:\\n"') : part.index('".size xyf_crash_vector')]
        stores = re.findall(r'"\s*(\[[^\]]*\]) = ', vector)
        self.assertEqual(stores, ['[P0 + 4]', '[P0 + 8]', '[P0 + 12]', '[P0]'])
        self.assertEqual(vector.count('P0.L = xyf_crash_record;'), 1)
        for banned in ('CALL', 'JUMP (', 'RAISE', 'EXCPT', 'STI'):
            self.assertNotIn(banned, vector)


if __name__ == '__main__':
    unittest.main()
