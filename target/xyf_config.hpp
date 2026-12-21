#ifndef XYF_CONFIG_HPP
#define XYF_CONFIG_HPP
#include <stdint.h>
// The saved configuration (#197: configured like a BIOS; a pick on the menu is saved at once, the next boot converges
// to it). Freestanding, header only, pure (host-tested through the simulator; processor B's xyf_mods_io reads and
// applies it, usb_service's config job writes it).
// Functions are static: an inline (weak) function is a register call on Blackfin (the builder's call audit).
//
// The in-memory view of the JSON record (key=value lines, LF; json::config_text renders it): base=<library entry id>,
// the firmware the next boot starts, and the content pack lines (xyf_pack_plan.hpp). The record's other fields (its
// mod selection, from before #402) are written empty and not read.
// Save replaces config.json with config.json.part and config.json.old.
namespace xyf { namespace config {
static const char path[] = "/yaffs2/xy-forever/config.json";
static const char old_path[] = "/yaffs2/xy-forever/config.json.old";
static const char part_path[] = "/yaffs2/xy-forever/config.json.part";
static const char* const names[] = {"config.json", "config.json.old"};
static const char* const paths[] = {path, old_path};
static const uint32_t path_count = sizeof(names) / sizeof(names[0]), max_text = 2048;
enum State : uint32_t { unread = 0, none = 1, present = 2, failed = 3 };
struct Record {
    uint32_t state;
    char base[32];
};
static inline bool same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
static inline bool same_n(const char* a, const char* b, uint32_t n) {
    uint32_t i = 0;
    while (i != n && a[i] == b[i]) ++i;
    return i == n;
}
static inline void clear(Record& r, uint32_t state) {
    r.state = state;
    r.base[0] = 0;
}
// The value of key on its own line (key=value), or 0; length in n.
static inline const char* value(const char* t, uint32_t length, const char* key, uint32_t& n) {
    for (uint32_t at = 0; at < length;) {
        uint32_t k = 0;
        while (key[k] && at + k < length && t[at + k] == key[k]) ++k;
        uint32_t end = at;
        while (end < length && t[end] != '\n') ++end;
        if (!key[k] && at + k < length && t[at + k] == '=') {
            n = end - at - k - 1;
            return t + at + k + 1;
        }
        at = end + 1;
    }
    n = 0;
    return 0;
}
static inline void field(const char* t, uint32_t length, const char* key, char* out, uint32_t capacity) {
    uint32_t n = 0, k = 0;
    const char* v = value(t, length, key, n);
    for (; v && k != n && k + 1 < capacity; ++k) out[k] = v[k];
    out[k] = 0;
}
static inline void parse(const char* t, uint32_t length, Record& r) {
    clear(r, present);
    field(t, length, "base", r.base, sizeof(r.base));
}
// Text writer (bounded; ok false when it did not fit).
struct Out {
    char* at;
    char* end;
    bool ok;
};
static inline void put(Out& o, const char* s) {
    while (*s) {
        if (o.at == o.end) {
            o.ok = false;
            return;
        }
        *o.at++ = *s++;
    }
}
static inline void put_number(Out& o, uint32_t v) {     // no division (no libgcc)
    static const uint32_t tens[4] = {1000u, 100u, 10u, 1u};
    char d[6];
    uint32_t n = 0;
    if (v > 9999u) v = 9999u;
    for (uint32_t k = 0; k != 4; ++k) {
        char c = '0';
        while (v >= tens[k]) {
            v -= tens[k];
            ++c;
        }
        if (c != '0' || n || k == 3) d[n++] = c;
    }
    d[n] = 0;
    put(o, d);
}
}}
#endif
