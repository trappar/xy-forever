"""Census files (older builds' device reports): the decoder and its integrity checks."""

import struct
import unittest
import zlib

from xyf_dev.host.census import HEADER, MAGIC, parse, read
from xyf_dev.host.probe_report import decode


class CensusReportTests(unittest.TestCase):
    def test_census_file_round_trip(self):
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
        for offset in range(len(raw)):
            damaged = bytearray(raw)
            damaged[offset] ^= 1
            with self.assertRaises(ValueError):
                decode(bytes(damaged))
        for offset, value in ((7, 2), (11, 0), (12, 1)):  # handoff flag, diagnostic magic, version
            original = words[offset]
            words[offset] = value
            with self.assertRaisesRegex(ValueError, 'Diagnostic ABI'):
                decode(pack())
            words[offset] = original


if __name__ == '__main__':
    unittest.main()
