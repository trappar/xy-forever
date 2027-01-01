#ifndef XYF_GFX_HPP
#define XYF_GFX_HPP
#include <stdint.h>
// XY Forever drawing layer: integer-only, freestanding, no stock calls.
// Framebuffer layout follows the stock 1.2.1 plotter 889ee89a: 480 columns
// stored right-to-left, 256 16-bit pixels per column (216 visible rows), so
// pixel (x, y) lives at fb[(479 - x) * 256 + y]. Total 0x3c000 bytes.
namespace xyf { namespace gfx {
typedef uint16_t Color;
static const int width = 480, height = 216, column_stride = 256;
static const uint32_t framebuffer_halfwords = 480u * 256u;
// RGB565 (channel order on the panel unconfirmed; greys are order-independent).
static const Color black = 0x0000, white = 0xffff, grey = 0x8410, dark = 0x2104, accent = 0xfd20;
// The columns something drew, from..to (inclusive; from > to: none), for the cache flush: a run of the framebuffer.
// dots: when not 0, only these columns of a picture made of dots (frame.hpp: 59, 8 px apart) instead.
struct Span {
    int from, to;
    uint32_t dots[2];
};
static const Span whole = {0, width - 1, {0, 0}}, nothing = {width, -1, {0, 0}};
static inline bool empty(const Span& s) { return s.from > s.to && !(s.dots[0] | s.dots[1]); }
inline Color rgb(uint32_t r, uint32_t g, uint32_t b) { return Color((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

void clear(uint16_t* fb, Color color);
void fill(uint16_t* fb, int x, int y, int w, int h, Color color);
// Built-in 5x7 font (ASCII 32..126), cell 6x8 per scale unit. Returns end x.
int text(uint16_t* fb, int x, int y, const char* s, Color color, int scale);
int text_width(const char* s, int scale);
// A symmetric w x h shape. Each row of its top left quarter (including a middle row or column) is
// a sequence of runs: 0x60..0x7f skip 1..32 clear pixels, 0x50..0x5f draw 1..16 solid ones,
// 0x41..0x4e draw one pixel at alpha 1..14 over black. Every byte keeps the 0x40 tag for the data audits.
constexpr int run_pixels(uint8_t run) { return 1 + (run & 32 ? run & 31 : run & 16 ? run & 15 : 0); }
// The generated masks' dimensions, checked at compile time.
constexpr int mask_pixels(const uint8_t* runs, uint32_t n) {
    return n ? run_pixels(*runs) + mask_pixels(runs + 1, n - 1) : 0;
}
// The infinity mark's (a smooth lemniscate, scripts/gen/mark_mask.py): logo_mark here, the saver's in saver.hpp.
struct Mask {
    int w, h;
    const uint8_t* runs;
};
void draw_mask(uint16_t* fb, int x, int y, const Mask& mask, Color color);
extern const Mask logo_mark;
enum class LogoWord { xy, forever };
void logo_word(uint16_t* fb, int x, int y, LogoWord which, Color color, int scale);
// XY Forever mark: the infinity mark (logo_mark) with "XY" and "FOREVER" beside it, logo_height px tall from y,
// left edge at x. Returns the logo width in pixels.
static const int logo_height = 35, logo_gap = 10;
int logo(uint16_t* fb, int x, int y, Color mark, Color word);
}}
#endif
