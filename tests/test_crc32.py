"""Table CRC-32 matches zlib (host build of the device C++)."""

import random
import unittest
import zlib
from pathlib import Path

import pytest
import xyf_hosttest

from xyf_dev.paths import STOCK_121

ROOT = Path(__file__).resolve().parents[1]


@pytest.mark.gate
class Crc32Test(unittest.TestCase):
    def test_matches_zlib_including_chaining(self):
        crc = xyf_hosttest.module('crc32')
        for name in ('update', 'update_volatile'):
            f = getattr(crc, name)
            rng = random.Random(3)
            for size in (0, 1, 7, 255, 4096, 100003):
                data = bytes(rng.getrandbits(8) for _ in range(size))
                self.assertEqual(f(0, data), zlib.crc32(data), (name, size))
                split = size // 3
                self.assertEqual(f(f(0, data[:split]), data[split:]), zlib.crc32(data))
            self.assertEqual(f(0, b'123456789'), 0xCBF43926)
            # The cold adapter now shares this implementation for full images.
            # Check a real image, an unaligned slice, and corruption at each end.
            stock = STOCK_121 / 'os.ldr'
            image = stock.read_bytes() if stock.is_file() else bytes(range(256)) * 9500
            for sample in (image, image[1:-1], bytes([image[0] ^ 1]) + image[1:], image[:-1] + bytes([image[-1] ^ 1])):
                self.assertEqual(f(0, sample), zlib.crc32(sample))

    def test_tables(self):
        """Table n: one byte, then n zero bytes, on an empty register (zlib's start value inverts it)."""
        crc = xyf_hosttest.module('crc32')
        for zeros in range(4):
            for byte in range(256):
                wanted = zlib.crc32(bytes([byte, *bytes(zeros)]), 0xFFFFFFFF) ^ 0xFFFFFFFF
                self.assertEqual(crc.entry(256 * zeros + byte), wanted, (zeros, byte))


if __name__ == '__main__':
    unittest.main()


@pytest.mark.gate
class WordCrcAlignmentTest(unittest.TestCase):
    """The CRC reads aligned input a word at a time: every start offset and length must agree with zlib (the zip CRC
    runs on the same table)."""

    def test_every_alignment(self):
        crc = xyf_hosttest.module('crc32')
        functions = [lambda d, o: crc.update(0, d, o), lambda d, o: crc.update_volatile(0, d, o), crc.zip]
        rng = random.Random(77)
        data = bytes(rng.getrandbits(8) for _ in range(5000))
        for offset in range(4):
            for length in (*range(36), 63, 64, 65, 4999, 5000):
                for f in functions:
                    self.assertEqual(f(data[:length], offset), zlib.crc32(data[:length]), (offset, length))
