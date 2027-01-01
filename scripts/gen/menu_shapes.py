"""The menu's small shapes and dot pictures: target/ui/shapes.ipp (included in frame.cpp). The shapes are drawn here as
the design describes them (rounded boxes and lines, 4 x 4 samples a pixel) and kept as coverage, two pixels a byte;
Home's logo mark is the logo's, averaged down, and the tutorial's drawing of the OP-XY
is a table of op_xy.svg's circles and boxes. The pictures of empty pages and messages are a quarter of their dots.
Usage: uv run scripts/gen/menu_shapes.py (tests/test_ui_mark.py checks the file is current)."""

import itertools
import math
import xml.etree.ElementTree as ET
from pathlib import Path

import mark_mask

ROOT = Path(__file__).resolve().parents[2]
PATH = ROOT / 'target/ui/shapes.ipp'
SAMPLES = [((a + 0.5) / 4, (b + 0.5) / 4) for a in range(4) for b in range(4)]


class Shape:
    """Coverage 0..1 of w x h pixels; each drawing call covers (v 1) or clears (v 0)."""

    def __init__(self, w, h):
        self.w, self.h, self.rows = w, h, [[0.0] * w for _ in range(h)]

    def put(self, x, y, v, a):
        if a and 0 <= x < self.w and 0 <= y < self.h:
            self.rows[y][x] = self.rows[y][x] * (1 - a) + v * a

    def rect(self, x, y, w, h, v=1):
        for j in range(h):
            for i in range(w):
                self.put(x + i, y + j, v, 1)
        return self

    def round(self, x, y, w, h, r, v=1):
        for j in range(h):
            for i in range(w):
                n = 0
                for u, t in SAMPLES:
                    dx = max(r - i - u, 0, i + u - (w - r))
                    dy = max(r - j - t, 0, j + t - (h - r))
                    n += dx * dx + dy * dy <= r * r
                self.put(x + i, y + j, v, n / 16)
        return self

    def outline(self, x, y, w, h, r):
        return self.round(x, y, w, h, r).round(x + 1, y + 1, w - 2, h - 2, r - 1, 0)

    def line(self, points, width, v=1):
        for y in range(self.h):
            for x in range(self.w):
                n = 0
                for u, t in SAMPLES:
                    for (px, py), (qx, qy) in itertools.pairwise(points):
                        k = ((x + u - px) * (qx - px) + (y + t - py) * (qy - py)) / ((qx - px) ** 2 + (qy - py) ** 2)
                        k = min(1, max(0, k))
                        if math.hypot(x + u - px - k * (qx - px), y + t - py - k * (qy - py)) <= width / 2:
                            n += 1
                            break
                self.put(x, y, v, n / 16)
        return self


def logo():
    big = mark_mask.alpha(*mark_mask.MASKS['logo'])
    s = Shape(50, 28)
    for j in range(28):
        for i in range(50):
            s.rows[j][i] = sum(big[int((j + v) * 35 / 28)][int((i + u) * 63 / 50)] for u, v in SAMPLES) / 240
    return s


def firmware():  # a chip
    s = Shape(17, 17).outline(2, 2, 13, 13, 2.5).round(6, 6, 5, 5, 1)
    for i in (5, 8, 11):
        s.rect(i, 0, 1, 2).rect(i, 15, 1, 2).rect(0, i, 2, 1).rect(15, i, 2, 1)
    return s


def packs():  # a waveform
    s = Shape(17, 17)
    for i, h in enumerate((5, 11, 17, 9, 13, 5)):
        s.round(i * 3, (17 - h) >> 1, 2, h, 1)
    return s


def mods():  # blocks, and a plus
    s = Shape(17, 17).outline(0, 0, 7, 7, 2).outline(9, 0, 7, 7, 2).outline(0, 9, 7, 7, 2)
    return s.rect(12, 10, 1, 7).rect(9, 13, 7, 1)


