#ifndef XYF_TFW_PARTS_HPP
#define XYF_TFW_PARTS_HPP
#include "../../native/input.hpp"
#include "platform/crc32.hpp"
// A .tfw sent in parts: only the byte ranges the import reads (tfw.plan names them). The file is those bytes in order,
// then a table (u32 offset in the whole package, u32 bytes, for each part), then a 16-byte end: magic, the parts, the
// whole package's bytes, and the CRC-32 of the table and the end's first 12 bytes. It starts with the package's own
// header, whose sizes are the whole package's, so a reader that does not know parts refuses it by its length.
namespace xyf { namespace tfw_parts {
using xyf_core::Byte;
using xyf_core::U32;
const U32 magic = 0x54505958u; // "XYPT"
const U32 max_parts = 500, end_bytes = 16, part_bytes = 8;
struct Part {
    U32 at, bytes, from; // from: where the part is in the file
};
struct Parts {
    U32 count, package; // count 0: a whole package
    Part part[max_parts];
};
__attribute__((always_inline)) inline U32 get32(const Byte* p) {
    return U32(p[0]) | U32(p[1]) << 8 | U32(p[2]) << 16 | U32(p[3]) << 24;
}

// The table of a file sent in parts. False: it has none, or a wrong one (it is read as a whole package, and refused).
inline bool load(const xyf_core::input::Reader& file, Parts& parts) {
    parts.count = 0;
    Byte end[end_bytes], entry[part_bytes];
    if (file.size < end_bytes || !xyf_core::input::read(file, file.size - end_bytes, end, end_bytes)) return false;
    const U32 count = get32(end + 4), package = get32(end + 8);
    if (get32(end) != magic || !count || count > max_parts || file.size - end_bytes < count * part_bytes) return false;
    const U32 table = file.size - end_bytes - count * part_bytes;
    U32 crc = 0, from = 0, next = 0;
    for (U32 i = 0; i != count; ++i) {
        if (!xyf_core::input::read(file, table + i * part_bytes, entry, part_bytes)) return false;
        crc = crc::update(crc, entry, part_bytes);
        const U32 at = get32(entry), bytes = get32(entry + 4);
        if (!bytes || at < next || at > package || bytes > package - at || bytes > table - from) return false;
        parts.part[i] = {at, bytes, from};
        next = at + bytes;
        from += bytes;
    }
    crc = crc::update(crc, end, 12);
    if (from != table || parts.part[0].at || crc != get32(end + 12)) return false;
    parts.package = package;
    parts.count = count;
    return true;
}

// The part holding offset, searched from the last one used; 0: that byte was not sent.
inline const Part* find(const Parts& parts, U32 offset, U32& last) {
    if (last >= parts.count || offset < parts.part[last].at) last = 0;
    for (U32 i = last; i != parts.count && parts.part[i].at <= offset; ++i)
        if (offset - parts.part[i].at < parts.part[i].bytes) {
            last = i;
            return &parts.part[i];
        }
    return 0;
}

// One range added to a plan, after the ones before it. A short gap is sent too, and so is any once the table is full.
inline void add(Parts& parts, U32 at, U32 end) {
    if (end > parts.package) end = parts.package;
    if (parts.count) {
        Part& p = parts.part[parts.count - 1];
        const U32 had = p.at + p.bytes;
        if (end <= had) return;
        if (at <= had || at - had <= 1024 || parts.count == max_parts) {
            p.bytes = end - p.at;
            return;
        }
    }
    parts.part[parts.count++] = {at, end - at, 0};
}
}}
#endif
