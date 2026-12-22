"""Census files (older builds' device reports): the decoder and its integrity checks."""

import struct
import unittest
import zlib

from xyf_dev.host.census import HEADER, MAGIC, REPORT, parse, read


class CensusReportTests(unittest.TestCase):
    def test_census_file_round_trip(self):
        body = bytes(range(256)) * 4
        dump = bytearray(HEADER + 12 * 16) + body
        struct.pack_into('<3I', dump, HEADER, 0x11900000, len(body), HEADER + 12 * 16)
        struct.pack_into('<9I', dump, 0, MAGIC, 1, len(dump), 1, 1, 0, 5, 0, 0x88AA5588)
        struct.pack_into('<I', dump, 36, zlib.crc32(bytes(dump[HEADER:])))
        header, regions, raw = parse(bytes(REPORT) + bytes(dump))
        self.assertEqual(header['role'], 1)
        self.assertEqual(read(regions, raw, 0x11900004, 4), bytes([4, 5, 6, 7]))
        self.assertIsNone(read(regions, raw, 0x11A00000, 4))
        dump[HEADER + 12 * 16] ^= 1
        with self.assertRaisesRegex(ValueError, 'CRC'):
            parse(bytes(REPORT) + bytes(dump))


if __name__ == '__main__':
    unittest.main()