def sliders():
    s = Shape(17, 17)
    for i, k in ((3, 11), (8, 4), (13, 9)):
        s.rect(0, i, 17, 1).round(k - 2, i - 2, 5, 5, 1, 0).round(k - 1, i - 2, 4, 5, 1.5)
    return s


def mark(r, on):  # a box (r 3.5) or a ring (r 7.5), filled or empty
    s = Shape(15, 15)
    return s.round(0, 0, 15, 15, r) if on else s.outline(0, 0, 15, 15, r)


CHECK = [(3.6, 7.8), (6.4, 10.6), (11.6, 4.6)]
SHAPES = {
    'logo': logo(),
    'firmware': firmware(),
    'packs': packs(),
    'mods': mods(),
    'settings': sliders(),
    'box': mark(3.5, False),
    'box_on': mark(3.5, True).line(CHECK, 2, 0),
    'ring': mark(7.5, False),
    'ring_on': mark(7.5, True).round(4, 4, 7, 7, 3.5, 0),
    'bad': mark(3.5, False).rect(7, 3, 2, 6).rect(7, 11, 2, 2),
    'bad_ring': mark(7.5, False).rect(7, 3, 2, 6).rect(7, 11, 2, 2),
    'bad_on': mark(3, True).rect(7, 3, 2, 6, 0).rect(7, 11, 2, 2, 0),
    'x': Shape(15, 15).line([(3, 3), (12, 12)], 1.8).line([(12, 3), (3, 12)], 1.8),
    'check': Shape(15, 13).line([(1, 6.5), (5.2, 10.7), (13, 2)], 2.1),
    'arrow': Shape(14, 11).line([(1, 5), (13, 5)], 1.4).line([(9, 1), (13.3, 5), (9, 9)], 1.4),
    'chevron': Shape(6, 11).line([(1, 1), (5, 5), (1, 9)], 1.4),
}

WAVE = [1, 0.55, 0.85, 0.4, 0.95, 0.6, 0.75, 0.35, 0.9, 0.5, 0.7, 0.3, 0.8, 0.45, 0.6]


def wave_dot(u, v):  # u, v: dots from the middle
    f = 1 - u / 30
    if (29 + u) % 2 == 0:
        return 0 if v else 0.3 * f
    return f**1.1 * (1 - v * 0.07) if v <= math.floor(5 * f**0.7 * WAVE[u >> 1] + 0.5) else 0


def block_dot(u, v):  # a plus between blocks
    x = 29 + u
    k = (x - 26) // 9
    a = x - 26 - k * 9
    side, edge = a in (0, 6), v == 3
    if a > 6 or v > 3 or k > 2 or (side and edge):
        return 0
    if not k:
        return 1 if (a == 3 and not edge) or (v == 0 and not side) else 0
    return (0.75 if k == 1 else 0.36) * (1 if side or edge else 0.3)


def chip_dot(u, v):  # a chip with its traces
    if u <= 5 and v <= 4:
        return 0 if u == 5 and v == 4 else 1 if u == 5 or v == 4 or (u <= 2 and v <= 1) else 0
    return max(0, 0.75 * (1 - (u - 6) / (14 if v else 23))) if u > 5 and v in (0, 2) else 0


PICTURES = {'packs': wave_dot, 'mods': block_dot, 'firmware': chip_dot}


DRAWING = ROOT / 'scripts/gen/op_xy.svg'
SCALE = 0.24  # px a unit of the drawing


