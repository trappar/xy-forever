#ifndef XYF_COPY_HPP
#define XYF_COPY_HPP
#include <stdint.h>
// Bytes from one buffer to another a word at a time, whatever their alignment (Blackfin faults on an unaligned load):
// a byte loop costs about 8 cycles a byte on the OP-XY. Static: an inline (weak) function is a register call on
// Blackfin, which the builder's call audit rejects.
namespace xyf { namespace bytes {
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "shifted words assume little-endian");
typedef uint32_t __attribute__((may_alias)) Word;
static void copy(uint8_t* to, const uint8_t* from, uint32_t n) {
    if (n >= 16) {
        for (; reinterpret_cast<uintptr_t>(to) & 3u; --n) *to++ = *from++;
        const uint32_t odd = uint32_t(reinterpret_cast<uintptr_t>(from) & 3u);
        Word* out = reinterpret_cast<Word*>(to);
        const Word* in = reinterpret_cast<const Word*>(from - odd); // whole words, each holding a byte of from's
        const uint32_t words = n >> 2;
        if (!odd) {
            uint32_t i = words >> 2;
            for (; i; --i, in += 4, out += 4) {
                const uint32_t a = in[0], b = in[1], c = in[2], d = in[3];
                out[0] = a;
                out[1] = b;
                out[2] = c;
                out[3] = d;
            }
            for (i = words & 3u; i; --i) *out++ = *in++;
        } else {
            const uint32_t down = 8 * odd, up = 32 - down;
            uint32_t held = *in++;
            for (uint32_t i = words; i; --i) {
                const uint32_t next = *in++;
                *out++ = held >> down | next << up;
                held = next;
            }
        }
        to += 4 * words;
        from += 4 * words;
        n &= 3u;
    }
    for (; n; --n) *to++ = *from++;
}
}}
#endif
