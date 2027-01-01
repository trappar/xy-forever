#include "ui/pages.hpp"
namespace xyf { namespace ui {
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
    // A quotient of at least 2^32 overflows. Otherwise hi is already the remainder
    // after the first 32 bits. Each step replaces one bit of lo with a quotient bit.
    if (hi >= c) return 0xffffffffu;
    for (uint32_t i = 0; i != 32; ++i) {
        const uint32_t top = hi >> 31;
        hi = (hi << 1) | (lo >> 31);
        lo <<= 1;
        if (top || hi >= c) {
            hi -= c;
            lo |= 1u;
        }
    }
    return lo;
}

}}
