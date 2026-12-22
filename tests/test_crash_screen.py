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
                'Cause 0x26',  # these two are the screen's big lines
                'data access to unmapped memory',
                'At 0x8ab03d14',
                'Called from 0x8ab05a20',
                'SEQSTAT 0x00000026',
                'Waiting in W1',
            ],
        )
        self.assertEqual(undefined[:2], ['Cause 0x21', 'undefined instruction'])  # EXCAUSE is bits 0-5 only
        self.assertEqual(undefined[4], 'SEQSTAT 0x00002021')
        self.assertEqual(software[:2], ['Cause 0x03', 'software exception (EXCPT)'])
        self.assertEqual(unknown[:4], ['Cause 0x3f', 'unknown exception', 'At 0xffffffff', 'Called from 0xffffffff'])

    def test_where_line_names_the_wait(self):
        # The wait B was in at the fault, else the last one it left, else none.
        self.assertEqual(
            [s[5] for s in self.screens],
            ['Waiting in W1', 'Not waiting; last wait W12', 'No wait yet', 'Waiting in W3'],
        )

    def test_every_line_fits_the_screen(self):
        # 6 px per character at scale 1; the message margin is 16 px each side.
        for screen in self.screens:
            for line in screen:
                self.assertLessEqual(len(line) * 6 - 1, P.WIDTH - 2 * 16, line)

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

    def test_cause_and_fault_address_are_in_the_largest_type(self):
        # "Cause 0xNN" and "At 0x........" are the 5x7 font at 4 (28 px tall, 24 px a character); the rest is in
        # the 18 px face. Each fits across the screen, the widest address included.
        white = P.rgb888(0xF79E)
        for args in ((0x26, 0x8AB03D14, 0x8AB05A20, 0x00030003), (0x2B, 0xFFFFFFFF, 0xFFFFFFFF, 0x000C0003)):
            self.lib.ui_render_crash(self.fb, *args)
            rows = P.pixels(self.fb)
            for name, top, characters in (('cause', 30, 10), ('at', 82, 13)):
                lit = [
                    (x, y) for y in range(top, top + 28) for x in range(P.WIDTH) if rows[y][3 * x : 3 * x + 3] == white
                ]
                self.assertTrue(lit, name)
                self.assertGreaterEqual(max(y for _, y in lit) - min(y for _, y in lit), 20, name)  # tall glyphs
                self.assertLessEqual(max(x for x, _ in lit), 8 + characters * 24, name)

    def test_where_corner_is_small_and_top_right(self):
        # The code a wait past 500 ms paints over the screen: accent pixels only in the top-right corner box.
        self.lib.ui_render_text(self.fb, 0, 0, b'', 1)  # a blank screen
        plain = list(self.fb)
        self.lib.ui_render_where(self.fb, 12)
        changed = [
            (P.WIDTH - 1 - i // P.STRIDE, i % P.STRIDE) for i, (a, b) in enumerate(zip(plain, self.fb)) if a != b
        ]
        self.assertTrue(changed)
        self.assertGreaterEqual(min(x for x, _ in changed), P.WIDTH - 24)  # "W12": 17 px of text, 2 px each side
        self.assertLess(max(y for _, y in changed), 11)

    def test_where_paints_only_from_a_wait_with_the_screen(self):
        part = (ROOT / 'target/diag/where.hpp').read_text()
        self.assertIn('paint_ms = 500;', part)
        ui = (ROOT / 'target/ui/key_ui_where.ipp').read_text()
        wait = ui[ui.index('void where_wait() {') : ui.index('void where_leave(')]
        self.assertIn('if (!where_screen || where_shown) return;', wait)  # once, and only while the menu has it
        self.assertIn('in_interrupt()', wait)  # never from an interrupt (IPEND)
        self.assertIn(
            'bool in_interrupt() { return (word(0x1fc02108u) & 0x7fe0u) != 0; }',
            (ROOT / 'target/ui/key_ui.cpp').read_text(),
        )
        crash = (ROOT / 'target/ui/key_ui_crash.ipp').read_text()
        on, off = crash[crash.index('void crash_on() {') :], crash[crash.index('void crash_off() {') :]
        self.assertLess(on.index('where_screen = 1;'), on.index('\n}\n'))  # crash_on: the menu has the screen
        self.assertLess(off.index('where_screen = 0;'), off.index('\n}\n'))  # crash_off: before the hand-off
        display = (ROOT / 'target/ui/key_ui_display.ipp').read_text()
        self.assertLess(display.index('draw_screen(reinterpret_cast'), display.index('where_draw(reinterpret_cast'))
        self.assertIn('mods_frame) && !where_shown)', display)  # an unchanged progress screen still gets the code

    def test_every_blocking_wait_on_b_has_a_code(self):
        # Each code is set at exactly the waits it names; the USB log write never paints.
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
