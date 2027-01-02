"""The infinity mark's masks (scripts/gen/mark_mask.py) and the menu's shapes (menu_shapes.py): the generated
target/ui/mark_*.ipp and shapes.ipp are current, and the
curve is a smooth, even-width stroke filling its box (no bump at the crossing)."""

import importlib.util
import re
import unittest
from pathlib import Path

import packed

ROOT = Path(__file__).resolve().parents[1]


def generator(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / f'scripts/gen/{name}.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


M = generator('mark_mask')


class MarkMaskTest(unittest.TestCase):
    def test_shapes_are_current(self):
        menu = generator('menu_shapes')
        text = (ROOT / 'target/ui/shapes.ipp').read_text()
        # The file's own stream, as another zlib packs the same shapes into other bytes.
        stream = bytes(int(v, 16) for v in re.findall(r'0x[0-9a-f]{2}\b', text.split('shapes_deflated[')[1]))
        self.assertEqual(text, menu.source(stream), 'run: uv run scripts/gen/menu_shapes.py')
        self.assertEqual(packed.unpack(stream), menu.raw_bytes(), 'run: uv run scripts/gen/menu_shapes.py')
        self.assertFalse(packed.looks_like_address(stream))

        table, rows, pixels = menu.shape_tables()
        for shape, (w, h, start) in zip(menu.SHAPES.values(), table, strict=True):
            self.assertEqual((w, h), (shape.w, shape.h))
            for j, row in enumerate(shape.rows):
                at = rows[start + j]
                if w % 2:
                    self.assertEqual(pixels[at + w // 2] & 7, 0)  # unused pixel in the last pair
                decoded = [(pixels[at + i // 2] >> (0 if i % 2 else 3)) & 7 for i in range(w)]
                self.assertEqual(decoded, [int(7 * v + 0.5) for v in row])

    def test_packed_rows_preserve_the_coverage_and_data_tag(self):
        for size in M.MASKS.values():
            for row in M.alpha(*size):
                decoded = []
                for run in M.pack(row):
                    self.assertEqual(run & 0xC0, 0x40)
                    if run >= 0x60:
                        decoded.extend([0] * (run - 0x60 + 1))
                    elif run >= 0x50:
                        decoded.extend([15] * (run - 0x50 + 1))
                    else:
                        decoded.append(run - 0x40)
                self.assertEqual(decoded, row)

    def test_masks_are_current_and_fill_their_box(self):
        for name, (width, height, stroke) in M.MASKS.items():
            with self.subTest(name):
                self.assertEqual(M.path(name).read_text(), M.source(name), 'run: uv run scripts/gen/mark_mask.py')
                rows = M.alpha(width, height, stroke)
                lit = [(i, j) for j, row in enumerate(rows) for i, a in enumerate(row) if a]
                self.assertEqual(min(i for i, _ in lit), 0)
                self.assertEqual(max(i for i, _ in lit), width - 1)
                self.assertEqual(min(j for _, j in lit), 0)
                self.assertEqual(max(j for _, j in lit), height - 1)
                # The crossing: one run down the middle column, centred (two strokes through one point).
                middle = [rows[j][width // 2] for j in range(height)]
                run = [j for j, a in enumerate(middle) if a]
                self.assertEqual(run, list(range(run[0], run[-1] + 1)))
                self.assertEqual(run[0] + run[-1], height - 1)
                # Symmetric left to right and top to bottom.
                self.assertEqual(rows, [row[::-1] for row in rows])
                self.assertEqual(rows, rows[::-1])


if __name__ == '__main__':
    unittest.main()
