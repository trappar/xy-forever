#ifndef XYF_SPAN_CHECK_HPP
#define XYF_SPAN_CHECK_HPP
// The identity check of the stock code XY Forever calls: a span {device address, bytes, CRC-32 of the authenticated
// 1.2.1 image} matches while the code there still has that CRC. Static: an inline (weak) function is a register call
// on Blackfin, which the builder's call audit rejects.
#include "platform/crc32.hpp"
#include "platform/hw.hpp"
#include "spans/span.hpp"
namespace xyf { namespace spans {
static inline uint32_t crc_at(uint32_t address, uint32_t bytes) {
    return crc::update_volatile(0, XYF_PTR(const volatile uint8_t*, address), bytes);
}
// Bit i (mod 32) set: span i differs. 0: every span matches.
template<class T> static uint32_t mismatch(const T (*spans)[3], uint32_t count) {
    uint32_t bits = 0;
    for (uint32_t i = 0; i != count; ++i)
        if (crc_at(spans[i][0], spans[i][1]) != spans[i][2]) bits |= 1u << (i & 31u);
    return bits;
}
template<class T, unsigned N> static uint32_t mismatch(const T (&spans)[N][3]) { return mismatch(spans, N); }
template<unsigned N> static uint32_t mismatch(const Span (&spans)[N]) {
    uint32_t bits = 0;
    for (uint32_t i = 0; i != N; ++i)
        if (crc_at(spans[i].address(), spans[i].bytes()) != spans[i].crc) bits |= 1u << (i & 31u);
    return bits;
}
}}
#endif
