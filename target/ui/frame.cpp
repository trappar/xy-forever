#include "ui/frame.hpp"
#include "boot/cold_layout.hpp"
#include "platform/decimal.hpp"
#include "platform/hw.hpp"
#include "ui/motion.hpp"
#include "../../native/inflate.hpp"
// What the menu's pages are drawn with (frame.hpp), in device pixels.
namespace xyf { namespace ui {
const char website[] = "xy-forever.trappar.com";
const char product_name[] = "XY Forever";
const char setup_title[] = "setting up XY Forever";

#include "assets.ipp" // the font and the small shapes, unpacked
namespace {
using namespace gfx;

struct FaceData {
    const uint8_t* glyphs;
    const uint8_t* pixels;
};
// Keep the two base addresses together. Inlining the selection duplicates it across the Blackfin text routines.
__attribute__((noinline)) FaceData face_data(font::Face f) {
    need_assets();
    const FontAssets& a = ui_assets().font;
    return {f == font::small ? a.small_glyphs : f == font::tiny ? a.tiny_glyphs : a.body_glyphs, a.pixels};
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
    // Only one end grows per step (the first two characters both go on the left).
    // Measure just the added characters and write the last pair that fits once.
    const FaceData d = face_data(face);
    int pixels = advance(glyph(d, ellipsis_text[0]));
    uint32_t prefix = 0, suffix = n;
    for (uint32_t k = 2; k < n && k + 2 < text_bytes; ++k) { // k characters stay, 42 % of them at the end
        const uint32_t tail = (k * 27526u) >> 16;
        uint32_t left = k - tail, from = n - tail;
        while (left && gap_char(s[left - 1])) --left;
        while (from != n && gap_char(s[from])) ++from;
        uint32_t i = left != prefix ? prefix : from;
        const uint32_t until = left != prefix ? left : suffix;
        for (; i < until; ++i) pixels += advance(glyph(d, uint8_t(s[i])));
        if (pixels > max) break;
        prefix = left;
        suffix = from;
    }
    add(out, 0, text_bytes, s, prefix);
    out[prefix++] = ellipsis_text[0];
    add(out, prefix, text_bytes, s + suffix, n - suffix);
    return out;
}

int draw(uint16_t* fb, int x, int y, const char* s, Face face, Color fg, Color bg) {
    if (!s) return x;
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

int draw(uint16_t* fb, int x, int y, const char* s, Face face, Color fg, Color bg, int max) {
    char room[text_bytes];
    if (max > 0) s = fit(room, s, face, max);
    return draw(fb, x, y, s, face, fg, bg);
}

void paragraph(uint16_t* fb, int x, int y, const char* s, int max, uint32_t k, Color fg, Face face) {
    const FaceData d = face_data(face);
    for (; s && *s && k; --k, y += face == body ? 22 : 16) {
        char line[text_bytes];
        uint32_t n = 0, end = 0; // end: the last word that fits
        for (int w = 0; s[n] && n + 2 < text_bytes; ++n) {
            w += advance(glyph(d, uint8_t(s[n])));
            if (s[n] == ' ') end = n;
            if (w > max) break;
        }
        if (!s[n] || !end) end = n ? n : 1;
        n = add(line, 0, text_bytes, s, end);
        while (s[end] == ' ') ++end;
        s += end;
        if (k == 1 && *s) {
#if !defined(__bfin__)
            ++cuts;
#endif
            for (;;) {
                while (n && (gap_char(line[n - 1]) || line[n - 1] == ',' || line[n - 1] == ';')) --n;
                add(line, n, text_bytes, ellipsis_text, 1);
                if (!n || width(line, face) <= max) break;
                --n;
            }
        }
        draw(fb, x, y, line, face, fg);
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
// The picture on the page drawn last (picture_wrong: none, or one that stays as it is) and its top.
Picture moving XYF_DATA = picture_wrong;
int moving_top XYF_DATA = 0;
// Where the USB and the MTP mark are on it (x 0: not there).
int host_x[2] XYF_DATA = {}, host_y XYF_DATA = 0;
}
void page_start(uint16_t* fb) {
    clear(fb, black);
    host_x[0] = host_x[1] = 0;
    moving = picture_wrong;
#if !defined(__bfin__)
    drawn_count = 0;
#endif
}

void round(uint16_t* fb, int x, int y, int w, int h, Color c, int r) {
    // a corner's coverage in 16ths, from the outside in
    static const uint8_t corner[30] = {13,                       // r 1
                                       6,  15, 15, 16,           // r 2
                                       0,  9,  15, 9,  16, 16, 15, 16, 16, 0,  3,  11, 16,
                                       3,  15, 16, 16, 11, 16, 16, 16, 16, 16, 16, 16};
    static const uint8_t first[5] = {0, 0, 1, 5, 14};
    fill(fb, x + r, y, w - 2 * r, h, c);
    fill(fb, x, y + r, r, h - 2 * r, c);
    fill(fb, x + w - r, y + r, r, h - 2 * r, c);
    for (int j = 0; j != r; ++j)
        for (int i = 0; i != r; ++i) {
            const uint32_t a = uint32_t(corner[first[r] + j * r + i]) << 4;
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
    need_assets();
    const ShapeAssets& all = ui_assets().shapes;
    const uint16_t* const t = all.table[s];
    const int w = t[0], h = t[1];
    for (int j = 0; j != h; ++j) {
        const uint8_t* p = all.pixels + all.rows[t[2] + j];
        for (int i = 0; i < w; i += 2) {
            const uint32_t pair = *p++;
            if (const uint32_t a = pair >> 3 & 7u) over(fb, x + i, y + j, c, weight[a]);
            if (const uint32_t a = pair & 7u) over(fb, x + i + 1, y + j, c, weight[a]); // odd width: zero padding
        }
    }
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
}
gfx::Span host_marks(uint16_t* fb, bool usb_hollow, bool mtp_hollow) {
    gfx::Span span = gfx::nothing;
    for (int i = 0; i != 2; ++i) {
        const int x = host_x[i];
        if (!x) continue;
        fill(fb, x, host_y, mark_w, mark_h, black); // (its soft corners)
        chip(fb, x, host_y, mark_w, i ? "MTP" : "USB", tone::chip, i ? mtp_hollow : usb_hollow);
        span.from = x; // (the MTP mark stands left of the other)
        if (span.to < x) span.to = x + mark_w - 1;
    }
    return span;
}
namespace {
// The marks, centred at y, from the right: the battery, USB, MTP, SHIFT. Returns the right end of what stands left of
// them.
int marks(uint16_t* fb, int y, const Chrome* c, bool shift) {
    int x = 480;
    y -= mark_h / 2;
    if (c && c->battery) battery_mark(fb, x = 448, y, c->battery);
    host_y = y;
    if (c && c->usb) host_x[0] = x -= mark_w + mark_gap;
    if (c && c->mtp) host_x[1] = x -= mark_w + mark_gap;
    if (c) host_marks(fb, c->hollow, c->mtp_hollow);
    if (c && c->tutorial) {
        const int w = font::width("tutorial", font::tiny) + 10;
        chip(fb, x -= w + mark_gap, y, w, "tutorial", tone::band, false);
    }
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
    logo_word(fb, 66, 5, LogoWord::xy, tone::fg, 4);
    logo_word(fb, 118, 19, LogoWord::forever, accent, 2);
    fill(fb, 0, 38, frame_w, 1, tone::line);
    if (!bare) marks(fb, 19, chrome, shift);
}

void big_logo(uint16_t* fb, int y) { logo(fb, 130, y, accent, tone::fg); } // (220 px wide)

// ---- the labels and the status box -----------------------------------------------------------------------------------
void label(uint16_t* fb, uint32_t i, const char* text, Color c, uint32_t count) {
    if (!text || !*text) return;
    char n[12];
    if (count) decimal_text(n, count);
    const int pill = count ? font::width(n, font::tiny) + 9 : 0,
              w = font::width(text, font::body) + (pill ? 7 + pill : 0);
    int x = label_x[i] - (w >> 1);
    if (x > frame_w - 6 - w) x = frame_w - 6 - w;
    if (x < 6) x = 6;
    x = font::draw(fb, x, 210, text, font::body, c);
    if (!count) return;
    round(fb, x + 7, 196, pill, 15, c);
    font::draw(fb, x + 7 + 5, 207, n, font::tiny, black, c); // nine pixels of padding: five left, four right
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

void question(uint16_t* fb, const char* first, const char* second) {
    for (int x = 0; x != gfx::width; ++x) // the page under it at 35 percent
        for (int y = 0; y != gfx::height; ++y) {
            uint16_t& p = fb[x * column_stride + y];
            if (p) p = mixed(black, p, 90);
        }
    fill(fb, 0, 78, frame_w, 60, tone::band);
#if !defined(__bfin__)
    const uint32_t before = font::touches;
#endif
    font::middle(fb, 240, 103, first, font::body, tone::ink, tone::band);
    font::middle(fb, 240, 127, second, font::body, tone::ink, tone::band);
#if !defined(__bfin__)
    font::touches = before; // (what it covers, on purpose)
#endif
}

namespace {
// What a held key's bar makes of a pixel under it: its colour on black, the text on it black.
Color covered(Color now, Color c) {
    if (now == black) return c; // (most of them)
    const uint32_t a = (now >> 5 & 63u) * 273u >> 6; // the text's coverage, of 256
    return blend_at(black, c, a > 256u ? 0u : 256u - a);
}
// The bar over columns left + h.full (h.part of 16) to left + w / 16, rows top on.
gfx::Span advance(uint16_t* fb, int left, int columns, int top, int rows, uint32_t w, Hold& h, Color c) {
    const uint32_t full = w >> 4, part = w & 15u;
    const gfx::Span span = {left + int(h.full), left + int(full), {0, 0}};
    for (uint32_t x = h.full; x <= full && x != uint32_t(columns); ++x) { // the last column as far as it is
        uint16_t* const column = fb + (width - 1 - left - int(x)) * column_stride + top;
        for (int y = 0; y != rows; ++y) {
            if (h.part && x == h.full) column[y] = h.under[y];
            const Color now = column[y], over = covered(now, c);
            if (x == full) h.under[y] = now;
            column[y] = x == full ? blend_at(now, over, part << 4) : over;
        }
    }
    h.full = uint16_t(full);
    h.part = uint16_t(part);
    return span;
}
}
gfx::Span hold_bar(uint16_t* fb, const char* text, uint32_t held, uint32_t total, Hold& h, Color c) {
    uint32_t w = scale(hold_full, held, total); // in 1/16 px
    if (w < 6 * 16) w = 6 * 16;
    if (h.on && w >> 4 >= h.full) return advance(fb, 4, 472, 171, 18, w, h, c);
    fill(fb, 2, 169, 476, 22, black); // (its last picture)
    outline(fb, 2, 169, 476, 22, c);
    font::draw(fb, 12, 186, text, font::body, tone::fg);
    h.on = 1;
    h.full = h.part = 0;
    advance(fb, 4, 472, 171, 18, w, h, c);
    return gfx::whole;
}
gfx::Span hold_text(uint16_t* fb, const char* text, Hold& h, Color c) {
    const int left = 12, wide = font::width("100%", font::body); // (the widest there is)
    fill(fb, left, 171, wide, 18, black);
    font::draw(fb, left, 186, text, font::body, tone::fg);
    for (int x = left - 4; x != left - 4 + wide && x <= int(h.full); ++x) { // the bar over it, as far as it is
        uint16_t* const column = fb + (width - 1 - 4 - x) * column_stride + 171;
        for (int y = 0; y != 18; ++y) {
            const Color now = column[y], over = covered(now, c);
            if (x == int(h.full)) h.under[y] = now;
            column[y] = x == int(h.full) ? blend_at(now, over, uint32_t(h.part) << 4) : over;
        }
    }
    return {left, left + wide - 1, {0, 0}};
}

// ---- the pages that only say something --------------------------------------------------------------------------------
void dot(uint16_t* fb, int x, int y, Color c) {
    fill(fb, x + 1, y, dot_px - 2, 1, c);
    fill(fb, x, y + 1, dot_px, dot_px - 2, c);
    fill(fb, x + 1, y + dot_px - 1, dot_px - 2, 1, c);
}

#include "dots.ipp"

void pair(uint16_t* fb, int y, const char* says, const char* site) {
    const int w = font::width(says, font::small) + 6, x = (frame_w - w - font::width(site, font::body)) >> 1;
    font::draw(fb, x, y, says, font::small, tone::grey);
    font::draw(fb, x + w, y, site, font::body, tone::fg);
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
    head(fb, product_name, 0, false, 0, false);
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
    if (!*what) return;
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
