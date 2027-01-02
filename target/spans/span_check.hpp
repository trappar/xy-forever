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
typedef uint32_t __attribute__((may_alias)) Row[3]; // a table's words are unsigned long in some files
uint32_t mismatch(const Row* rows, uint32_t count);
uint32_t mismatch(const Span* spans, uint32_t count);
template<class T, unsigned N> static uint32_t mismatch(const T (&spans)[N][3]) {
    static_assert(sizeof(T) == 4, "a row is three words");
    return mismatch(reinterpret_cast<const Row*>(spans), N);
}
template<unsigned N> static uint32_t mismatch(const Span (&spans)[N]) { return mismatch(spans, uint32_t(N)); }
}}
#endif
