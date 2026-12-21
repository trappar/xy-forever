#include "ui/ui_pages.hpp"
#include "ui/ui_gfx.hpp"
namespace xyf { namespace ui {
using namespace gfx;

void usb_mark(uint16_t* fb, int right, int y, bool usb, bool mtp, bool hollow, bool mtp_hollow) {
    if (mtp) {
        fill(fb, right - marks_w, y, mark_w, mark_h, accent);
        if (mtp_hollow) fill(fb, right - marks_w + 1, y + 1, mark_w - 2, mark_h - 2, black);
        text(fb, right - marks_w + 3, y + 2, "MTP", mtp_hollow ? accent : black, 1);
    }
    if (usb) {
        fill(fb, right - mark_w, y, mark_w, mark_h, accent);
        if (hollow) fill(fb, right - mark_w + 1, y + 1, mark_w - 2, mark_h - 2, black);
        text(fb, right - mark_w + 3, y + 2, "USB", hollow ? accent : black, 1);
    }
}

uint32_t scale(uint32_t a, uint32_t b, uint32_t c) {
    // Exact floor(a * b / c): 64-bit product from 16-bit halves, then 64/32
    // shift-subtract division; saturates at 0xffffffff. No 64-bit types, so
    // no libgcc helpers in the cold build.
    if (!c) return 0;
    const uint32_t al = a & 0xffffu, ah = a >> 16, bl = b & 0xffffu, bh = b >> 16;
    const uint32_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint32_t lo = ll, hi = hh, carry = 0;
    const uint32_t mid = lh + hl;
    if (mid < lh) hi += 0x10000u;                      // carry out of the middle sum
    lo += mid << 16;
    if (lo < (mid << 16)) ++carry;
    hi += (mid >> 16) + carry;
    uint32_t q = 0, r = 0;
    for (int bit = 63; bit >= 0; --bit) {
        const uint32_t top = r >> 31;
        r = (r << 1) | ((bit >= 32 ? hi >> (bit - 32) : lo >> bit) & 1u);
        if (top || r >= c) {
            r -= c;
            if (bit >= 32) return 0xffffffffu;           // quotient exceeds 32 bits
            q |= 1u << bit;
        }
    }
    return q;
}

}}
