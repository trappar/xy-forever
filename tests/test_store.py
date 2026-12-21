"""XY Forever storage formats (docs/STORAGE.md): host-built device C++."""

import unittest

import xyf_hosttest


class StoreTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = xyf_hosttest.module('store')

    def test_ids(self):
        for good in (b'opxy-121', b'a', b'x' * 31, b'open_xy-2'):
            self.assertTrue(self.lib.valid_id(good), good)
        for bad in (b'', b'x' * 32, b'Upper', b'a/b', b'..', b'a b', b'\xc3\xa9'):
            self.assertFalse(self.lib.valid_id(bad), bad)


if __name__ == '__main__':
    unittest.main()
