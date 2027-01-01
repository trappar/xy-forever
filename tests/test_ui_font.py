"""The menu's font tables (scripts/gen/font_tables.py -> target/ui/font_data.ipp): every byte 0x40 | six bits (no
32-bit word of them looks like an address to the build's data audits), and each glyph's pixels inside the shared array."""

import re
import unittest
from pathlib import Path

from scripts.gen.font_tables import pixel_pool

ROOT = Path(__file__).resolve().parents[1]
FACES = ('body', 'small', 'tiny')


def arrays():
    text = (ROOT / 'target/ui/font_data.ipp').read_text()
    out = {}
    for name, size, body in re.findall(r'const uint8_t (\w+)\[(\d+)\] = \{(.*?)\};', text, re.S):
        values = [int(v, 16) for v in re.findall(r'0x[0-9a-f]{2}', body)]
        assert len(values) == int(size), name
        out[name] = values
    return out


class FontTablesTest(unittest.TestCase):
    def test_shared_pixels(self):
        # A contained glyph, a duplicate and two overlapping joins, in a different order from the final pixels.
        bitmaps = [b'CDEF', b'ABC', b'BCDE', b'DE', b'ABC', b'']
        self.assertEqual(pixel_pool(bitmaps), b'ABCDEF')

    def test_bytes_and_glyphs(self):
        tables = arrays()
        self.assertEqual(set(tables), {'font_pixels'} | {'font_%s_glyphs' % face for face in FACES})
        for name, values in tables.items():
            self.assertTrue(all(v & 0xC0 == 0x40 for v in values), name)
        pixels = tables['font_pixels']
        for face in FACES:
            glyphs = tables['font_%s_glyphs' % face]
            self.assertEqual(len(glyphs), 96 * 8)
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
