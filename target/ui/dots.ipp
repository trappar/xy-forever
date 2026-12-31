// Part of frame.cpp: the pictures made of dots, 59 x 11 of them, 8 px apart. A dot never leaves the grid nor changes its
// shape: what moves is the light, dots fade in and out where they are.
//
// A picture that moves is a function here, "how bright is this dot at t ms into the loop", and its loop's length: a new one
// is a line in moving_dot and one in loop_ms (in the order of Picture). A page drawn with it then moves by itself.
// Light is of 256. Whole numbers only: B links no libgcc, so there is no division either.
namespace {
const int across = 59, down = 11, picture_top = 42;
struct Dot {
    int x, y, u, v; // u, v: how far from the middle
    int own; // the picture's light there at rest (0: only the grid's)
};
int share(uint32_t entry) { return int((entry & 63u) * 65u >> 4); } // of a table's 63 steps
int usb_dot(const Dot& d) { // a computer, its cable, the OP-XY; dimmer where the light comes to it
    const int x = d.x, y = d.y, a = x < 13 ? 13 - x : x - 13, b = x < 44 ? 44 - x : x - 44;
    if (a <= 6 && y >= 1 && y <= 7) return (a == 6) != (y == 1 || y == 7) ? 47 : 0; // its screen
    if (y == 9 && a <= 8) return 47;
    if (b <= 9 && y >= 2 && y <= 8) {
        const bool side = b == 9, edge = y == 2 || y == 8, odd = x & 1;
        if (side || edge) return side != edge ? 30 : 0;
        return (y == 4 && ((x > 36 && x < 42) || (x > 44 && !odd))) || (y == 6 && !odd) ? 19 : 0;
    }
    return y == 5 && x > 20 && x < 34 ? 19 : 0;
}
int still_dot(Picture p, const Dot& d) {
    if (p == picture_usb || p == picture_ask) return share(uint32_t(usb_dot(d)));
    if (p == picture_wait) return 0; // (its light: the trace)
    if (p == picture_same) return d.v == 2 && d.u <= 6 ? share(63) : 0;
    if (p == picture_wrong) p = picture_firmware; // (dimmer, its middle red: draw_dots)
    return share(picture_dots[(int(p) * 6 + d.v) * 30 + d.u]);
}
int most(int a, int b) { return a > b ? a : b; }
int least(int a, int b) { return a < b ? a : b; }
const int still = -1; // this dot never changes
// The light at t of something lit at `at`: it fades in over the time before, then out with the square of what is left
// (in, out: 65536 * 256 / the ms each takes).
int flash(int t, int at, int in, int out) {
    const int d = t - at, left = 256 - (d < 0 ? -d * in : d * out) / 65536;
    return left <= 0 ? 0 : d < 0 ? left : left * left >> 8;
}
// From 0 to 256, slow at both ends, from `at` on (speed: 262144 / the ms it takes).
int rise(int t, int at, int speed) {
    return int(motion::smooth(uint32_t(t <= at ? 0 : least((t - at) * speed >> 10, 256))));
}
int sine(uint32_t turn) { // -256..256; a turn is 1024 (a parabola, bent to the sine: 0.1 percent off)
    const int k = int(turn & 511u), p = k * (512 - k) >> 8, s = p * (198 + (p * 58 >> 8)) >> 8;
    return turn & 512u ? -s : s;
}

// "almost there": the button on the computer's screen brightens, dips as it is clicked and flashes; the light runs from it
// down the cable; the OP-XY lights up from the cable's end, its outline both ways round, and goes dark again. ms in it:
const int clicked = 750, sent = 950, arrived = 1634, darkens = 2750;
int signal_dot(const Dot& d, int t) {
    const int x = d.x, y = d.y, own = d.own;
    if (!d.v && x >= 16 && x <= 34) return flash(t, sent + (x - 16) * 36, 390168, 23967);
    if (x >= 10 && x <= 16 && y >= 3 && y <= 5 && (y == 4 || (x != 10 && x != 16))) { // the button
        if (t < clicked) return 82 + (rise(t, 0, 477) >> 1);
        if (t >= sent) return most(flash(t, sent, 0, 18641), 82);
        const int u = (t - clicked) * 1311 >> 10; // (u (3 - u u) / 2: a sine's first quarter)
        return 210 - (u * (196608 - u * u) >> 18);
    }
    if (x < 35 || !own) return still;
    const bool outline = x == 35 || x == 53 || y == 2 || y == 8;
    const int far = x == 35 ? d.v : x == 53 ? 23 - d.v : x - 33, at = arrived + (far * 461 >> 4);
    int w = own;
    if (t > at - 80)
        w = most(own + (((outline ? 218 : 174) - own) * least((t - at + 80) * 205 >> 6, 256) >> 8),
                 flash(t, at, 335544, 33554));
    return w - ((w - own) * rise(t, darkens, 375) >> 8);
}
// The USB question: the computer knocks. Twice the light runs to the OP-XY and stops at its edge: it waits for the answer.
int knock_dot(const Dot& d, int t) {
    const int x = d.x, y = d.y;
    const bool cable = !d.v && x > 20 && x < 34;
    if (!cable && !(d.own && x > 34 && (x == 35 || x == 53 || y == 2 || y == 8))) return still;
    const int far = x == 35 ? d.v : x - 32, near = most(256 - (far * 1489 >> 6), 0);
    int w = d.own;
    for (int k = 250; k <= 650; k += 400)
        w = most(w, cable ? flash(t, k + (x - 20) * 30, 419430, 49345) :
                            flash(t, k + 450 + far * 22, 335544, 27962) * near >> 8);
    return w;
}
// No sound packs: the wave plays. Every second column is a bar, its height two slow waves of different lengths (1.3 s and
// 0.83 s); its end fades with the height, so it moves softly.
int wave_dot(const Dot& d, uint32_t t) {
    const uint8_t* const column = picture_dots + d.u; // (picture_packs is the first)
    if (d.u & 1 || !share(column[0])) return still;
    int tall = 5;
    while (tall && !share(column[tall * 30])) --tall;
    const uint32_t x = uint32_t(d.x);
    const int waves = sine((t * 51622u >> 16) - (x * 3855u >> 6)) + sine((t * 80853u >> 16) + (x * 7282u >> 6));
    const int in = ((tall * 256 + 154) * (2560 + 3 * waves) >> 12) + 154 - d.v * 256; // how far the bar is into the dot
    return share(column[0]) * most(least(in, 256), 0) >> 8;
}
// No firmware: light runs down the chip's legs into it, one leg after the other; its middle fills and empties again.
int chip_dot(const Dot& d, int t) {
    const int first = 750, next = 260;
    if (d.u <= 2 && d.v <= 1) {
        int full = 0;
        for (int k = 0; k != 6; ++k) full += rise(t, first + next * k, 1192);
        return 41 + (((full * 10923 >> 16) * (256 - rise(t, 2750, 403)) >> 8) * 215 >> 8);
    }
    if (d.u < 6 || !d.own || d.v > 2 || d.v == 1) return still;
    static const uint8_t turn[2][3] = {{4, 0, 2}, {1, 3, 5}};
    const int at = first + next * turn[d.x > 29][(d.y - 3) >> 1] - (d.u - 5) * 34;
    return most(d.own * 141 >> 8, flash(t, at, 335544, 55924) * least(d.own * 7 >> 1, 256) >> 8);
}
// No mods: the "+" glows, a tile appears around it, and the light passes on to the tiles beside it.
int tile_dot(const Dot& d, int t) {
    const int u = d.u, v = d.v;
    if ((!v && u <= 2) || (!u && v <= 2)) return 115 + ((rise(t, 0, 437) * (256 - rise(t, 1300, 202)) >> 8) * 141 >> 8);
    if ((u == 4 && v <= 2) || (v == 3 && u <= 3))
        return (rise(t, 450, 749) * (256 - rise(t, 1350, 262)) >> 8) * 230 >> 8;
    if (u < 6 || !d.own) return still;
    const int low = d.own * 3 >> 2, high = least(d.own * 435 >> 8, 256);
    return low + ((high - low) * flash(t, u <= 13 ? 1150 : 1450, 76260, 16777) >> 8);
}
// "checking storage", one beat of the heart: of each column the first row the pen passes, how many (<< 4), and whether it
// goes up (128). Row 5 is the middle.
const uint8_t beat[29] = {0x15, 0x15, 0x15, 0x15, 0x15, 0x14, 0x14, 0x15, 0x15, 0x15, 0x16, 0xb5, 0xb2, 0x51, 0x36,
                          0x19, 0xa8, 0x16, 0x15, 0x15, 0x14, 0x13, 0x13, 0x14, 0x15, 0x15, 0x15, 0x15, 0x15};
const uint8_t part_of[6] = {0, 0, 128, 85, 64, 51}; // of 256: a column's time for each of its rows
int heart_dot(const Dot& dot, int t) {
    const uint32_t x = uint32_t(dot.x), y = uint32_t(dot.y),
                   b = beat[x < 1  ? 28 :
                            x < 30 ? x - 1 :
                                     x - 30],
                   rows = b >> 4 & 7u, k = b & 128u ? (b & 15u) - y : y - (b & 15u);
    if (k >= rows) return still;
    // The pen passes the dot at `at` (in 1/256 column): it fades in over the column before, then out over 46 columns with the
    // square of what is left.
    const uint32_t at = x * 256u + k * part_of[rows], pen = uint32_t(t) * 8140u >> 10; // 59 columns in the loop
    const uint32_t round = uint32_t(across) * 256u, d = pen >= at ? pen - at : pen + round - at;
    if (d > round - 256u) return int(d - (round - 256u));
    if (d >= 46u * 256u) return 0;
    const uint32_t left = 256u - (d * 1425u >> 16); // (d / 46)
    return int(left * left >> 8);
}

const uint16_t loop_ms[picture_wrong] = {0, 3200, 3600, 3800, 3000, 1900}; // (0: none, its waves run on)
int moving_dot(Picture p, const Dot& d,
               uint32_t t) { // (calls, not pointers: the build refuses a call through a register)
    const int in = int(t);
    return p == picture_packs    ? wave_dot(d, t) :
           p == picture_mods     ? tile_dot(d, in) :
           p == picture_firmware ? chip_dot(d, in) :
           p == picture_usb      ? signal_dot(d, in) :
           p == picture_ask      ? knock_dot(d, in) :
                                   heart_dot(d, in);
}
// The picture's dots whose shade fb does not hold yet, and their columns. whole: all as they are at rest, else the moving
// ones at ms.
Span draw_dots(uint16_t* fb, Picture p, int top, bool whole, uint32_t ms) {
    Span span = nothing;
    Dot d;
    for (d.x = 0; d.x != across; ++d.x)
        for (d.y = 0; d.y != down; ++d.y) {
            d.u = d.x < 29 ? 29 - d.x : d.x - 29;
            d.v = d.y < 5 ? 5 - d.y : d.y - 5;
            d.own = still_dot(p, d);
            const int grid = share(picture_rest[d.u]), w = whole ? still : moving_dot(p, d, ms);
            Color fg = tone::fg, c;
            int a = whole ? d.own : 0;
            if (w == still) {
                if (!whole) continue;
                if (p == picture_wrong) {
                    a = a * 39 >> 6;
                    if (d.u <= 5 && d.v <= 4) {
                        a = (d.u == 5) != (d.v == 4) || (!d.u && d.y > 2 && d.y < 8 && d.y != 6) ? share(63) : 0;
                        if (a) fg = tone::red; // its edge, the sign
                    }
                }
            }
            if (w > grid)
                c = Color((uint32_t(w * 30 + 128) >> 8) * 0x0841u); // a grey of the display's: a fade keeps its tone
            else c = blend_at(black, fg, uint32_t(most(a, grid)));
            const int x = 6 + d.x * 8, y = top + d.y * 8;
            if (fb[(width - 3 - x) * column_stride + y + 1] == c) continue;
            fill(fb, x + 1, y, 2, 4, c);
            fill(fb, x, y + 1, 4, 2, c);
            span.dots[d.x >> 5] |= 1u << (d.x & 31);
        }
    return span;
}
void picture(uint16_t* fb, Picture p, int top) {
    draw_dots(fb, p, top, true, 0);
    moving = p;
    moving_top = top;
}
}

bool moves() { return moving < picture_wrong; }

gfx::Span light(uint16_t* fb, uint32_t ms) {
    if (!moves()) return gfx::nothing;
    if (const uint32_t loop = loop_ms[moving]) {
        while (ms >= loop * 1024) ms -= loop * 1024;
        while (ms >= loop) ms -= loop;
    }
    return draw_dots(fb, moving, moving_top, false, ms);
}
