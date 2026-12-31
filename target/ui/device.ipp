// Part of frame.cpp: the OP-XY from above, 233 x 83 px in its real proportions, from the tables of scripts/gen/op_xy.svg
// (shapes.ipp). What the page is about is lit and stands on whole pixels, so it stays sharp; the rest is dark.
namespace {
void disc(uint16_t* fb, int x, int y, int r, Color c) { circle(fb, x * 16, y * 16, r, c); } // r in 1/16 px
void rounded(uint16_t* fb, int x, int y, int w, int h, int r, Color c) {
    fill(fb, x + r, y, w - 2 * r, h, c);
    fill(fb, x, y + r, w, h - 2 * r, c);
    for (int i = 0; i != 4; ++i) disc(fb, i & 1 ? x + w - r : x + r, i & 2 ? y + h - r : y + r, r * 16, c);
}
void framed(uint16_t* fb, int x, int y, const uint8_t* box, int r, Color inside) {
    static const Color edge = 0x6b6d;
    rounded(fb, x + box[0], y + box[1], box[2], box[3], r, edge);
    rounded(fb, x + box[0] + 1, y + box[1] + 1, box[2] - 2, box[3] - 2, r - 1, inside);
}
}
void op_xy(uint16_t* fb, int x, int y, Lit lit) {
    static const Color key = tone::fill, on = tone::band, line = 0x6b6d;
    framed(fb, x, y, device_body, 4, tone::ink);
    framed(fb, x, y, device_screen, 2, lit == lit_menu ? Color(0x3186) : black);
    for (const auto& k : device_keys) circle(fb, x * 16 + k[0], y * 16 + k[1], device_key_r, key);
    for (int i = 0; i != 16; ++i) {
        const int w = i == 15 ? 12 : device_white[i + 1] - device_white[i] - 1;
        fill(fb, x + device_white[i], y + device_white_y, w, device_white_h, key);
    }
    for (const auto& k : device_knobs) circle(fb, x * 16 + k[0], y * 16 + k[1], device_knob_r, key);
    if (lit == lit_menu) {
        for (int i = 0; i != 3; ++i)
            fill(fb, x + device_screen[0] + 4, y + device_screen[1] + 4 + 4 * i, i == 1 ? 30 : 22, 2,
                 i == 1 ? tone::fg : line);
        for (int i = 0; i != 2; ++i) {
            const int cx = x + ((device_knobs[i][0] + 8) >> 4), cy = y + ((device_knobs[i][1] + 8) >> 4);
            const char number[2] = {char('1' + i), 0};
            circle(fb, cx * 16, cy * 16 + 8, 11 * 16, on);
            circle(fb, cx * 16, cy * 16 + 8, 152, knob_grey[i]);
            // the 1 a column left: its ink is heavy on the right
            font::middle(fb, cx - !i, cy + 6, number, font::small, tone::fg, knob_grey[i]);
        }
        for (int i = 1; i != 5; ++i) circle(fb, x * 16 + device_keys[i][0], y * 16 + device_keys[i][1], 88, on);
        return;
    }
    const int px = x + ((device_keys[0][0] + 8) >> 4), py = y + ((device_keys[0][1] + 8) >> 4),
              sx = x + device_switch[0], sy = y + device_switch[1];
    circle(fb, px * 16, py * 16 + 8, 11 * 16, black); // (the sign's rows are py - 4 to py + 4)
    circle(fb, px * 16, py * 16 + 8, 10 * 16, on);
    play_sign(fb, px, py, black);
    fill(fb, px - 46, py, 33, 1, on);
    font::right(fb, px - 50, py + 4, "hold PLAY", font::small, tone::fg);
    round(fb, sx - 2, sy - 8, 7, 16, black, 2);
    rounded(fb, sx - 1, sy - 7, 5, 14, 1, on);
    fill(fb, sx + 8, sy, 30, 1, on);
    font::draw(fb, sx + 43, sy + 4, "switch on", font::small, tone::fg);
}
