#include "platform/crc32.hpp"
#include "../../native/boot_zero.hpp"
// Table-driven CRC-32 (IEEE 802.3, reflected 0xedb88320, zlib-compatible).
namespace xyf { namespace crc {
namespace {
constexpr void fill(Tables& t) {
    for (uint32_t i = 0; i != 256; ++i) {
        uint32_t crc = i;
        for (uint32_t bit = 0; bit != 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        t.entry[i] = crc;
    }
    // each later table: the one before, and one more zero byte
    for (uint32_t i = 0; i != 3 * 256; ++i) t.entry[256 + i] = (t.entry[i] >> 8) ^ t.entry[t.entry[i] & 0xffu];
}
}
#if defined(__ADSPBLACKFIN__)
Tables tables XYF_BOOT_ZERO __attribute__((aligned(32))) = {}; // whole cache lines
void make_tables() { fill(tables); }
#else
namespace {
constexpr Tables filled() {
    Tables t = {};
    fill(t);
    return t;
}
}
constexpr Tables tables = filled();
#endif
namespace {
constexpr const uint32_t (&table)[4 * 256] = tables.entry; // the look-ups below use the first 256
}
// Boot images are CRC'd from uncached memory: aligned input is read a word at a time
// (one data load per 4 bytes instead of 4; the table lookups are unchanged).
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "word loads assume little-endian");
typedef uint32_t __attribute__((may_alias)) Word;
#if defined(__ADSPBLACKFIN__) // the Blackfin compiler (host builds may define __bfin__)
extern "C" uint32_t xyf_crc32_words(uint32_t running, const void* words, uint32_t count, const uint32_t* table);
#elif defined(__ARM_FEATURE_CRC32) // a Mac's tests and simulator: less work than the table
inline uint32_t xyf_crc32_words(uint32_t running, const void* words, uint32_t count, const uint32_t*) {
    for (const Word* w = static_cast<const Word*>(words); count; --count) running = __builtin_arm_crc32w(running, *w++);
    return running;
}
#else
__attribute__((always_inline)) inline uint32_t word_step(uint32_t crc, uint32_t w) {
    crc ^= w;
    crc = table[crc & 0xffu] ^ (crc >> 8);
    crc = table[crc & 0xffu] ^ (crc >> 8);
    crc = table[crc & 0xffu] ^ (crc >> 8);
    return table[crc & 0xffu] ^ (crc >> 8);
}
inline uint32_t xyf_crc32_words(uint32_t running, const void* words, uint32_t count, const uint32_t*) {
    for (const Word* w = static_cast<const Word*>(words); count; --count) running = word_step(running, *w++);
    return running;
}
#endif
uint32_t update(uint32_t crc, const uint8_t* data, uint32_t count) {
    crc = ~crc;
    uint32_t i = 0;
    for (; i != count && (reinterpret_cast<unsigned long>(data + i) & 3u); ++i)
        crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    if (const uint32_t words = (count - i) / 4) {
        crc = xyf_crc32_words(crc, data + i, words, table);
        i += 4 * words;
    }
    for (; i != count; ++i) crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    return ~crc;
}
uint32_t update_volatile(uint32_t crc, const volatile uint8_t* data, uint32_t count) {
    crc = ~crc;
    uint32_t i = 0;
    for (; i != count && (reinterpret_cast<unsigned long>(data + i) & 3u); ++i)
        crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    // aligned image words read together, which keeps uncached loads consecutive
    for (uint32_t words[16]; count - i >= 4;) {
        const uint32_t n = count - i < sizeof(words) ? (count - i) / 4 : 16;
        const volatile Word* const from = reinterpret_cast<const volatile Word*>(data + i);
        for (uint32_t k = 0; k != n; ++k) words[k] = from[k];
        crc = xyf_crc32_words(crc, words, n, table);
        i += 4 * n;
    }
    for (; i != count; ++i) crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    return ~crc;
}
}}
