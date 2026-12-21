"""Report integrity and exact inner-OS mutation boundaries; no device execution."""

import os
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

import xyf_hosttest

from xyf_dev.build.build_formats import header
from xyf_dev.build.inner_image import (
    CARRY,
    END,
    HEAP_BASE,
    HEAP_BYTES,
    REPORTER,
    heap_record,
    inner_image,
    patches,
    verify_inner,
)
from xyf_dev.build.probe_report import decode, report_only_fixture

ROOT = Path(__file__).resolve().parents[1]


def synthetic_stock():
    records = [header(0x104, HEAP_BASE, HEAP_BYTES, 0)]
    for address, before, _ in patches():
        records.append(header(4, address, len(before), 0) + before)
    records.extend([header(4, 0x11A00000, 4, 0) + b'\0\0\0\0', header(0x8004, 0x11A00000, 0, 0)])
    body = b''.join(records)
    return header(0x5004, 0x11A00000, 0, len(body)) + body


class StorageProbeTests(unittest.TestCase):
    def test_census_file_round_trip(self):
        from xyf_dev.host.census import HEADER, MAGIC, parse, read

        words = [0] * 90
        words[:3] = [0x32525058, 1, 360]
        words[4:8] = [0, 1, 1, 1]
        words[11:15] = [0x53444358, 11, 0, 0]
        words[17] = 1  # role byte
        body = bytes(range(256)) * 4
        dump = bytearray(HEADER + 12 * 16) + body
        struct.pack_into('<3I', dump, HEADER, 0x11900000, len(body), HEADER + 12 * 16)
        struct.pack_into('<9I', dump, 0, MAGIC, 1, len(dump), 1, 1, 0, 5, 0, 0x88AA5588)
        struct.pack_into('<I', dump, 36, zlib.crc32(bytes(dump[HEADER:])))
        words[8] = len(dump)
        words[3] = zlib.crc32(struct.pack('<90I', *words))
        report, header, regions, raw = parse(struct.pack('<90I', *words) + bytes(dump))
        self.assertEqual(header['role'], 1)
        self.assertEqual(read(regions, raw, 0x11900004, 4), bytes([4, 5, 6, 7]))
        self.assertIsNone(read(regions, raw, 0x11A00000, 4))
        dump[HEADER + 12 * 16] ^= 1
        with self.assertRaisesRegex(ValueError, 'CRC'):
            parse(struct.pack('<90I', *words) + bytes(dump))

    def test_writer_fixture_decodes(self):
        result = decode(report_only_fixture())
        self.assertTrue(result['writer_fixture_matched'])
        self.assertEqual(result['diagnostic']['version'], 1)
        self.assertEqual(result['begin'], 'unavailable')
        self.assertEqual(result['heap_result'], 'unavailable')

    def test_report_only_inner_image_has_only_exact_fixture_carry_write(self):
        stock = synthetic_stock()
        reporter = bytes(500)
        fixture = report_only_fixture()
        inner = inner_image(stock, reporter, fixture)
        checked = verify_inner(stock, inner, reporter, fixture)
        self.assertTrue(checked['writer_fixture_loaded'])
        self.assertFalse(checked['carry_range_never_written'])
        self.assertTrue(checked['exact_stock_reconstruction'])
        with self.assertRaises(ValueError):
            verify_inner(stock, inner, reporter)
        damaged = bytearray(inner)
        damaged[-17] ^= 1
        with self.assertRaises(ValueError):
            verify_inner(stock, bytes(damaged), reporter, fixture)

    def test_exact_reconstruction_and_carry_exclusion(self):
        stock = synthetic_stock()
        reporter = b'\0' * 500
        inner = inner_image(stock, reporter)
        result = verify_inner(stock, inner, reporter)
        self.assertTrue(result['exact_stock_reconstruction'])
        self.assertTrue(result['carry_range_never_written'])
        mutated = bytearray(inner)
        at = heap_record(stock).offset
        mutated[at : at + 16] = header(0x104, HEAP_BASE, HEAP_BYTES, 0)
        with self.assertRaises(ValueError):
            verify_inner(stock, bytes(mutated), reporter)
        mutated = bytearray(inner)
        mutated[-16:] = header(0x8004, 0x11A00002, 0, 0)
        with self.assertRaises(ValueError):
            verify_inner(stock, bytes(mutated), reporter)

    def test_reserved_reporter_limit_and_stock_preimages(self):
        stock = synthetic_stock()
        for reporter in (b'', bytes(CARRY - REPORTER + 1)):
            with self.assertRaises(ValueError):
                inner_image(stock, reporter)
        damaged = bytearray(stock)
        damaged[-20] ^= 1
        with self.assertRaises(ValueError):
            verify_inner(stock, bytes(damaged), bytes(20))
        self.assertEqual(END - CARRY, 4096)

    def test_report_decoder_integrity(self):
        words = [0] * 90
        words[:3] = [0x32525058, 1, 360]
        words[7] = 1
        words[11:13] = [0x53444358, 11]
        words[17] = 1  # role byte

        def pack():
            words[3] = 0
            raw = struct.pack('<90I', *words)
            words[3] = zlib.crc32(raw)
            return struct.pack('<90I', *words)

        raw = pack()
        result = decode(raw)
        self.assertEqual((result['diagnostic']['version'], result['before']['role']), (11, 1))
        self.assertFalse(result['writer_fixture_matched'])
        for offset in range(len(raw)):
            damaged = bytearray(raw)
            damaged[offset] ^= 1
            with self.assertRaises(ValueError):
                decode(bytes(damaged))
        for offset, value in ((7, 2), (11, 0), (12, 2)):  # handoff flag, diagnostic magic, a version no build writes
            original = words[offset]
            words[offset] = value
            with self.assertRaisesRegex(ValueError, 'Diagnostic ABI'):
                decode(pack())
            words[offset] = original

    def test_native_report_accepts_the_report_only_fixture(self):
        # The C++ reader's checksum and fields (tests/native/storage_probe_record_test.cpp) agree with the writer's.
        rel = 'tests/native/storage_probe_record_test.cpp'
        xyf_hosttest.used(rel)
        with tempfile.TemporaryDirectory(prefix='xyf-probe-record-') as temporary:
            fixture = Path(temporary) / 'fixture.bin'
            fixture.write_bytes(report_only_fixture())
            run = subprocess.run(
                [
                    str(xyf_hosttest.DOCTEST),
                    '--source-file=*' + rel,
                    '--test-case=the report-only fixture',
                    '--no-skip',
                    '--no-intro',
                    '--no-version',
                ],
                capture_output=True,
                text=True,
                timeout=20,
                env=dict(os.environ, XYF_PROBE_FIXTURE=str(fixture)),
            )
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertRegex(run.stdout, r'test cases: +1 \| +1 passed')


if __name__ == '__main__':
    unittest.main()
