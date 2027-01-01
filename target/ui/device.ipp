// Part of frame.cpp: the OP-XY from above, 275 x 98 px: 17 x 6 tiles of 15 px, as on the real one, so every line stands on
// whole pixels. What the page is about is lit; the rest keeps its look at less than half the light.
namespace {
// A grey of 32 without a tint: green has a bit more than the other two.
constexpr Color level(uint32_t n) { return Color(n << 11 | (2 * n + (n > 15)) << 5 | n); }
const Color tile_grey = level(5), gap_grey = level(1), edge_grey = level(11), key_grey = level(8),
            mark_grey = level(17);
// Where the tiles start, and what stands on them. half: twice the column (the lowest rows' tiles start between two).
struct Tiles {
    uint16_t* fb;
    int x, y;
    int column(int half) const { return x + (15 * half >> 1); }
    int row(int r) const { return y + 15 * r; }
    void tile(int c, int r, int w = 1, int h = 1, Color grey = tile_grey) const {
        round(fb, x + 15 * c, row(r), 15 * w - 1, 15 * h - 1, grey, 1);
    }
    // A round key in the middle of the tile that starts there, r in 1/16 px, in its gap.
    void key(int half, int r, Color grey = key_grey, int size = 80) const {
        const int cx = (column(half) + 7) * 16, cy = (row(r) + 7) * 16;
        circle(fb, cx, cy, size + 14, gap_grey);
        circle(fb, cx, cy, size, grey);
    }
};
}
void op_xy(uint16_t* fb, int x, int y, Lit lit) {
    const Tiles at = {fb, x + 5, y + 4};
    const bool menu = lit == lit_menu;
    round(fb, x, y, 275, 98, edge_grey, 4);
    round(fb, x + 1, y + 1, 273, 96, level(3), 3);
    round(fb, at.x - 1, at.y - 1, 256, 91, gap_grey, 2);
    at.tile(0, 0, 2, 2); // the speaker
    for (int j = -11; j <= 11; j += 2)
        for (int i = -11; i <= 11; i += 2)
            if (i * i + j * j < 144) fill(fb, at.x + 14 + i, at.y + 14 + j, 1, 1, mark_grey);
    at.tile(2, 0, 2); // the volume
    at.key(4, 0, level(15), 72);
    for (int c = 2; c != 4; ++c) {
        at.tile(c, 1);
        at.key(2 * c, 1);
    }
    fill(fb, at.column(8), at.y, 59, 29, 0x0821); // the screen
    if (menu) {
        fill(fb, at.column(8) + 6, at.y + 6, 22, 2, mark_grey);
        fill(fb, at.column(8) + 6, at.y + 12, 34, 2, tone::fg);
        fill(fb, at.column(8) + 6, at.y + 18, 26, 2, mark_grey);
    }
    static const uint8_t knobs[4] = {6, 11, 16, 22};
    for (int n = 0; n != 4; ++n) {
        const int cx = (at.column(16 + 4 * n) + 14) * 16, cy = (at.y + 14) * 16;
        const bool on = menu && n < 2;
        at.tile(8 + 2 * n, 0, 2, 2);
        circle(fb, cx, cy, on ? 192 : 160, on ? tone::fg : gap_grey);
        circle(fb, cx, cy, on ? 168 : 112, on ? knob_grey[n] : level(knobs[n]));
    }
    for (int r = 0; r != 2; ++r) {
        at.tile(16, r);
        at.key(32, r);
    }
    for (int c = 0; c != 17; ++c) { // the buttons: 1 to 4 under the screen
        const bool on = menu && c > 3 && c < 8;
        at.tile(c, 2);
        at.key(2 * c, 2, on ? tone::fg : key_grey, on ? 88 : 80);
    }
    for (int c = 0; c != 16; ++c) { // the steps, from dark to white
        const uint32_t n = 6 + 2 * uint32_t(c >> 1);
        const int cx = (at.column(2 * c) + 7) * 16, cy = (at.row(3) + 7) * 16;
        at.tile(c, 3, 1, 1, level(n));
        circle(fb, cx, cy, 80, level(n - 2));
        circle(fb, cx, cy, 64, level(n));
    }
    at.tile(16, 3);
    at.key(32, 3);
    for (int c = 0; c != 3; ++c) {
        at.tile(c, 4);
        at.key(2 * c, 4);
    }
    // the black keys: where each tile starts and its key's (twice the column)
    static const uint8_t black_keys[11][2] = {{6, 7},   {9, 9},   {11, 11}, {14, 15}, {17, 17}, {20, 21},
                                              {23, 23}, {25, 25}, {28, 29}, {31, 31}, {34, 0}};
    for (int i = 0; i != 10; ++i) {
        const int left = at.column(black_keys[i][0]);
        round(fb, left, at.row(4), at.column(black_keys[i + 1][0]) - left - 1, 14, tile_grey, 1);
        at.key(black_keys[i][1], 4);
    }
    for (int c = 0; c != 17; ++c) {
        at.tile(c, 5);
        at.key(2 * c, 5);
    }
    fill(fb, x + 275, y + 75, 3, 9, menu ? edge_grey : tone::fg); // the power switch
    if (menu) return;
    const int px = at.column(2) + 7, py = at.row(4) + 7;
    circle(fb, px * 16, py * 16 + 8, 184, gap_grey); // (the sign's rows are py - 4 to py + 4)
    circle(fb, px * 16, py * 16 + 8, 160, tone::fg);
    play_sign(fb, px, py, black);
    fill(fb, px - 47, py, 35, 1, tone::fg);
    font::right(fb, px - 51, py + 4, "hold PLAY", font::small, tone::fg);
    fill(fb, x + 274, y + 73, 5, 13, tone::fg);
    fill(fb, x + 282, y + 79, 18, 1, tone::fg);
    font::draw(fb, x + 304, y + 83, "switch on", font::small, tone::fg);
}
