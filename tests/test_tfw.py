import hashlib
import random
import struct
import unittest
import zlib

import pytest
import xyf_hosttest
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

from xy_forever import tfw_parts

KEY = bytes(range(32))  # Public synthetic test vector, not a device key.
IV = bytes(range(16))


def encrypted(clear):
    """The fixture already includes the padding. Encrypt in process, including for each new simulator archive."""
    aes = Cipher(algorithms.AES(KEY), modes.CBC(IV)).encryptor()
    return aes.update(clear) + aes.finalize()


def container(payload, *, short=False, index=0, filename=b'firmware.zip', sku=0x84001, bad_padding=False):
    base = 0x40 if short else 0x80
    clear = filename.ljust(256, b'\0') + payload
    if index == 0xFE:
        cipher = clear
    else:
        padding = 16 - len(payload) % 16
        clear += bytes([0 if bad_padding else padding]) * padding
        cipher = encrypted(bytes(clear))
    header = bytearray(base + 0x300)
    if not short:
        header[:4] = bytes.fromhex('babecafe')
    header[base - 0x40 : base - 0x3C] = bytes.fromhex('beefcafe')
    header[base + 4] = index
    header[base + 0x70 : base + 0x80] = IV
    struct.pack_into('<I4sHHI4HI', header, base + 0x80, len(payload), b'TESG', 1, 1, sku, 1, 2, 1, 0, len(cipher))
    header[base + 0x9C : base + 0xBC] = hashlib.sha256(cipher).digest()
    return bytes(header) + cipher


def test_package_in_parts_layout():
    source = bytes(range(256)) * 32
    parts = [(0, 0x480), (2000, 320), (8190, 2)]
    body = source[:0x480] + source[2000:2320] + source[-2:]
    trailer = struct.pack('<9I', 0, 0x480, 2000, 320, 8190, 2, 0x54505958, 3, len(source))
    assert tfw_parts.join(source, parts) == body + trailer + struct.pack('<I', zlib.crc32(trailer))


@pytest.mark.gate
class NativeTfwTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = xyf_hosttest.module('tfw')

    def read(self, source, offset, count, key=KEY):
        return self.lib.read(source, key, offset, count)

    def test_both_wrappers_and_continuous_cbc_across_filename_and_random_reads(self):
        rng = random.Random(84001)
        for short in (False, True):
            for size in (1, 15, 16, 17, 511, 512, 513, 8191):
                payload = rng.randbytes(size)
                source = container(payload, short=short)
                for offset, count in ((0, size), (size - 1, 1), (0, 0), (min(9, size), max(0, size - min(9, size)))):
                    with self.subTest(short=short, size=size, offset=offset):
                        status, data, index, calls = self.read(source, offset, count)
                        self.assertEqual(status, 0)
                        self.assertEqual(data, payload[offset : offset + count])
                        self.assertEqual((index, calls), (0, 1))

    def test_index_one_uses_provider_without_embedded_keys(self):
        source = container(b'PK test', index=1)
        self.assertEqual(self.read(source, 0, 7), (0, b'PK test', 1, 1))

    def test_a_package_in_parts_is_refused_by_its_size(self):
        """As by a firmware that does not know them (tfw_parts.hpp)."""
        source = container(random.Random(2).randbytes(4000))
        parts = tfw_parts.join(source, [(0, 0x480), (len(source) - 512, 512)])
        self.assertEqual(self.read(parts, 0, 2)[0], 4)

    def test_corruption_wrong_key_and_out_of_bounds_fail(self):
        source = container(b'PK' + bytes(range(200)))
        damaged = bytearray(source)
        damaged[-20] ^= 1
        self.assertEqual(self.read(bytes(damaged), 0, 2)[0], 6)
        self.assertNotEqual(self.read(source, 0, 2, key=bytes(32))[0], 0)
        self.assertEqual(self.read(source, 202, 1)[0], 100)
        self.assertEqual(self.read(source, 0, 2, key=None)[0], 7)
        self.assertEqual(self.read(container(b'data', bad_padding=True), 0, 1)[0], 8)

    def test_malformed_manifest_sku_filename_padding_and_truncation_fail(self):
        variants = [
            container(b'data', sku=123),
            container(b'data', filename=b'../evil.zip'),
            container(b'data', filename=b'no-zip-extension'),
        ]
        source = container(b'data')
        for at, value in ((0x104, ord('X')), (0x108, 2), (0x118, 0)):
            changed = bytearray(source)
            changed[at] = value
            variants.append(bytes(changed))
        variants.extend((source[:-1], source[:300], b'unknown file'))
        for damaged in variants:
            with self.subTest(size=len(damaged)):
                self.assertNotEqual(self.read(damaged, 0, 1)[0], 0)
