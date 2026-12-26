#include "ui/frame.hpp"
// The redesigned menu's frame (frame.hpp): the font and the page layout of redesign prototype, in device pixels.
namespace xyf { namespace ui {
namespace {
using namespace gfx;
#include "font_data.ipp"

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
const uint32_t ellipsis = 127;
// A glyph's 8 bytes (scripts/gen/font_tables.py): each 0x40 | six bits. The check mark is stored after the ellipsis; a text
// writes it as 0xff (check_mark), a byte UTF-8 never has, so no name shows it.
inline const uint8_t* glyph(const FaceData& d, uint32_t c) {
    if (c == 0xffu) c = 128;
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
inline Color blend(Color bg, Color fg, uint32_t a) {
    const uint32_t w = weight[a];
    return Color(mix(bg >> 11, fg >> 11, w) << 11 | mix(bg >> 5 & 63u, fg >> 5 & 63u, w) << 5 |
                 mix(bg & 31u, fg & 31u, w));
}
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

void frame_rect(uint16_t* fb, int x, int y, int w, int h, Color c) {
    fill(fb, x, y, w, 1, c);
    fill(fb, x, y + h - 1, w, 1, c);
    fill(fb, x, y, 1, h, c);
    fill(fb, x + w - 1, y, 1, h, c);
}
// The orange dot (5 px across) centred at (cx, cy).
void dot(uint16_t* fb, int cx, int cy) {
    static const uint8_t half[5] = {1, 2, 2, 2, 1};
    for (int j = 0; j != 5; ++j) fill(fb, cx - half[j], cy - 2 + j, 2 * half[j] + 1, 1, tone::accent);
}
// The orange count: a 15 px stadium, the number in black. Returns its width.
int pill(uint16_t* fb, int x, int base, uint32_t n) {
    char t[11];
    int len = 0;
    char rev[10];
    do {
        uint32_t q = 0, r = n;            // n / 10 without a divide
        while (r >= 10) {
            r -= 10;
            ++q;
        }
        rev[len++] = char('0' + r);
        n = q;
    } while (n && len < 9);
    for (int i = 0; i != len; ++i) t[i] = rev[len - 1 - i];
    t[len] = 0;
    const int tw = font::width(t, font::tiny), w = tw + 9 < 15 ? 15 : tw + 9, top = base - 13;
    static const uint8_t inset[15] = {5, 3, 2, 1, 1, 0, 0, 0, 0, 0, 1, 1, 2, 3, 5};
    for (int j = 0; j != 15; ++j) fill(fb, x + inset[j], top + j, w - 2 * inset[j], 1, tone::accent);
    font::draw(fb, x + ((w - tw) >> 1), base - 2, t, font::tiny, black, tone::accent);
    return w;
}
// Each knob's selection: knob 1 an outline, 2 a dark fill, 3 a light fill (black text), 4 a mid fill.
Color shade_of(uint32_t column) { return column == 1 ? tone::dark : column == 2 ? tone::light : tone::mid; }
void highlight(uint16_t* fb, uint32_t column, int x, int y, int w) {
    if (column == 0)
        frame_rect(fb, x, y, w, frame_row_h, tone::outline); // the whole row: 4 px above and below the text
    else fill(fb, x, y, w, frame_row_h, shade_of(column));
}
Color under(uint32_t column, bool lit) { return lit && column ? shade_of(column) : black; }
Color ink(uint32_t column, bool lit, Color own) { return lit && column == 2 ? black : own; }

const int frame_w = 480, x0 = 2, x1 = 478, gap = 4;
const int label_x[4] = {49, 177, 305, 433};

uint32_t first_row(uint32_t selected, uint32_t count, uint32_t rows) {
    if (count <= rows || selected < 3) return 0;
    const uint32_t f = selected - 3;
    return f + rows > count ? count - rows : f;
}
int column_width(const Frame& f, uint32_t c, uint32_t rows) {
    const Column& col = f.columns[c];
    const Column& list = col.list || !c ? col : f.columns[c - 1];
    int m = 0;
    for (uint32_t i = 0; i != list.count && i != col.count; ++i) {
        const Cell& cell = col.cells[i];
        // a list keeps room for the orange dot on every row: the columns stay put when one comes or goes
        const int w = col.list                ? font::width(cell.text, font::body) + 24 :
                      cell.flags & cell_count ? 30 :
                                                font::width(cell.text, font::body) + 14;
        if (w > m) m = w;
    }
    if (col.list) m = m < 40 ? 40 : m > 220 ? 220 : m;
    else if (m < 40) m = 40;
    if (col.list && f.list_keep) {
        if (m < *f.list_keep) m = *f.list_keep;
        else *f.list_keep = m;
    }
    return m + (col.list && col.count > rows ? 5 : 0);
}
void draw_list(uint16_t* fb, const Column& col, uint32_t c, int x, int w, int top, uint32_t rows) {
    const uint32_t first = first_row(col.selected, col.count, rows);
    const bool bar = col.count > rows;
    const int iw = w - (bar ? 5 : 0);
    for (uint32_t k = 0; k != rows && first + k < col.count; ++k) {
        const uint32_t i = first + k;
        const Cell& cell = col.cells[i];
        const int y = top + int(k) * frame_row_h;
        const bool on = i == col.selected;
        if (on) highlight(fb, c, x, y, iw);
        const bool has_dot = (cell.flags & cell_dot) != 0;
        const Color own = cell.flags & cell_accent ? tone::accent : cell.flags & cell_dim ? tone::dim : tone::fg;
        const int end = font::draw(fb, x + 6, y + 18, cell.text, font::body, ink(c, on, own), under(c, on),
                                   iw - 12 - (has_dot ? 12 : 0));
        if (has_dot) dot(fb, end + 7, y + 13);
    }
    if (bar) {                                   // the scroll rail: where the rows on screen are in the list
        const int th = int(rows) * frame_row_h;
        int kh = int(scale(uint32_t(th), rows, col.count));
        if (kh < 14) kh = 14;
        const int ky = top + int(scale(uint32_t(th - kh), first, col.count - rows));
        fill(fb, x + w - 2, top, 1, th, tone::rail);
        fill(fb, x + w - 3, ky, 3, kh, tone::fg);
    }
}
void draw_values(uint16_t* fb, const Column& col, const Column& list, uint32_t c, int x, int w, int top,
                 uint32_t rows) {
    const uint32_t first = first_row(list.selected, list.count, rows);
    for (uint32_t k = 0; k != rows && first + k < list.count && first + k < col.count; ++k) {
        const uint32_t i = first + k;
        const Cell& cell = col.cells[i];
        const int y = top + int(k) * frame_row_h;
        if (cell.flags & cell_count) {
            if (cell.count) pill(fb, x + 6, y + 18, cell.count);
            continue;
        }
        const bool lit = i == list.selected && (cell.flags & cell_turnable);
        if (lit) highlight(fb, c, x, y, w);
        const Color own = cell.flags & cell_accent   ? tone::accent :
                          cell.flags & cell_dim      ? tone::dim :
                          cell.flags & cell_turnable ? tone::fg :
                                                       tone::ro;
        font::draw(fb, x + 7, y + 18, cell.text, font::body, ink(c, lit, own), under(c, lit), w - 10);
    }
}
}

namespace font {
#if !defined(__bfin__)
uint32_t cuts = 0;
#endif
int width(const char* s, Face face) {
    if (!s) return 0;
    const FaceData d = face_data(face);
    int w = 0;
    for (; *s; ++s) w += advance(glyph(d, static_cast<unsigned char>(*s)));
    return w;
}

int draw(uint16_t* fb, int x, int y, const char* s, Face face, Color fg, Color bg, int max) {
    if (!s) return x;
    const FaceData d = face_data(face);
    Color shade[8];
    for (uint32_t a = 0; a != 8; ++a) shade[a] = blend(bg, fg, a);
    const bool cut = max > 0 && width(s, face) > max;
#if !defined(__bfin__)
    cuts += cut ? 1u : 0u;
    const uint32_t outside = off_screen;
#endif
    const uint8_t* dots = glyph(d, ellipsis);
    const int end = x + max - (cut ? advance(dots) : 0);
    for (; *s; ++s) {
        const uint8_t* g = glyph(d, static_cast<unsigned char>(*s));
        if (cut && x + advance(g) > end) break;
        x += draw_glyph(fb, x, y, d, g, shade);
    }
    if (cut) x += draw_glyph(fb, x, y, d, dots, shade);
#if !defined(__bfin__)
    cuts += off_screen != outside ? 1u : 0u;
#endif
    return x;
}
}

namespace {
// Label i (m1-m4) under the screen.
void label_at(uint16_t* fb, uint32_t i, const char* label, Color color) {
    const int w = font::width(label, font::body);
    int x = label_x[i] - (w >> 1);
    if (x < 6) x = 6;
    if (x > frame_w - 6 - w) x = frame_w - 6 - w;
    font::draw(fb, x, 210, label, font::body, color, black);
}
}

namespace {
void text_mark(uint16_t* fb, int x, int y, const char* s, bool hollow) {
    fill(fb, x, y, mark_w, mark_h, accent);
    if (hollow) fill(fb, x + 1, y + 1, mark_w - 2, mark_h - 2, black);
    font::draw(fb, x + ((mark_w - font::width(s, font::tiny)) >> 1), y + 11, s, font::tiny, hollow ? accent : black,
               hollow ? black : accent);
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
    static const Color red = 0xf986, frame = 0x8c51, level = 0xad55, sign = 0xffff;
    const bool low = mark & battery_low;
    const Color edge = low ? red : frame;
    const int filled = int((mark & battery_level) * 235u + 32u) >> 6; // 22 px * steps / 6: 4, 7, 11, 15, 18, 22
    fill(fb, x, y, 26, mark_h, edge);
    fill(fb, x + 1, y + 1, 24, mark_h - 2, black);
    fill(fb, x + 26, y + 4, 2, 6, edge);
    fill(fb, x + 2, y + 2, filled, mark_h - 4, low ? red : level);
    if (!(mark & battery_charging)) return;
    draw_bolt(fb, x + 8, y + 2, black); // its edge, over the level
    draw_bolt(fb, x + 10, y + 2, black);
    draw_bolt(fb, x + 9, y + 1, black);
    draw_bolt(fb, x + 9, y + 3, black);
    draw_bolt(fb, x + 9, y + 2, sign);
}
}
int marks(uint16_t* fb, int right, int y, const Chrome& c, bool shift) {
    int x = right + mark_gap; // one gap right of the next mark
    if (c.battery) {
        x -= battery_w + mark_gap;
        if (fb) battery_mark(fb, x, y, c.battery);
    }
    if (c.usb) {
        x -= mark_w + mark_gap;
        if (fb) text_mark(fb, x, y, "USB", c.hollow);
    }
    if (c.mtp) {
        x -= mark_w + mark_gap;
        if (fb) text_mark(fb, x, y, "MTP", c.mtp_hollow);
    }
    if (shift) {
        x -= shift_w + mark_gap;
        if (fb) {
            fill(fb, x, y, shift_w, mark_h, tone::fg);
            font::draw(fb, x + 20 - (font::width("shift", font::tiny) >> 1), y + 11, "shift", font::tiny, black,
                       tone::fg);
        }
    }
    return x > right ? right : x;
}

void blank_frame(Frame& f, const char* title, const Chrome* chrome) { // field by field: no memset in the cold build
    f.title = title;
    f.detail = 0;
    f.detail_bad = f.shift = f.no_marks = false;
    f.columns = 0;
    f.column_count = 0;
    f.empty = f.line = f.foot = 0;
    for (uint32_t i = 0; i != 4; ++i) f.labels[i] = "";
    f.lit = 0;
    f.chrome = chrome;
    f.list_keep = 0;
}

namespace {
// f's marks at y (fb 0: not drawn); the right edge of what stands left of them.
int header_marks(uint16_t* fb, const Frame& f, int y) {
    const int right = frame_w - 4;
    const int left = f.chrome && !f.no_marks ? marks(fb, right, y, *f.chrome, f.shift) : right;
    return left == right ? x1 - 4 : left - 8;
}
}
int detail_right(const Frame& f) { return header_marks(0, f, 0); }

uint32_t frame_rows(const Frame& f) { return f.title ? 7u : 6u; }

void draw_frame(uint16_t* fb, const Frame& f) {
    clear(fb, black);
    const bool tall = !f.title;
    // The marks and the detail share one line, centred in the header.
    const int line = tall ? 44 : 26, mark_y = (line - mark_h) >> 1, base = mark_y + 13;
    const int top = tall ? frame_rows_top_home : frame_rows_top;
    // The bottom line: the activity, a note or the power warning in accent, else the foot in grey (where the rows leave
    // room). One of the first three takes the last row's place: the lists show one row fewer, so a list's rail and its
    // selection end above it.
    char said[128];
    const char* note = f.chrome && f.chrome->activity && *f.chrome->activity ? f.chrome->activity :
                       f.line                                                ? plain(said, sizeof(said), f.line) :
                                                                               0;
    if (!note || !*note) note = f.chrome ? f.chrome->power : 0;
    const uint32_t rows = frame_rows(f) - (note ? 1u : 0u);
    // The header: the logo or the title, the marks, the detail left of them, the divider.
    const int right = header_marks(fb, f, mark_y), said_w = f.detail ? font::width(f.detail, font::small) : 0;
    if (tall) logo(fb, 8, 5, accent, white);
    else // cut before it reaches the detail or the marks
        font::draw(fb, 8, base, f.title, font::body, tone::fg, black, right - (said_w ? said_w + 12 : 0) - 8);
    if (said_w)
        font::draw(fb, right - said_w, base, f.detail, font::small, f.detail_bad ? tone::accent : tone::dim, black);
    fill(fb, 0, line, frame_w, 1, tone::divider);
    // The columns, packed to the left.
    int x = x0, widths[max_columns], over = x0 - gap - x1;
    uint32_t used = 0, last = 0;
    for (uint32_t c = 0; c != f.column_count && c != max_columns; ++c) {
        widths[c] = column_width(f, c, rows);
        over += widths[c] + gap;
        if (f.columns[c].list) last = c;
    }
    if (over > 0) widths[last] -= over; // too wide together: the last list's names are cut, its values stay on screen
    for (uint32_t c = 0; c != f.column_count && c != max_columns; ++c) {
        const Column& col = f.columns[c];
        const int w = widths[c];
        if (col.list && !col.count) {
            if (f.empty) font::draw(fb, x + 6, top + 18, f.empty, font::body, tone::dim, black, x1 - x - 10);
            used = 3;
            break;
        }
        if (col.list) {
            draw_list(fb, col, c, x, w, top, rows);
            if (col.count > used) used = col.count;
        } else if (c) draw_values(fb, col, f.columns[c - 1], c, x, w, top, rows);
        x += w + gap;
    }
    if (note) {                                  // a long one in the small face (no wrap: one line)
        const font::Face face = font::width(note, font::body) > x1 - 12 ? font::small : font::body;
        font::draw(fb, 8, 182, note, face, tone::accent, black, x1 - 12);
    } else if (f.foot && *f.foot && top + int(used < rows ? used : rows) * frame_row_h <= 168)
        font::draw(fb, 8, 184, plain(said, sizeof(said), f.foot), font::small, tone::dim, black, x1 - 12);
    // The labels under the screen's m1-m4.
    for (uint32_t i = 0; i != 4; ++i) {
        if (f.labels[i] && *f.labels[i]) label_at(fb, i, f.labels[i], f.lit >> i & 1u ? tone::fg : tone::label);
    }
}

namespace {
// The band's title over its fill (filled px from the left), centred at y 100.
void band_title(uint16_t* fb, const char* title, int filled) {
    fill(fb, 0, 74, frame_w, 40, tone::band);
    fill(fb, 0, 74, filled, 40, tone::band_fill);
    font::draw(fb, (frame_w - font::width(title, font::body)) >> 1, 100, title, font::body, tone::fg, tone::band,
               x1 - 20);
}
// A grey line centred at y in the tiny face (a long one from the left, cut).
void centred_tiny(uint16_t* fb, int y, const char* line) {
    char said[128];
    const char* s = plain(said, sizeof(said), line);
    const int w = font::width(s, font::tiny);
    font::draw(fb, w > x1 - 20 ? 10 : (frame_w - w) >> 1, y, s, font::tiny, tone::ro, black, x1 - 20);
}
}

void draw_hold(uint16_t* fb, const char* title, const char* sub, const char* label, uint32_t done, uint32_t steps) {
    for (uint32_t i = 0; i != framebuffer_halfwords; ++i) fb[i] = Color(fb[i] >> 3 & 0x18e3u); // the page at an eighth
    band_title(fb, title, int(scale(uint32_t(frame_w), done, steps)));
    for (int i = 0; i != 16; ++i) { // the orange x
        fill(fb, 232 + i, 128 + i, 2, 2, tone::accent);
        fill(fb, 246 - i, 128 + i, 2, 2, tone::accent);
    }
    centred_tiny(fb, 164, sub);
    fill(fb, 0, 192, frame_w, 24, black);
    label_at(fb, 3, label, tone::fg);
}

void draw_ask(uint16_t* fb, const char* title, const char* sub, const char* sub2, const char* no, const char* yes) {
    clear(fb, black);
    band_title(fb, title, 0);
    centred_tiny(fb, 136, sub);
    centred_tiny(fb, 152, sub2);
    label_at(fb, 0, no, tone::fg);
    label_at(fb, 3, yes, tone::fg);
}

const char* lower_first(char* out, uint32_t bytes, const char* s) {
    uint32_t n = 0;
    for (; s && s[n] && n + 1 < bytes; ++n) out[n] = s[n];
    out[n] = 0;
    if (n > 1 && out[0] >= 'A' && out[0] <= 'Z' && !(out[1] >= 'A' && out[1] <= 'Z')) out[0] = char(out[0] + 32);
    return out;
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

void draw_lines(uint16_t* fb, const char* title, const char* const* lines, uint32_t count, const char* foot,
                const Chrome* chrome, const char* back) {
    char head[40];
    Frame f;
    blank_frame(f, lower_first(head, sizeof(head), title), chrome);
    f.foot = foot;
    if (back) f.labels[0] = back;
    draw_frame(fb, f);
    int row = 0;
    for (uint32_t i = 0; i != count && row != 7; ++i) { // empty lines take no row
        if (!lines[i] || !*lines[i]) continue;
        char said[128];
        const char* s = plain(said, sizeof(said), lines[i]);
        const font::Face face = font::width(s, font::body) > x1 - 12 ? font::small : font::body;
        font::draw(fb, 8, frame_rows_top + 15 + row++ * frame_row_h, s, face, tone::fg, black, x1 - 12);
    }
}

void draw_crash(uint16_t* fb, const char* title, const char* cause, const char* name, const char* at,
                const char* const* lines, uint32_t count, const char* foot, const Chrome* chrome) {
    const char* const none[1] = {0};
    draw_lines(fb, title, none, 0, 0, chrome);
    const int big = 4; // the 5x7 font at 4: 24 px a character, 28 px tall; "At 0x8ab03d14" is 13 characters, 312 px
    gfx::text(fb, 8, 30, cause, tone::fg, big);
    const font::Face face = font::width(name, font::body) > x1 - 12 ? font::small : font::body;
    font::draw(fb, 8, 76, name, face, tone::fg, black, x1 - 12);
    gfx::text(fb, 8, 82, at, tone::fg, big);
    for (uint32_t i = 0; i != count; ++i)
        font::draw(fb, 8, 126 + int(i) * 18, lines[i], font::body, tone::fg, black, x1 - 12);
    char said[128];
    if (foot && *foot) font::draw(fb, 8, 206, plain(said, sizeof(said), foot), font::small, tone::dim, black, x1 - 12);
}

namespace {
void moving_dot(uint16_t* fb, uint32_t step) {
    const uint32_t across = 40; // as the progress screen's rows
    while (step >= across) step -= across; // (no division: B links no libgcc)
    for (uint32_t i = 0; i != across; ++i) ui::dot(fb, 23 + int(i) * 11, 110, i == step ? tone::accent : tone::dark);
}
}
void draw_checking(uint16_t* fb, uint32_t step) {
    const char* const lines[1] = {checking_line};
    draw_lines(fb, "checking storage", lines, 1, 0, 0);
    moving_dot(fb, step);
}

void draw_waiting(uint16_t* fb, uint32_t step, const Chrome* chrome) {
    const char* const lines[1] = {waiting_line};
    draw_lines(fb, "almost there", lines, 1, 0, chrome);
    moving_dot(fb, step);
    label_at(fb, 3, waiting_skip, tone::fg);
}

void draw_starting(uint16_t* fb, const char* what, const char* why) {
    clear(fb, black);
    logo(fb, (frame_w - 220) >> 1, 70, accent, white); // gfx::logo is 220 px wide
    char line[64];
    const char* const head = "starting ";
    uint32_t n = 0;
    for (; head[n]; ++n) line[n] = head[n];
    for (; what && *what && n + 1 < sizeof(line); ++what) line[n++] = *what;
    line[n] = 0;
    font::draw(fb, (frame_w - font::width(line, font::body)) >> 1, 140, line, font::body, tone::fg, black, x1 - 20);
    if (why && *why) centred_tiny(fb, 166, why);
}

void dot(uint16_t* fb, int x, int y, Color c) {
    fill(fb, x + 1, y, dot_px - 2, 1, c);
    fill(fb, x, y + 1, dot_px, dot_px - 2, c);
    fill(fb, x + 1, y + dot_px - 1, dot_px - 2, 1, c);
}
}}
