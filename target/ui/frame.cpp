#include "ui/frame.hpp"
#include "platform/hw.hpp"
// What the menu's pages are drawn with (frame.hpp), in device pixels.
namespace xyf { namespace ui {
namespace {
using namespace gfx;
#include "font_data.ipp"
#include "shapes.ipp"

struct FaceData {
    const uint8_t* glyphs;
    const uint8_t* pixels;
};
inline FaceData face_data(font::Face f) {
    FaceData d;
    d.glyphs = f == font::small ? font_small_glyphs : f == font::tiny ? font_tiny_glyphs : font_body_glyphs;
    d.pixels = f == font::small ? font_small_pixels : f == font::tiny ? font_tiny_pixels : font_body_pixels;
    return d;
}
const uint32_t lifted = 0xfe; // middle_dot: the font's period, raised
// A glyph's 8 bytes (scripts/gen/font_tables.py): each 0x40 | six bits.
inline const uint8_t* glyph(const FaceData& d, uint32_t c) {
    if (c == lifted) c = '.';
    else if (c < 32 || c > 127) c = '?';
    return d.glyphs + (c - 32) * 8;
}
inline int advance(const uint8_t* g) { return g[4] & 63; }

#if !defined(__bfin__)
uint32_t off_screen = 0; // (host only: a glyph's pixel past the screen, counted as a cut)
#endif
inline void put(uint16_t* fb, int x, int y, Color color) {
    if (x < 0 || x >= width || y < 0 || y >= height) {
#if !defined(__bfin__)
        ++off_screen;
#endif
        return;
    }
    fb[(width - 1 - x) * column_stride + y] = color;
}
// fg over bg at coverage a / 7 (weights out of 256: no divide).
const uint16_t weight[8] = {0, 37, 73, 110, 146, 183, 219, 256};
inline uint32_t mix(uint32_t b, uint32_t f, uint32_t w) { return (b * (256u - w) + f * w + 128u) >> 8; }
inline Color blend_at(Color bg, Color fg, uint32_t w) {
    return Color(mix(bg >> 11, fg >> 11, w) << 11 | mix(bg >> 5 & 63u, fg >> 5 & 63u, w) << 5 |
                 mix(bg & 31u, fg & 31u, w));
}
inline Color blend(Color bg, Color fg, uint32_t a) { return blend_at(bg, fg, weight[a]); }
int draw_glyph(uint16_t* fb, int x, int y, const FaceData& d, const uint8_t* g, const Color* shade) {
    const int w = g[0] & 63, h = g[1] & 63, left = x + (g[2] & 63) - 16, top = y - ((g[3] & 63) - 32);
    const uint32_t at = (g[5] & 63u) | (g[6] & 63u) << 6 | (g[7] & 63u) << 12;
    const uint8_t* p = d.pixels + at;
    uint32_t k = 0;
    for (int j = 0; j != h; ++j)
        for (int i = 0; i != w; ++i, ++k) {
            const uint32_t byte = p[k >> 1], a = k & 1u ? byte & 7u : byte >> 3 & 7u;
            if (a) put(fb, left + i, top + j, shade[a]);
        }
    return advance(g);
}

#if !defined(__bfin__)
// (host only) The boxes of the texts and shapes drawn since the last page_start: what touches is counted.
struct Drawn {
    int left, top, right, bottom;
};
Drawn drawn[128];
uint32_t drawn_count = 0;
void touch(int left, int top, int right, int bottom) {
    if (right <= left) return;
    for (uint32_t i = 0; i != drawn_count; ++i)
        if (left == drawn[i].right && bottom == drawn[i].bottom) continue; // one line in two colours
        else if (left < drawn[i].right + 3 && drawn[i].left < right + 3 && top < drawn[i].bottom &&
                 drawn[i].top < bottom)
            ++font::touches;
    if (drawn_count != 128) drawn[drawn_count++] = {left, top, right, bottom};
}
#endif
// c over what is there, at w of 256.
inline void over(uint16_t* fb, int x, int y, Color c, uint32_t w) {
    if (x < 0 || x >= width || y < 0 || y >= height) return;
    uint16_t& p = fb[(width - 1 - x) * column_stride + y];
    p = w == 256u ? c : blend_at(p, c, w);
}
const int frame_w = 480;
const int label_x[4] = {49, 177, 305, 433};
// n as decimal into out (no divide); its end.
char* number(char* out, uint32_t n) {
    char rev[10];
    int len = 0;
    do {
        uint32_t q = 0;
        while (n >= 10) {
            n -= 10;
            ++q;
        }
        rev[len++] = char('0' + n);
        n = q;
    } while (n && len != 10);
    while (len) *out++ = rev[--len];
    *out = 0;
    return out;
}
// n characters of s into out from at on (room: its size, the NUL kept); the new end.
uint32_t add(char* out, uint32_t at, uint32_t room, const char* s, uint32_t n) {
    for (; n && at + 1 < room; --n) out[at++] = *s++;
    out[at] = 0;
    return at;
}
uint32_t length(const char* s) {
    uint32_t n = 0;
    while (s && s[n]) ++n;
    return n;
}
inline bool gap_char(char c) { return c == ' ' || c == '.'; }
}

namespace font {
#if !defined(__bfin__)
uint32_t cuts = 0, small_lines = 0, touches = 0;
#endif
int width(const char* s, Face face) {
    if (!s) return 0;
    const FaceData d = face_data(face);
    int w = 0;
    for (; *s; ++s) w += advance(glyph(d, static_cast<unsigned char>(*s)));
    return w;
}

const char* fit(char* out, const char* s, Face face, int max) {
    if (width(s, face) <= max) return s;
#if !defined(__bfin__)
    ++cuts;
#endif
    const uint32_t n = length(s);
    add(out, 0, text_bytes, ellipsis_text, 1);
    char next[text_bytes];
    for (uint32_t k = 2; k < n && k + 2 < text_bytes; ++k) { // k characters stay, 42 % of them at the end
        const uint32_t tail = (k * 27526u) >> 16;
        uint32_t left = k - tail, from = n - tail;
        while (left && gap_char(s[left - 1])) --left;
        while (from != n && gap_char(s[from])) ++from;
        uint32_t at = add(next, 0, text_bytes, s, left);
        at = add(next, at, text_bytes, ellipsis_text, 1);
        add(next, at, text_bytes, s + from, n - from);
        if (width(next, face) > max) break;
        add(out, 0, text_bytes, next, text_bytes - 1);
    }
    return out;
}

int draw(uint16_t* fb, int x, int y, const char* s, Face face, Color fg, Color bg, int max) {
    if (!s) return x;
    char room[text_bytes];
    if (max > 0) s = fit(room, s, face, max);
    const FaceData d = face_data(face);
    Color shade[8];
    for (uint32_t a = 0; a != 8; ++a) shade[a] = blend(bg, fg, a);
#if !defined(__bfin__)
    const uint32_t outside = off_screen;
    const int from = x;
#endif
    for (; *s; ++s) {
        const uint32_t c = static_cast<unsigned char>(*s);
        x += draw_glyph(fb, x, c == lifted ? y - (face == body ? 5 : 4) : y, d, glyph(d, c), shade);
    }
#if !defined(__bfin__)
    cuts += off_screen != outside ? 1u : 0u;
    static const int above[3] = {13, 10, 8};
    touch(from, y - above[face], x, y);
#endif
    return x;
}

void paragraph(uint16_t* fb, int x, int y, const char* s, int max, uint32_t k, Color fg) {
    const FaceData d = face_data(small);
    for (; s && *s && k; --k, y += 16) {
        char line[text_bytes];
        uint32_t n = 0, end = 0; // end: the last word that fits
        for (int w = 0; s[n] && n + 2 < text_bytes; ++n) {
            w += advance(glyph(d, uint8_t(s[n])));
            if (s[n] == ' ') end = n;
            if (w > max) break;
        }
        if (!s[n] || !end) end = n ? n : 1;
        add(line, 0, text_bytes, s, end);
        while (s[end] == ' ') ++end;
        s += end;
        if (k == 1 && *s) {
#if !defined(__bfin__)
            ++cuts;
#endif
            for (n = length(line);; line[--n] = 0) {
                add(line, n, text_bytes, ellipsis_text, 1);
                if (!n || width(line, small) <= max) break;
                line[n] = 0;
            }
            while (n && (gap_char(line[n - 1]) || line[n - 1] == ',' || line[n - 1] == ';')) --n;
            add(line, n, text_bytes, ellipsis_text, 1);
        }
        draw(fb, x, y, line, small, fg);
    }
}

int right(uint16_t* fb, int x, int y, const char* s, Face face, Color fg, Color bg, int max) {
    char room[text_bytes];
    if (max > 0) s = fit(room, s, face, max);
    const int left = x - width(s, face);
    draw(fb, left, y, s, face, fg, bg);
    return left;
}

void middle(uint16_t* fb, int x, int y, const char* s, Face face, Color fg, Color bg, int max) {
    char room[text_bytes];
    if (max > 0) s = fit(room, s, face, max);
    draw(fb, x - (width(s, face) >> 1), y, s, face, fg, bg);
}
}

namespace {
// The picture on the page drawn last, when it moves (light), and its top; picture_wrong: none.
Picture moving XYF_DATA = picture_wrong;
int moving_top XYF_DATA = 0;
}
void page_start(uint16_t* fb) {
    clear(fb, black);
    moving = picture_wrong;
#if !defined(__bfin__)
    drawn_count = 0;
#endif
}

void round(uint16_t* fb, int x, int y, int w, int h, Color c, int r) {
    // a corner's coverage in 16ths, from the outside in
    static const uint8_t corner[2][9] = {{6, 15, 0, 15, 16, 0, 0, 0, 0}, {0, 9, 15, 9, 16, 16, 15, 16, 16}};
    fill(fb, x + r, y, w - 2 * r, h, c);
    fill(fb, x, y + r, r, h - 2 * r, c);
    fill(fb, x + w - r, y + r, r, h - 2 * r, c);
    for (int j = 0; j != r; ++j)
        for (int i = 0; i != r; ++i) {
            const uint32_t a = uint32_t(corner[r - 2][j * 3 + i]) << 4;
            over(fb, x + i, y + j, c, a);
            over(fb, x + w - 1 - i, y + j, c, a);
            over(fb, x + i, y + h - 1 - j, c, a);
            over(fb, x + w - 1 - i, y + h - 1 - j, c, a);
        }
}
void outline(uint16_t* fb, int x, int y, int w, int h, Color c, int r) {
    round(fb, x, y, w, h, c, r);
    if (r == 3) round(fb, x + 1, y + 1, w - 2, h - 2, black, 2);
    else fill(fb, x + 1, y + 1, w - 2, h - 2, black);
}

Color mixed(Color bg, Color fg, uint32_t w) { return blend_at(bg, fg, w); }

void shape(uint16_t* fb, Shape s, int x, int y, Color c) {
    const uint16_t* const t = shape_table[s];
    const int w = t[0], h = t[1];
    const uint8_t* const p = shape_pixels + t[2];
    uint32_t k = 0;
    for (int j = 0; j != h; ++j)
        for (int i = 0; i != w; ++i, ++k)
            if (const uint32_t a = k & 1u ? p[k >> 1] & 7u : p[k >> 1] >> 3 & 7u) over(fb, x + i, y + j, c, weight[a]);
#if !defined(__bfin__)
    touch(x, y, x + w, y + h);
#endif
}

// ---- the top bar -----------------------------------------------------------------------------------------------------
namespace {
void chip(uint16_t* fb, int x, int y, int w, const char* s, Color c, bool hollow) {
    round(fb, x, y, w, mark_h, c);
    if (hollow) round(fb, x + 1, y + 1, w - 2, mark_h - 2, black, 2);
    font::middle(fb, x + (w >> 1), y + 11, s, font::tiny, hollow ? c : black, hollow ? black : c);
}
// The bolt, 7 x 10 px (bit 7: the left column).
const uint8_t bolt[10] = {0x08, 0x18, 0x18, 0x30, 0x7c, 0x7c, 0x18, 0x30, 0x30, 0x20};
void draw_bolt(uint16_t* fb, int x, int y, Color c) {
    for (int j = 0; j != 10; ++j)
        for (int i = 0; i != 7; ++i)
            if (bolt[j] >> (7 - i) & 1) fill(fb, x + i, y + j, 1, 1, c);
}
// The body is 26 px wide, the tip the last 2.
void battery_mark(uint16_t* fb, int x, int y, uint32_t mark) {
    static const Color frame = 0x8c51, level = 0xad55;
    const bool low = mark & battery_low;
    const Color edge = low ? tone::red : frame;
    const int filled = int((mark & battery_level) * 235u + 32u) >> 6; // 22 px * steps / 6: 4, 7, 11, 15, 18, 22
    outline(fb, x, y, 26, mark_h, edge, 2);
    fill(fb, x + 26, y + 4, 2, 6, edge);
    fill(fb, x + 2, y + 2, filled, mark_h - 4, low ? tone::red : level);
    if (!(mark & battery_charging)) return;
    static const uint8_t around[4][2] = {{8, 2}, {10, 2}, {9, 1}, {9, 3}}; // its edge, over the level
    for (const auto& at : around) draw_bolt(fb, x + at[0], y + at[1], black);
    draw_bolt(fb, x + 9, y + 2, tone::fg);
}
// The marks, centred at y, from the right: the battery, USB, MTP, SHIFT. Returns the right end of what stands left of
// them.
int marks(uint16_t* fb, int y, const Chrome* c, bool shift) {
    int x = 480;
    y -= mark_h / 2;
    if (c && c->battery) battery_mark(fb, x = 448, y, c->battery);
    if (c && c->usb) chip(fb, x -= mark_w + mark_gap, y, mark_w, "USB", tone::chip, c->hollow);
    if (c && c->mtp) chip(fb, x -= mark_w + mark_gap, y, mark_w, "MTP", tone::chip, c->mtp_hollow);
    if (shift) chip(fb, x -= shift_w + mark_gap, y, shift_w, "shift", tone::fg, false);
    return x - 5;
}
}

void head(uint16_t* fb, const char* title, const char* detail, bool bad, const Chrome* chrome, bool shift) {
    int x = marks(fb, 13, chrome, shift);
    fill(fb, 0, 27, frame_w, 1, tone::line);
    if (detail && *detail) x = font::right(fb, x - 3, 18, detail, font::small, bad ? tone::red : tone::grey) - 9;
    font::draw(fb, 8, 20, title, font::body, tone::fg, black, x - 20);
}

void home_head(uint16_t* fb, const Chrome* chrome, bool shift, bool bare) {
    shape(fb, shape_logo, 8, 5, accent);
    text(fb, 66, 5, "XY", tone::fg, 4);
    text(fb, 118, 19, "FOREVER", accent, 2);
    fill(fb, 0, 38, frame_w, 1, tone::line);
    if (!bare) marks(fb, 19, chrome, shift);
}

void big_logo(uint16_t* fb, int y) { logo(fb, 130, y, accent, tone::fg); } // (220 px wide)

// ---- the labels and the status box -----------------------------------------------------------------------------------
void label(uint16_t* fb, uint32_t i, const char* text, Color c, uint32_t count) {
    if (!text || !*text) return;
    char n[12];
    if (count) number(n, count);
    const int pill = count ? font::width(n, font::tiny) + 9 : 0,
              w = font::width(text, font::body) + (pill ? 7 + pill : 0);
    int x = label_x[i] - (w >> 1);
    if (x > frame_w - 6 - w) x = frame_w - 6 - w;
    if (x < 6) x = 6;
    x = font::draw(fb, x, 210, text, font::body, c);
    if (!count) return;
    round(fb, x + 7, 196, pill, 15, c);
    font::middle(fb, x + 7 + (pill >> 1) + (pill & 1), 207, n, font::tiny, black, c);
}

void notice(uint16_t* fb, const char* text, Says kind) {
    const Color c = kind == says_wrong ? tone::red : tone::info;
    const bool small = font::width(text, font::body) > 434;
    outline(fb, 2, 169, 476, 22, c);
    round(fb, 2, 169, 25, 22, c);
    fill(fb, 22, 169, 5, 22, c);
    if (kind == says_wrong) {
        fill(fb, 13, 173, 3, 8, black);
        fill(fb, 13, 183, 3, 3, black);
    } else if (kind == says_info) {
        fill(fb, 13, 179, 3, 8, tone::fg);
        fill(fb, 13, 174, 3, 3, tone::fg);
    } else
        for (int x = 7; x != 25; x += 6) fill(fb, x, 179, 3, 3, tone::fg);
#if !defined(__bfin__)
    font::small_lines += small ? 1u : 0u;
    touch(2, 169, 478, 191);
    const uint32_t before = font::touches;
#endif
    font::draw(fb, 34, small ? 185 : 186, text, small ? font::small : font::body, tone::fg, black, 438);
#if !defined(__bfin__)
    font::touches = before; // (its own text)
#endif
}

gfx::Span hold_bar(uint16_t* fb, const char* text, uint32_t held, uint32_t total, Hold& h) {
    uint32_t w = scale(472 * 16, held, total); // in 1/16 px
    if (w < 6 * 16) w = 6 * 16;
    const uint32_t full = w >> 4, part = w & 15u;
    gfx::Span span = {4 + int(h.full), 4 + int(full), {0, 0}};
    if (!h.on || full < h.full) {
        fill(fb, 2, 169, 476, 22, black); // (its last picture)
        outline(fb, 2, 169, 476, 22, tone::red);
        font::draw(fb, 12, 186, text, font::body, tone::fg);
        h.on = 1;
        h.full = h.part = 0;
        span = gfx::whole;
    }
    for (uint32_t x = h.full; x <= full && x != 472;
         ++x) { // red, the text on it black; the last column as far as it is
        uint16_t* const column = fb + (width - 5 - int(x)) * column_stride + 171;
        for (int y = 0; y != 18; ++y) {
            if (h.part && x == h.full) column[y] = h.under[y];
            const Color now = column[y];
            const uint32_t a = (now >> 5 & 63u) * 273u >> 6; // the text's coverage, of 256
            const Color red = blend_at(black, tone::red, a > 256u ? 0u : 256u - a);
            if (x == full) h.under[y] = now;
            column[y] = x == full ? blend_at(now, red, part << 4) : red;
        }
    }
    h.full = uint16_t(full);
    h.part = uint16_t(part);
    return span;
}

// ---- the pages that only say something --------------------------------------------------------------------------------
void dot(uint16_t* fb, int x, int y, Color c) {
    fill(fb, x + 1, y, dot_px - 2, 1, c);
    fill(fb, x, y + 1, dot_px, dot_px - 2, c);
    fill(fb, x + 1, y + dot_px - 1, dot_px - 2, 1, c);
}

namespace {
const int across = 59, down = 11;
// How bright a dot is at rest, of 256 (the tables have 63 steps): the grid's own, and with its picture.
uint32_t share(uint32_t of_63) { return of_63 * 65u >> 4; }
int from_middle(int x) { return x < 29 ? 29 - x : x - 29; }
uint32_t grid_dot(int x) { return share(picture_rest[from_middle(x)] & 63u); }
uint32_t usb_dot(int x, int y) { // a computer, its cable, the OP-XY; dimmer where the light comes to it
    const int a = x < 13 ? 13 - x : x - 13, b = x < 44 ? 44 - x : x - 44;
    if (a <= 6 && y >= 1 && y <= 7) { // its screen
        const bool side = a == 6, edge = y == 1 || y == 7;
        return side != edge ? 47u : 0u;
    }
    if (y == 9 && a <= 8) return 47;
    if (b <= 9 && y >= 2 && y <= 8) {
        const bool side = b == 9, edge = y == 2 || y == 8, odd = x & 1;
        if (side || edge) return side != edge ? 30u : 0u;
        return (y == 4 && ((x > 36 && x < 42) || (x > 44 && !odd))) || (y == 6 && !odd) ? 19u : 0u;
    }
    return y == 5 && x > 20 && x < 34 ? 19u : 0u;
}
uint32_t still_dot(Picture p, int x, int y) {
    const int u = from_middle(x), v = y < 5 ? 5 - y : y - 5;
    if (p == picture_usb || p == picture_ask) return share(usb_dot(x, y));
    if (p == picture_wait) return 0; // (its light: the trace)
    if (p == picture_same) return v == 2 && u <= 6 ? share(63) : 0u;
    if (p == picture_wrong) p = picture_firmware; // (dimmer, its middle red: picture)
    return share(picture_dots[(uint32_t(p) * 6 + uint32_t(v)) * 30 + uint32_t(u)] & 63u);
}
const int picture_top = 42;
Color shade(Color c, uint32_t w) { return blend_at(black, c, w); }
void picture_dot(uint16_t* fb, int x, int y, Color c) { // the dot of column x whose top is at y
    fill(fb, 7 + x * 8, y, 2, 4, c);
    fill(fb, 6 + x * 8, y + 1, 4, 2, c);
}
void picture(uint16_t* fb, Picture p, int top) {
    for (int y = 0; y != down; ++y)
        for (int x = 0; x != across; ++x) {
            const int u = from_middle(x), v = y < 5 ? 5 - y : y - 5;
            const uint32_t rest = grid_dot(x);
            uint32_t a = still_dot(p, x, y);
            Color c = tone::fg;
            if (p == picture_wrong) {
                a = a * 39u >> 6;
                if (u <= 5 && v <= 4) {
                    a = (u == 5) != (v == 4) || (!u && y > 2 && y < 8 && y != 6) ? share(63) : 0u; // its edge, the sign
                    if (a) c = tone::red;
                }
            }
            picture_dot(fb, x, top + y * 8, shade(c, a < rest ? rest : a));
        }
    moving = p < picture_wrong ? p : picture_wrong;
    moving_top = top;
}
// What to do, then the address: centred together.
void pair(uint16_t* fb, int y, const char* says, const char* site) {
    const int w = font::width(says, font::small) + 6, x = (frame_w - w - font::width(site, font::body)) >> 1;
    font::draw(fb, x, y, says, font::small, tone::grey);
    font::draw(fb, x + w, y, site, font::body, tone::fg);
}
}

void empty_page(uint16_t* fb, Picture p, const char* title, const char* says, const char* site, bool boxed) {
    picture(fb, p, boxed ? 33 : picture_top);
    font::middle(fb, 240, boxed ? 141 : 153, title, font::body, tone::fg);
    if (says) pair(fb, boxed ? 163 : 177, says, site);
}

void message(uint16_t* fb, Picture p, const char* title, const char* why, const char* next, const char* site) {
    const bool more = next && *next;
    picture(fb, p, more ? 34 : picture_top);
    font::middle(fb, 240, more ? 143 : 153, title, font::body, tone::fg, black, 464);
    font::middle(fb, 240, more ? 163 : 174, why, font::small, tone::grey, black, 464);
    if (site) pair(fb, 185, next, site);
    else if (more) font::middle(fb, 240, 182, next, font::small, tone::fg, black, 464);
}

namespace {
// ---- the pictures that move: each is a function, how bright (of 256) is the dot at x, y at t ms into its loop; still:
// this dot never changes. own: the dot at rest (0: only the grid's).
// The rule for all of them (frame.hpp): dots fade in and out where they are.
const int still = -1;
Color lit(uint32_t w) {
    return Color(((w * 30u + 128u) >> 8) * 0x0841u);
} // a grey of the display's: a fade keeps its tone
// The light at t of something lit at `at`: it fades in over the time before, then out with the square of what is left
// (in, out: 65536 * 256 / the ms each takes).
int flash(int t, int at, int in, int out) {
    const int d = t - at, left = 256 - (d < 0 ? -d * in : d * out) / 65536;
    return left <= 0 ? 0 : d < 0 ? left : left * left >> 8;
}
// From 0 to 256, slow at both ends, from `at` on (speed: 262144 / the ms it takes).
int rise(int t, int at, int speed) {
    const int k = t <= at ? 0 : (t - at) * speed >> 10;
    return k >= 256 ? 256 : k * k * (768 - 2 * k) >> 16;
}
int most(int a, int b) { return a > b ? a : b; }

// "almost there": the button on the computer's screen brightens, dips as it is clicked and flashes; the light runs from it
// down the cable; the OP-XY lights up from the cable's end, its outline both ways round, and goes dark again. ms in it:
const int clicked = 750, sent = 950, arrived = 1634, darkens = 2750;
int signal_dot(int x, int y, int t, int own) {
    const int up = y < 5 ? 5 - y : y - 5;
    if (up == 0 && x >= 16 && x <= 34) return flash(t, sent + (x - 16) * 36, 390168, 23967);
    if (x >= 10 && x <= 16 && y >= 3 && y <= 5 && (y == 4 || (x != 10 && x != 16))) { // the button
        if (t < clicked) return 82 + (rise(t, 0, 477) >> 1);
        if (t >= sent) return most(flash(t, sent, 0, 18641), 82);
        const int u = (t - clicked) * 1311 >> 10; // (u (3 - u u) / 2: a sine's first quarter)
        return 210 - (u * (196608 - u * u) >> 18);
    }
    if (x < 35 || !own) return still;
    const bool outline = x == 35 || x == 53 || y == 2 || y == 8;
    const int far = x == 35 ? up : x == 53 ? 23 - up : x - 33, at = arrived + (far * 461 >> 4);
    int w = own;
    if (t > at - 80) {
        const int on = t < at ? (t - at + 80) * 205 >> 6 : 256;
        w = most(own + (((outline ? 218 : 174) - own) * on >> 8), flash(t, at, 335544, 33554));
    }
    return w - ((w - own) * rise(t, darkens, 375) >> 8);
}
// The USB question: the computer knocks. Twice the light runs to the OP-XY and stops at its edge: it waits for the answer.
int knock_dot(int x, int y, int t, int own) {
    const bool cable = y == 5 && x > 20 && x < 34, edge = own && x > 34 && (x == 35 || x == 53 || y == 2 || y == 8);
    if (!cable && !edge) return still;
    const int far = x == 35 ? (y < 5 ? 5 - y : y - 5) : x - 32, near = far < 11 ? 256 - (far * 1489 >> 6) : 0;
    int w = own;
    for (int k = 250; k != 1050; k += 400)
        w = most(w, cable ? flash(t, k + (x - 20) * 30, 419430, 49345) :
                            flash(t, k + 450 + far * 22, 335544, 27962) * near >> 8);
    return w;
}
int sine(uint32_t turn) { // -256..256; a turn is 1024 (a parabola, bent to the sine: 0.1 percent off)
    const int k = int(turn & 511u), p = k * (512 - k) >> 8, s = p * (198 + (p * 58 >> 8)) >> 8;
    return turn & 512u ? -s : s;
}
// No sound packs: the wave plays. Every second column is a bar, its height two slow waves of different lengths (1.3 s and
// 0.83 s, each a turn of 1024); its end fades with the height, so it moves softly.
int wave_dot(int x, int y, uint32_t t, int) {
    const int u = from_middle(x), v = y < 5 ? 5 - y : y - 5;
    const uint8_t* const column = picture_dots + u; // (picture_packs is the first)
    int tall = 5;
    while (tall && !(column[tall * 30] & 63u)) --tall;
    if (u & 1 || !(column[0] & 63u)) return still;
    const int waves =
        sine((t * 51622u >> 16) - (uint32_t(x) * 3855u >> 6)) + sine((t * 80853u >> 16) + (uint32_t(x) * 7282u >> 6));
    int in = ((tall * 256 + 154) * (2560 + 3 * waves) >> 12) + 154 - v * 256; // how far the bar reaches into the dot
    in = in < 0 ? 0 : in > 256 ? 256 : in;
    return int(share(column[0] & 63u)) * in >> 8;
}
// No firmware: light runs down the chip's legs into it, one leg after the other; its middle fills and empties again.
int chip_dot(int x, int y, int t, int own) {
    const int u = from_middle(x), v = y < 5 ? 5 - y : y - 5, first = 750, next = 260;
    if (u <= 2 && v <= 1) {
        int full = 0;
        for (int k = 0; k != 6; ++k) full += rise(t, first + next * k, 1192);
        return 41 + (((full * 10923 >> 16) * (256 - rise(t, 2750, 403)) >> 8) * 215 >> 8);
    }
    if (u < 6 || !own || !(y == 3 || y == 5 || y == 7)) return still;
    static const uint8_t turn[2][3] = {{4, 0, 2}, {1, 3, 5}};
    const int at = first + next * turn[x > 29][(y - 3) >> 1] - (u - 5) * 34, bright = own * 7 >> 1;
    return most(own * 141 >> 8, flash(t, at, 335544, 55924) * (bright > 256 ? 256 : bright) >> 8);
}
// No mods: the "+" glows, a tile appears around it, and the light passes on to the tiles beside it.
int tile_dot(int x, int y, int t, int own) {
    const int u = from_middle(x), v = y < 5 ? 5 - y : y - 5;
    if ((!v && u <= 2) || (!u && v <= 2)) return 115 + ((rise(t, 0, 437) * (256 - rise(t, 1300, 202)) >> 8) * 141 >> 8);
    if ((u == 4 && v <= 2) || (v == 3 && u <= 3))
        return (rise(t, 450, 749) * (256 - rise(t, 1350, 262)) >> 8) * 230 >> 8;
    if (u < 6 || !own) return still;
    const int low = own * 3 >> 2, high = own * 435 >> 8;
    return low + (((high > 256 ? 256 : high) - low) * flash(t, u <= 13 ? 1150 : 1450, 76260, 16777) >> 8);
}
// "checking storage", one beat of the heart: of each column the first row the pen passes, how many (<< 4), and whether it
// goes up (128). Row 5 is the middle.
const uint8_t beat[29] = {0x15, 0x15, 0x15, 0x15, 0x15, 0x14, 0x14, 0x15, 0x15, 0x15, 0x16, 0xb5, 0xb2, 0x51, 0x36,
                          0x19, 0xa8, 0x16, 0x15, 0x15, 0x14, 0x13, 0x13, 0x14, 0x15, 0x15, 0x15, 0x15, 0x15};
const uint8_t part_of[6] = {0, 0, 128, 85, 64, 51}; // of 256: a column's time for each of its rows
int heart_dot(int x, int y, int t, int) {
    const uint32_t b = beat[x < 1  ? 28 :
                            x < 30 ? x - 1 :
                                     x - 30],
                   rows = b >> 4 & 7u, first = b & 15u, k = b & 128u ? first - uint32_t(y) : uint32_t(y) - first;
    if (k >= rows) return still;
    // The pen passes the dot at `at` (in 1/256 column): it fades in over the column before, then out over 46 columns with the
    // square of what is left.
    const uint32_t at = uint32_t(x) * 256u + k * part_of[rows],
                   pen = uint32_t(t) * 8140u >> 10; // 59 columns in the loop
    const uint32_t round = uint32_t(across) * 256u, d = pen >= at ? pen - at : pen + round - at;
    if (d > round - 256u) return int(d - (round - 256u));
    if (d >= 46u * 256u) return 0;
    const uint32_t left = 256u - (d * 1425u >> 16); // (d / 46)
    return int(left * left >> 8);
}
// The list: a picture's loop in ms (0: none, its waves run on) and its function, in the order of Picture. (Calls, not
// pointers to them: the build refuses a call through a register.)
const uint16_t loop_ms[picture_wrong] = {0, 3200, 3600, 3800, 3000, 1900};
int moving_dot(Picture p, int x, int y, uint32_t t, int own) {
    const int in = int(t);
    if (p == picture_packs) return wave_dot(x, y, t, own);
    if (p == picture_mods) return tile_dot(x, y, in, own);
    if (p == picture_firmware) return chip_dot(x, y, in, own);
    if (p == picture_usb) return signal_dot(x, y, in, own);
    if (p == picture_ask) return knock_dot(x, y, in, own);
    return heart_dot(x, y, in, own);
}
}

bool moves() { return moving != picture_wrong; }

gfx::Span light(uint16_t* fb, uint32_t ms) {
    gfx::Span span = gfx::nothing;
    if (!moves()) return span;
    if (const uint32_t loop = loop_ms[moving]) { // (no division: B links no libgcc)
        while (ms >= loop * 1024) ms -= loop * 1024;
        while (ms >= loop) ms -= loop;
    }
    for (int x = 0; x != across; ++x)
        for (int y = 0; y != down; ++y) {
            const uint32_t rest = grid_dot(x);
            const int w = moving_dot(moving, x, y, ms, int(still_dot(moving, x, y)));
            if (w == still) continue;
            const Color c = uint32_t(w) > rest ? lit(uint32_t(w)) : shade(tone::fg, rest);
            const int top = moving_top + y * 8;
            if (fb[(width - 9 - x * 8) * column_stride + top + 1] == c) continue; // (fb holds this shade)
            picture_dot(fb, x, top, c);
            span.dots[x >> 5] |= 1u << (x & 31);
        }
    return span;
}

const char* plain(char* out, uint32_t bytes, const char* s) {
    uint32_t n = 0;
    for (; s && s[n] && n + 1 < bytes; ++n) out[n] = s[n];
    out[n] = 0;
    uint32_t w = 1; // the first word: a capital, then small letters only (one at least: "A" is a name), up to a space,
    while (w < n && ((out[w] >= 'a' && out[w] <= 'z') || out[w] == '\'')) ++w; // ':' or ','
    if (out[0] >= 'A' && out[0] <= 'Z' && w > 1 && (w == n || out[w] == ' ' || out[w] == ':' || out[w] == ','))
        out[0] = char(out[0] + 32);
    while (n && out[n - 1] == '.') out[--n] = 0;
    return out;
}

void draw_message(uint16_t* fb, const char* heading, Picture p, const char* title, const char* why, const char* next,
                  const Chrome* chrome, const char* back, const char* yes) {
    page_start(fb);
    head(fb, heading, 0, false, chrome, false);
    message(fb, p, title, why, next);
    label(fb, 0, back);
    label(fb, 3, yes);
}

void draw_crash(uint16_t* fb, const char* title, const char* line, const char* const* codes, uint32_t count,
                const Chrome* chrome) {
    page_start(fb);
    head(fb, title, 0, false, chrome, false);
    font::draw(fb, 9, 47, line, font::body, tone::fg, black, 462);
    for (uint32_t i = 0; i != count; ++i) // a row left free after the line
        font::draw(fb, 9, 93 + int(i) * 23, codes[i],
                   font::width(codes[i], font::body) <= 462 ? font::body : font::small, tone::grey, black, 462);
}

void draw_checking(uint16_t* fb) {
    page_start(fb);
    head(fb, "XY Forever", 0, false, 0, false);
    message(fb, picture_wait, "checking storage", checking_line);
}

void draw_waiting(uint16_t* fb, const Chrome* chrome) {
    page_start(fb);
    head(fb, setup_title, 0, false, chrome, false);
    message(fb, picture_usb, "almost there", waiting_line);
    label(fb, 3, waiting_skip);
}

void draw_starting(uint16_t* fb, const char* what, const char* stays) {
    page_start(fb);
    big_logo(fb, 70);
    char line[64];
    const uint32_t at = add(line, 0, sizeof(line), "starting ", 9);
    add(line, at, sizeof(line), what, length(what));
    font::middle(fb, 240, 140, line, font::body, tone::fg, black, 440);
    if (!stays || !*stays) return;
    const uint32_t name = add(line, 0, sizeof(line), stays, length(stays));
    add(line, name, sizeof(line), " stays the startup", 18);
    font::middle(fb, 240, 164, line, font::small, tone::grey, black, 440);
}
}}
