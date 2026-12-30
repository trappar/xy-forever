#include "boot/catalog.hpp"
#include "content/pack_plan.hpp"
#include "platform/crc32.hpp"
#include "../../native/text.hpp"
namespace xyf { namespace catalog {
namespace {
void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16);
    p[3] = uint8_t(v >> 24);
}
uint32_t get32(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint32_t crc32(const uint8_t* data, uint32_t count) { return crc::update(0, data, count); }
void field(uint8_t* out, uint32_t size, const char* text) {
    uint32_t i = 0;
    for (; text[i] && i + 1 < size; ++i) out[i] = uint8_t(text[i]);
    for (; i != size; ++i) out[i] = 0;
}
bool terminated(const char* s, uint32_t size) {
    for (uint32_t i = 0; i != size; ++i)
        if (!s[i]) return true;
    return false;
}
using xyf_core::text::compare;
}

uint32_t encode(const library::Library& library, uint8_t* out, uint32_t capacity, uint32_t storage) {
    const uint32_t count = library.count > max_entries ? max_entries : library.count;
    const uint32_t bytes = header_bytes + count * sizeof(Item) + 4;
    if (capacity < bytes) return 0;
    uint32_t default_index = 0xffffffffu;
    for (uint32_t i = 0; i != count; ++i)
        if (library.state.default_id[0] && !compare(library.entries[i].id, library.state.default_id)) default_index = i;
    put32(out, magic);
    put32(out + 4, count);
    put32(out + 8, default_index);
    put32(out + 12, storage);
    for (uint32_t i = 0; i != count; ++i) {
        const library::Entry& e = library.entries[i];
        uint8_t* r = out + header_bytes + i * sizeof(Item);
        field(r, 32, e.id);
        field(r + 32, 48, e.info.name);
        field(r + 80, 32, e.info.version);
        r[112] = uint8_t(e.info.kind);
        r[113] = uint8_t((e.usable ? 1 : 0) |
                         (e.pending ? flag_pending | flag_content_missing :
                          e.inbox   ? flag_duplicate :
                                      0) |
                         (e.image_present && e.content_missing && !e.invalid_record ? flag_content_missing : 0) |
                         (e.invalid_record ? flag_invalid_record : 0) |
                         (e.has_info && e.info.has_generation ? flag_mod_set : 0) |
                         (e.info.loader == store::loader_yes ? flag_loader :
                          e.info.loader == store::loader_no  ? flag_no_loader :
                                                               0));
        const uint32_t kib = e.has_info && e.image_present ? packs::kib(e.info.bytes) : 0u;
        const uint32_t image_kib = kib > 0xffffu ? 0u : kib;
        r[114] = uint8_t(image_kib);
        r[115] = uint8_t(image_kib >> 8);
    }
    put32(out + bytes - 4, crc32(out, bytes - 4));
    return bytes;
}

bool decode(const uint8_t* data, uint32_t length, Catalog& out) {
    for (uint32_t i = 0; i != sizeof(out); ++i) reinterpret_cast<char*>(&out)[i] = 0;
    out.default_index = 0xffffffffu;
    if (!data || length < header_bytes + 4 || get32(data) != magic) return false;
    const uint32_t count = get32(data + 4), default_index = get32(data + 8);
    if (count > max_entries || length != header_bytes + count * sizeof(Item) + 4) return false;
    if (default_index != 0xffffffffu && default_index >= count) return false;
    if (get32(data + length - 4) != crc32(data, length - 4)) return false;
    for (uint32_t i = 0; i != count; ++i) {
        const uint8_t* r = data + header_bytes + i * sizeof(Item);
        Item& item = out.items[i];
        for (uint32_t k = 0; k != 112; ++k) reinterpret_cast<uint8_t*>(item.id)[k] = r[k];   // id, name, version
        item.kind = r[112];
        item.flags = r[113];
        item.image_kib = uint16_t(r[114] | r[115] << 8);
        if (!terminated(item.id, 32) || !terminated(item.name, 48) || !terminated(item.version, 32) ||
            !store::valid_id(item.id) || item.kind > store::kind_custom)
            return false;
    }
    out.count = count;
    out.default_index = default_index;
    return true;
}

}}
