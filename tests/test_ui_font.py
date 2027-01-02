"""The menu's font tables (scripts/gen/font_tables.py -> target/ui/font_data.ipp): one deflate stream without an address
the build's data audit refuses; unpacked, every byte is 0x40 | six bits and each glyph's pixels are inside the shared ones."""

import re
import unittest
from pathlib import Path

import packed
from font_tables import FACES, pixel_pool

ROOT = Path(__file__).resolve().parents[1]


def font_data():
    """(pixel bytes, all tables' bytes as the file says, its stream)"""
    text = (ROOT / 'target/ui/font_data.ipp').read_text()
    pixels, total = map(int, re.search(r'font_pixels_bytes = (\d+), font_data_bytes = (\d+);', text).groups())
    size, body = re.search(r'font_data_deflated\[(\d+)\] = \{(.*?)\};', text, re.S).groups()
    stream = bytes(int(v, 16) for v in re.findall(r'0x[0-9a-f]{2}', body))
    assert len(stream) == int(size)
    return pixels, total, stream


class FontTablesTest(unittest.TestCase):
    def test_shared_pixels(self):
        # A contained glyph, a duplicate and two overlapping joins, in a different order from the final pixels.
        bitmaps = [b'CDEF', b'ABC', b'BCDE', b'DE', b'ABC', b'']
        self.assertEqual(pixel_pool(bitmaps), b'ABCDEF')

    def test_bytes_and_glyphs(self):
        pixel_bytes, total, stream = font_data()
        self.assertFalse(packed.looks_like_address(stream))
        raw = packed.unpack(stream)
        tables = len(FACES) * 96 * 8
        self.assertEqual((len(raw), pixel_bytes), (total, total - tables))
        self.assertTrue(all(v & 0xC0 == 0x40 for v in raw))
        pixels = raw[tables:]
        for index, face in enumerate(FACES):
            glyphs = raw[index * 96 * 8 : (index + 1) * 96 * 8]
            for c in range(96):
                g = [v & 63 for v in glyphs[8 * c : 8 * c + 8]]
                w, h, at = g[0], g[1], g[5] | g[6] << 6 | g[7] << 12
                self.assertLessEqual(at + (w * h + 1) // 2, len(pixels), (face, c))
                self.assertGreater(g[4], 0, (face, chr(32 + c)))  # an advance
                if c == 0:  # space
                    self.assertEqual((w, h), (0, 0))
                    continue
                self.assertTrue(w and h, (face, chr(32 + c)))
                coverage = [(pixels[at + k // 2] >> (0 if k % 2 else 3)) & 7 for k in range(w * h)]
                for edge in (coverage[:w], coverage[-w:], coverage[::w], coverage[w - 1 :: w]):
                    self.assertTrue(any(edge), (face, chr(32 + c)))


if __name__ == '__main__':
    unittest.main()
