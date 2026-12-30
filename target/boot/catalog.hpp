#ifndef XYF_CATALOG_HPP
#define XYF_CATALOG_HPP
#include <stdint.h>
#include "boot/library.hpp"
// Compact library catalog: processor a encodes its library scan, the link
// carries the bytes (image-transfer path), processor b decodes them for the
// menu. Fixed-size little-endian records with a CRC-32 trailer; decode()
// rejects anything malformed (magic, counts, unterminated strings, CRC).
namespace xyf { namespace catalog {
static const uint32_t magic = 0x33435958u; // "XYC3"
static const uint32_t max_entries = library::max_entries;
static const uint8_t flag_usable = 1, flag_pending = 2, flag_duplicate = 4, flag_content_missing = 8,
                     flag_invalid_record = 16;
static const uint8_t flag_mod_set = 32; // an assembled mod set (a generation): never a base
static const uint8_t flag_loader = 64, flag_no_loader = 128; // loads mods from files, or can't (neither: not known)
struct Item {
    char id[32], name[48], version[32];
    uint8_t kind, flags;                             // flags: 1 usable, 8 content not installed, 16 bad metadata,
                                                     // 32 an assembled mod set; 2 pending, 4 duplicate in inbox
    uint16_t image_kib;                              // os.ldr as its manifest.json has it, in KiB rounded up; 0: not
                                                     // known, no os.ldr, or 64 MiB and more
};
static_assert(sizeof(Item) == 116, "Item layout");
struct Catalog {
    uint32_t count, default_index;                   // default_index = 0xffffffff when none
    Item items[max_entries];
};
inline bool inbox_firmware(const Catalog& c) {
    for (uint32_t i = 0; i < c.count; ++i)
        if (c.items[i].flags & (flag_pending | flag_duplicate)) return true;
    return false;
}
static const uint32_t header_bytes = 16;             // magic, count, default_index, reserved
static const uint32_t max_bytes = header_bytes + max_entries * sizeof(Item) + 4;
// Returns bytes written (0 if capacity is too small).
// storage: the header's reserved word (A's storage start, boot.hpp; 0 before).
uint32_t encode(const library::Library& library, uint8_t* out, uint32_t capacity, uint32_t storage = 0);
bool decode(const uint8_t* data, uint32_t length, Catalog& out);
// The header's reserved word of a catalog decode() accepted (A's storage start).
inline uint32_t reserved(const uint8_t* data) {
    return data[12] | uint32_t(data[13]) << 8 | uint32_t(data[14]) << 16 | uint32_t(data[15]) << 24;
}
}}
#endif
