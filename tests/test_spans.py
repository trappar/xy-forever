"""The CRC span tables of the stock code we call: none reads L1 instruction memory, every call lies inside a span, and
each matches the stock bootloader when the private file is here (xyf_build.check_spans, which each build runs too)."""

import unittest

from xyf_dev.build import xyf_build as B
from xyf_dev.paths import STOCK_121


class SpansTest(unittest.TestCase):
    def test_every_table(self):
        path = STOCK_121 / 'bootloader.ldr'
        boot = path.read_bytes() if path.exists() else None
        for check in (
            B.check_write_spans,
            B.check_key_ui_spans,
            B.check_peer_spans,
            B.check_server_spans,
            B.check_fat_spans,
            B.check_client_spans,
            B.check_usb_spans,
            B.check_mtp_spans,
        ):
            with self.subTest(check=check.__name__):
                check(boot)


if __name__ == '__main__':
    unittest.main()
