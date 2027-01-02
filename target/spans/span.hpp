#ifndef XYF_SPAN_HPP
#define XYF_SPAN_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
// A row of a span table, {address, bytes, CRC-32} of stock 1.2.1 code, in 8 bytes: the bank (bit 31), the word it
// starts at in the bank (17 bits) and its length in words (14 bits), then the CRC. A table is constexpr: a row that
// would not read back as written fails to compile (a trap is no constant).
namespace xyf { namespace spans {
struct Span {
    uint32_t place, crc;
    constexpr uint32_t address() const { return bank(place >> 31) + ((place >> 14 & 0x1ffffu) << 2); }
    constexpr uint32_t bytes() const { return (place & 0x3fffu) << 2; }
    constexpr Span(uint32_t at, uint32_t length, uint32_t sum) : place(0), crc(sum) {
        const uint32_t ddr = at >= bank(1);
        place = ddr << 31 | ((at - bank(ddr)) >> 2 & 0x1ffffu) << 14 | (length >> 2 & 0x3fffu);
        if (address() != at || bytes() != length || !length) __builtin_trap();
    }

private:
    static constexpr uint32_t bank(uint32_t ddr) { return ddr ? 0x889e0000u : 0x0803c000u; } // the bootloader's DDR, L2
};
static_assert(sizeof(Span) == 8, "a row is 8 bytes");
}}
#endif
