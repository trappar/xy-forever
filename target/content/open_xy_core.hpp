#ifndef XYF_OPEN_XY_CORE_HPP
#define XYF_OPEN_XY_CORE_HPP
#include <stdint.h>
// Open-XY's core as a file of its own: one .xymod package of the kind `core` beside modules/. The os.ldr of such a build
// only starts it, and stops at its boot screen without it. The format is Open-XY's (its docs/core.md); this reads what
// the starter checks first: the header's size, format and kind, the firmware number that starts the EDIT section, and the
// whole file's CRC-32. Pure: no storage, no stock call.
namespace xyf { namespace open_xy_core {
static const char path[] = "/yaffs2/open-xy/core.xymod";
static const uint32_t header_bytes = 32, row_bytes = 16, max_file = 4u << 20;
static const uint32_t magic = 0x444d5958u;                // "XYMD"
static const uint32_t format = header_bytes << 16 | 4u;   // the header's size and the format's version
static const uint32_t kind_core = 6, edit_tag = 0x54494445u; // "EDIT"

static inline uint32_t word(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
// The firmware number the package in d (the whole file, n bytes) was made for; 0: no whole core package.
static inline uint32_t firmware(const uint8_t* d, uint32_t n) {
    if (n < header_bytes || n > max_file || word(d) != magic || word(d + 4) != format || word(d + 8) != n ||
        word(d + 28) != kind_core)
        return 0;
    const uint32_t sections = word(d + 16) & 0xffffu;
    if (sections > (n - header_bytes) / row_bytes) return 0;
    for (uint32_t i = 0; i != sections; ++i) {
        const uint8_t* row = d + header_bytes + i * row_bytes;
        if (word(row) != edit_tag) continue;
        const uint32_t at = word(row + 4), bytes = word(row + 8);
        return at <= n && bytes >= 4 && bytes <= n - at ? word(d + at) : 0;
    }
    return 0;
}
// The header's CRC-32; its word is set to zero, as it was when the file's CRC-32 was taken.
static inline uint32_t take_crc(uint8_t* d) {
    const uint32_t crc = word(d + 12);
    for (uint32_t i = 12; i != 16; ++i) d[i] = 0;
    return crc;
}
}}
#endif
