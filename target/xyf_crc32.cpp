#include "xyf_crc32.hpp"
// Table-driven CRC-32 (IEEE 802.3, reflected 0xedb88320, zlib-compatible).
// The table is constant data (.rodata): no runtime init, no BSS.
#if defined(XYF_SMALL_CRC)
#include "../native/crc32_small.hpp"
namespace xyf { namespace crc {
uint32_t update(uint32_t crc, const uint8_t* data, uint32_t count) {
    return ~xyf_core::crc::small_update(~crc, data, count);
}
uint32_t update_volatile(uint32_t crc, const volatile uint8_t* data, uint32_t count) {
    return ~xyf_core::crc::small_update(~crc, data, count);
}
}}
#else
namespace xyf { namespace crc {
namespace {
// Slicing by four: a byte in lane 0 passes through three more zero bytes
// than one in lane 3. Build all four tables at compile time (C++11).
constexpr uint32_t advance(uint32_t c, unsigned bits) {
    return bits ? advance((c >> 1) ^ ((c & 1) ? 0xedb88320u : 0u), bits - 1) : c;
}
struct Tables {
    uint32_t one[256], two[256], three[256], four[256];
};
template<unsigned... I> constexpr Tables make_tables() {
    return Tables{{advance(I, 8)...}, {advance(I, 16)...}, {advance(I, 24)...}, {advance(I, 32)...}};
}
// Double the index list on each step, from [0] to [0..255].
template<unsigned N, unsigned... I> struct Indices {
    static constexpr Tables build() { return Indices<N / 2, I..., (I + sizeof...(I))...>::build(); }
};
template<unsigned... I> struct Indices<1, I...> {
    static constexpr Tables build() { return make_tables<I...>(); }
};
constexpr Tables table = Indices<256, 0>::build();
}
// Boot images are in uncached memory. Keep one aligned load per word.
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "word loads assume little-endian");
typedef uint32_t __attribute__((may_alias)) Word;
__attribute__((always_inline)) inline uint32_t word_step(uint32_t crc, uint32_t w) {
    crc ^= w;
    return table.four[crc & 255u] ^ table.three[(crc >> 8) & 255u] ^ table.two[(crc >> 16) & 255u] ^
           table.one[crc >> 24];
}
uint32_t update(uint32_t crc, const uint8_t* data, uint32_t count) {
    crc = ~crc;
    uint32_t i = 0;
    for (; i != count && (reinterpret_cast<unsigned long>(data + i) & 3u); ++i)
        crc = table.one[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    for (; count - i >= 4; i += 4) crc = word_step(crc, *reinterpret_cast<const Word*>(data + i));
    for (; i != count; ++i) crc = table.one[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    return ~crc;
}
uint32_t update_volatile(uint32_t crc, const volatile uint8_t* data, uint32_t count) {
    crc = ~crc;
    uint32_t i = 0;
    for (; i != count && (reinterpret_cast<unsigned long>(data + i) & 3u); ++i)
        crc = table.one[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    for (; count - i >= 4; i += 4) crc = word_step(crc, *reinterpret_cast<const volatile Word*>(data + i));
    for (; i != count; ++i) crc = table.one[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    return ~crc;
}
}}

#endif
