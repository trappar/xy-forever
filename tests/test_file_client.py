"""B's timed file client (file_client.cpp): the six admitted stock calls, their
scope and CRC spans, the request bounds, the removed stock client. Behaviour (silent, slow, lossy
A): tests/test_simulator.py. No device execution."""

import struct
import unittest
import zlib
from pathlib import Path

import xyf_hosttest
from source_text import unit_text, usb_menu_text

from xy_forever import usb_proto_ids as ids
from xyf_dev.build import xyf_build as B
from xyf_dev.build.build_modules import target_file
from xyf_dev.paths import STOCK_121

ROOT = Path(__file__).resolve().parents[1]

APPROVED_B = {'889f8d22', '889f6c5c', '889f8c10', '889f8e36', '889f88ac'}  # changes need the developer's explicit yes
APPROVED_A = {'889fa834'}
APPROVED_A_FIND = {'889fa2be'}  # #6: the final-link guard's lookup, that one caller only


class AllowlistTest(unittest.TestCase):
    def test_exactly_the_approved_calls(self):
        self.assertEqual(B.FILE_CLIENT_CALLS, APPROVED_B)
        self.assertEqual(B.A_RENAME_CALLS, APPROVED_A)
        self.assertEqual((B.A_FIND_CALLS, B.A_FIND_CALLERS), (APPROVED_A_FIND, ('24final_link_reaches_inbox',)))
        self.assertFalse(APPROVED_A_FIND & B.FORBIDDEN_TARGETS)
        self.assertFalse((APPROVED_A | APPROVED_B) & B.FORBIDDEN_TARGETS)
        self.assertLessEqual({'889f869e', '889f7b12'}, B.FORBIDDEN_TARGETS)  # the unbounded stock RPC

    def test_the_stock_client_is_gone_from_b(self):
        self.assertEqual(len(B.REMOVED_CLIENT_CALLS), 12)
        for name in ('CLIENT_CALLS', 'MTP_TEST_CALLS', 'FILE_WRITE_CALLS'):
            self.assertFalse(hasattr(B, name), name)
        # Only a's marker check keeps three of them (open, close, stat), scoped to a's functions.
        allowed = (
            B.KEY_UI_CALLS
            | B.PEER_CALLS
            | B.STORAGE_CALLS
            | B.SERVER_CALLS
            | B.A_MARKER_CALLS
            | B.A_RENAME_CALLS
            | B.USB_CALLS
            | B.FILE_CLIENT_CALLS
            | B.MTP_CALLS
        )
        self.assertEqual(allowed & B.REMOVED_CLIENT_CALLS, B.A_MARKER_CALLS)
        self.assertEqual(B.A_MARKER_CALLS, {'889f3516', '889f3b50', '889f285a'})
        for name in ('usb_menu', 'file_client.cpp', 'file_boot.cpp', 'menu_link.cpp'):
            text = usb_menu_text() if name == 'usb_menu' else unit_text(target_file(ROOT, name))
            for call in B.REMOVED_CLIENT_CALLS:
                self.assertNotIn('0x%su' % call, text, (name, call))

    def test_scopes(self):
        src = (ROOT / 'xyf_dev/build/xyf_build.py').read_text()
        for line in (
            "check_scoped_calls(raw, FILE_CLIENT_CALLS, '11file_client', ('11file_client',), 'File client')",
            "check_scoped_calls(raw, A_RENAME_CALLS, '14storage_server6a_side', ('14storage_server',), 'Rename')",
            "raw, A_FIND_CALLS, '14storage_server6a_side', (*A_FIND_CALLERS, 'hardlink_lookup'), 'Final-link lookup'",
            "check_scoped_calls(raw, A_MARKER_CALLS - SERVER_CALLS, '14storage_server6a_side', A_MARKER_CALLERS,",
        ):
            self.assertIn(line, src)
        server = ''.join(
            target_file(ROOT, n).read_text()
            for n in ('storage_server.cpp', 'storage_server_engine.ipp', 'storage_server_marker.ipp')
        )
        for name in ('bool stat_into(', 'void restore_marker(', 'void close_handles('):
            self.assertIn('__attribute__((noinline)) ' + name, server)
        client = unit_text(ROOT / 'target/link/file_client.cpp')
        for call in APPROVED_B:
            self.assertEqual(client.count('stock<0x%su' % call), 1, call)  # one call site each
        self.assertNotIn('guard_pause', client)

    def test_scope_audit_ignores_only_an_overwritten_half_annotation(self):
        from xyf_dev.build.otp_audit import ModuleListing

        listing = """8ab09e38 <lookup>:
8ab09f00 <stale>:
8ab09f00: P2.H = 0x8ab0; /* P2=0x8ab09e38 <lookup> */
8ab09f04: P2.L = 0x9f40; /* P2=0x8ab09f40 <creator> */
8ab09f08: CALL (P2);
8ab09f10 <actual>:
8ab09f10: P2.H = 0x8ab0; /* P2=0x8ab09e38 <lookup> */
8ab09f14: CALL (P2);
8ab09f20 <direct>:
8ab09f20: CALL 0x8ab09e38 <lookup>;
8ab09f40 <creator>:
"""
        module = ModuleListing(listing)
        self.assertEqual(module.referencing_symbols('lookup'), {'actual', 'direct'})
        self.assertEqual(module.referencing_symbols('creator'), {'stale'})

    def test_path_copied_only_after_the_slot_is_claimed(self):
        # a request left out past its bound points at path_buffer, and the stock driver reads
        # it only when it sends: no caller may write it before claim() succeeded.
        client = unit_text(ROOT / 'target/link/file_client.cpp')
        for name in ('Reply path_request(', 'Reply query('):
            body = client[client.index(name) :]
            body = body[: body.index('\n}\n')]
            self.assertIn('place(path);', body, name)
            self.assertLess(body.index('claim(session, why, op)'), body.index('place(path);'), name)

    def test_spans(self):
        client = B.client_spans()
        self.assertTrue(set(map(tuple, client)) <= set(map(tuple, B.peer_spans())))
        for call in APPROVED_B:
            self.assertTrue(any(a <= int(call, 16) < a + n for a, n, _ in client), call)
        for call in APPROVED_A:
            self.assertTrue(any(a <= int(call, 16) < a + n for a, n, _ in B.server_spans()), call)
        boot = STOCK_121 / 'bootloader.ldr'
        if not boot.exists():
            self.skipTest('private bootloader absent')
        from xyf_dev.build.build_formats import Firmware

        firmware = Firmware(boot.read_bytes())
        for address, length, crc in client:
            self.assertEqual(zlib.crc32(firmware.read(address, length)), crc, hex(address))


class BoundsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = xyf_hosttest.module('file_client')

    def test_bounds(self):
        short, long = self.lib.request_ms(), self.lib.change_ms()
        self.assertEqual((short, long), (5000, 45000))  # 5 s; 45 s (a read-write mount took 16.85 s)
        for op, argument in ((8, 0), (9, 0), (0x25, 0), (0x26, 0), (0x27, 0), (0x2B, 0), (0x2D, 3), (0x29, 0x8301)):
            self.assertEqual(self.lib.bound_ms(op, argument), long, hex(op))
        for op, argument in ((0x29, 0), (0x2A, 0), (0x2C, 3), (0x2E, 0), (0x2F, 0), (0x30, 0), (0x22, 0), (0x23, 0)):
            self.assertEqual(self.lib.bound_ms(op, argument), short, hex(op))
        # file.rename's rename_to opens the write window and renames (long), as rename_over and rename_upload;
        # rename_from only keeps it.
        for argument in (0x4F544E52, 0x4F545052, 0x54555052):
            self.assertEqual(self.lib.bound_ms(0x21, argument), long, hex(argument))
        for argument in (0x52464E52, 0, 4):
            self.assertEqual(self.lib.bound_ms(0x21, argument), short, hex(argument))
        boot = (ROOT / 'target/boot/boot.hpp').read_text()
        self.assertIn('static const uint32_t lost_ms = 60000;', boot)  # > the longest bound and a's 25 s alone reset

    def test_status(self):
        self.assertEqual(self.lib.status(1), ids.S_REFUSED)  # refused: never sent
        for outcome in (2, 3, 4):  # link, busy, lost
            self.assertEqual(self.lib.status(outcome), ids.S_LINK)

    def test_change_status(self):
        # A's yaffs error numbers (1.2.1 listing 889fa4b0): ENOENT 2, A's policy EACCES 13, ENOTEMPTY 93.
        for error, status in (
            (2, ids.S_NOT_FOUND),
            (13, ids.S_REFUSED),
            (93, ids.S_STATE),
            (17, ids.S_STORAGE),
            (20, ids.S_STORAGE),
            (21, ids.S_STORAGE),
            (30, ids.S_STORAGE),
            (0, ids.S_STORAGE),
        ):
            self.assertEqual(self.lib.change_status(error), status, error)
        # file.rename: A's EEXIST (the target exists: refused before the stock rename) is state.
        for error, status in (
            (17, ids.S_STATE),
            (2, ids.S_NOT_FOUND),
            (13, ids.S_REFUSED),
            (93, ids.S_STATE),
            (22, ids.S_STORAGE),
            (5, ids.S_STORAGE),
            (0, ids.S_STORAGE),
        ):
            self.assertEqual(self.lib.rename_status(error), status, error)

    def entry(self, name, kind, have=None, room=300):
        dirent = bytearray(0x10C)
        dirent[10] = kind
        dirent[11 : 11 + len(name)] = name
        record = bytearray(0x34)
        if have:
            record[8:12] = struct.pack('<I', have[0])
            record[0x1C:0x20] = struct.pack('<I', have[1])
        return self.lib.list_entry(bytes(dirent), bool(have), bytes(record), room)

    def test_list_entry(self):
        name = 'caf\u00e9.txt'.encode('utf-8')
        self.assertEqual(self.entry(name, 8, (0x81A4, 1234)), b'\x00' + struct.pack('<I', 1234) + b'\x09' + name)
        self.assertEqual(self.entry(b'sub', 8, (0x41ED, 2048)), b'\x01' + bytes(4) + b'\x03sub')  # stat decides
        self.assertEqual(self.entry(b'sub', 4), b'\x01' + bytes(4) + b'\x03sub')  # no stat: d_type
        self.assertEqual(self.entry(b'link', 10, (0xA1FF, 9))[0], 2)
        self.assertEqual(self.entry(b'link', 10, (0x41ED, 0))[0], 2)  # a link to a folder: never a folder
        self.assertEqual(self.entry(b'f', 8)[:5], b'\x00' + bytes(4))  # no stat: no size
        self.assertEqual(len(self.entry(b'x' * 300, 8)), 6 + 255)  # names stop at 255
        self.assertEqual(self.entry(b'abc', 8, room=8), b'')  # 9 B do not fit
        self.assertEqual(len(self.entry(b'abc', 8, room=9)), 9)

    def test_readdir_result(self):
        # stock 889f6c02 answers A's dirent address (build 165 took only 1 as an entry: every
        # device folder listed empty), 0 at the end; A's refusal -1 (storage_server).
        entry, end, error = 0, 1, 2
        for value in (0x8806F9A4 - (1 << 32), 0x0804F700, 1, 0x7FFFFFFF, -2):
            self.assertEqual(self.lib.readdir_result(value), entry, hex(value))
        self.assertEqual(self.lib.readdir_result(0), end)
        self.assertEqual(self.lib.readdir_result(-1), error)
        # Both B file-client walks that read one entry at a time use it: rename depth and native metadata name lookup.
        client = unit_text(ROOT / 'target/link/file_client.cpp')
        self.assertEqual(client.count(' = readdir('), 2)
        self.assertEqual(client.count('readdir_result(r.value)'), client.count(' = readdir('))

    def test_child_path(self):
        for folder, name, want in (
            (b'/yaffs2', b'a', b'/yaffs2/a'),
            (b'/yaffs2/', b'a', b'/yaffs2/a'),
            (b'/yaffs2/x', b'b c', b'/yaffs2/x/b c'),
        ):
            self.assertEqual(self.lib.child_path(folder, name), want)
        self.assertEqual(len(self.lib.child_path(b'/yaffs2/' + b'd' * 220, b'n' * 10)), 239)  # 239 B + NUL
        self.assertIsNone(self.lib.child_path(b'/yaffs2/' + b'd' * 220, b'n' * 11))

    def test_fat_temp_path(self):
        """A /fat32 write's temporary file sits in its target's folder; never the target itself (FAT names ignore
        ASCII case), and only when it fits."""
        t = self.lib.fat_temp_path
        self.assertEqual(t(b'/fat32/projects/workspace.xy', b'.xyf-write'), b'/fat32/projects/.xyf-write')
        self.assertEqual(t(b'/fat32/a.bin', b'.xyf-write'), b'/fat32/.xyf-write')
        self.assertEqual(t(b'/fat32/x/.xyf-writer', b'.xyf-write'), b'/fat32/x/.xyf-write')
        for target in (b'/fat32/x/.xyf-write', b'/fat32/x/.XYF-Write', b'/fat32/x/', b''):
            self.assertIsNone(t(target, b'.xyf-write'), target)
        self.assertEqual(len(t(b'/fat32/' + b'd' * 221 + b'/a', b'.xyf-write')), 239)  # 239 B + NUL
        self.assertIsNone(t(b'/fat32/' + b'd' * 222 + b'/a', b'.xyf-write'))


if __name__ == '__main__':
    unittest.main()
