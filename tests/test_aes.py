import random
import unittest

import pytest
import xyf_hosttest
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes


@pytest.mark.gate
class NativeAesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native = xyf_hosttest.module('aes')

    def decrypt(self, key, data):
        return self.native.decrypt(key, data)

    def test_fips197_aes256_known_answer(self):
        self.assertEqual(
            self.decrypt(bytes(range(32)), bytes.fromhex('8ea2b7ca516745bfeafc49904b496089')),  # FIPS-197 C.3 vector
            bytes.fromhex('00112233445566778899aabbccddeeff'),  # FIPS-197 C.3 vector
        )

    def test_random_public_vectors_match_independent_openssl(self):
        rng = random.Random(197)
        for _ in range(30):
            key = rng.randbytes(32)
            clear = rng.randbytes(16)
            aes = Cipher(algorithms.AES(key), modes.ECB()).encryptor()
            encrypted = aes.update(clear) + aes.finalize()
            self.assertEqual(self.decrypt(key, encrypted), clear)

    def test_random_cbc_runs_match_independent_openssl(self):
        rng = random.Random(38)
        for _ in range(60):
            key, iv, blocks = rng.randbytes(32), rng.randbytes(16), rng.randrange(1, 70)
            clear = rng.randbytes(16 * blocks)
            aes = Cipher(algorithms.AES(key), modes.CBC(iv)).encryptor()
            encrypted = aes.update(clear) + aes.finalize()
            self.assertEqual(self.native.decrypt_cbc(key, iv, encrypted, rng.randrange(blocks + 1)), clear)