def device():
    """The OP-XY of the tutorial's pages: middles in 1/16 px, the ones that are lit first; whole px for what has edges."""
    svg = {e.get('id'): e for e in ET.parse(DRAWING).iter()}

    def sixteenths(v):
        return math.floor(float(v) * SCALE * 16 + 0.5)

    def middles(name, first=()):
        found = sorted(svg[name], key=lambda e: first.index(e.get('id')) if e.get('id') in first else len(first))
        return ', '.join('{%d, %d}' % (sixteenths(e.get('cx')), sixteenths(e.get('cy'))) for e in found), found

    def box(e):
        return [math.floor(float(e.get(k)) * SCALE + 0.5) for k in ('x', 'y', 'width', 'height')]

    keys, key = middles('keys', ('play', 'm1', 'm2', 'm3', 'm4'))
    knobs, knob = middles('knobs')
    white = [box(e) for e in svg['white']]
    x, y = (math.floor(float(v) * SCALE + 0.5) for v in svg['switch'].get('d')[1:].split())
    return (
        '// The OP-XY (scripts/gen/op_xy.svg), %d px a 100 units: its middles in 1/16 px (keys: PLAY, m1 to m4, the rest),\n'
        '// the left edges of its white keys, the boxes of its body and screen and the switch in px.\n'
        'const uint16_t device_keys[%d][2] = {\n    %s\n};\n'
        'const uint16_t device_knobs[%d][2] = {%s};\n'
        'const uint8_t device_white[%d] = {%s};\n'
        'const int device_key_r = %d, device_knob_r = %d, device_white_y = %d, device_white_h = %d;\n'
        'const uint8_t device_body[4] = {%s}, device_screen[4] = {%s}, device_switch[2] = {%d, %d};\n'
    ) % (
        SCALE * 100, len(key), keys, len(knob), knobs, len(white), ', '.join(str(w[0]) for w in white),
        sixteenths(key[0].get('r')), sixteenths(knob[0].get('r')), white[0][1], white[0][3],
        ', '.join(map(str, box(svg['body']))), ', '.join(map(str, box(svg['screen']))), x, y,
    )  # fmt: skip


def bytes_text(data):
    lines = [', '.join('0x%02x' % b for b in data[i : i + 16]) for i in range(0, len(data), 16)]
    return ',\n    '.join(lines)


def shape_tables():
    table, rows, data = [], [], bytearray()
    for shape in SHAPES.values():
        table.append((shape.w, shape.h, len(rows)))
        for row in shape.rows:
            pixels = [math.floor(7 * v + 0.5) for v in row] + [0]  # pad an odd width
            packed = bytes(0x40 | pixels[i] << 3 | pixels[i + 1] for i in range(0, shape.w, 2))
            at = data.find(packed)  # reuse any matching run, even a shorter row within a longer one
            if at < 0:
                at = len(data)
                data.extend(packed)
            rows.append(at)
    return table, rows, data


def source():
    table, rows, data = shape_tables()
    rest = [math.floor(63 * 0.13 * max(0.35, 1 - max(0, u - 14) / 20) + 0.5) for u in range(30)]
    dots = [0x40 | math.floor(63 * p(u, v) + 0.5) for p in PICTURES.values() for v in range(6) for u in range(30)]
    return (
        '// Generated by scripts/gen/menu_shapes.py (uv run scripts/gen/menu_shapes.py): do not edit.\n'
        '// Shapes (frame.hpp Shape order): width, height, first row. Each row gives a byte offset into shape_pixels.\n'
        '// Two pixels a byte: 0x40 | coverage (0..7) << 3 | the next. Dot pictures (packs, mods, firmware): 0x40 | 0..63,\n'
        '// 6 rows x 30 dots from the middle out, and what a dark dot has. Included in place.\n'
        '// clang-format off\n'
        'const uint16_t shape_table[%d][3] = {\n    %s\n};\n'
        'const uint16_t shape_rows[%d] = {\n    %s\n};\n'
        'const uint8_t shape_pixels[%d] = {\n    %s\n};\n'
        'const uint8_t picture_dots[%d] = {\n    %s\n};\n'
        'const uint8_t picture_rest[30] = {\n    %s\n};\n'
        '%s'
        '// clang-format on\n'
        % (
            len(table), ', '.join('{%d, %d, %d}' % t for t in table), len(rows), bytes_text(rows),
            len(data), bytes_text(data), len(dots), bytes_text(dots),
            bytes_text([0x40 | v for v in rest]), device(),
        )
    )  # fmt: skip


def main():
    PATH.write_text(source())
    print(PATH)


if __name__ == '__main__':
    main()
