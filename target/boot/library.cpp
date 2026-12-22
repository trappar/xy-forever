#include "boot/library.hpp"
#include "../../native/text.hpp"
namespace xyf { namespace library {
namespace {
using xyf_core::text::compare;
void copy(char* out, uint32_t capacity, const char* in) {
    uint32_t i = 0;
    for (; in[i] && i + 1 < capacity; ++i) out[i] = in[i];
    out[i] = 0;
}
bool append(char* out, uint32_t& at, const char* s) {
    for (; *s; ++s) {
        if (at + 1 >= detail::path_capacity) return false;
        out[at++] = *s;
    }
    out[at] = 0;
    return true;
}
// Byte-wise swap: a struct assignment would compile to memcpy (not linked cold).
void swap(void* a, void* b, uint32_t n) {
    char* x = static_cast<char*>(a);
    char* y = static_cast<char*>(b);
    for (uint32_t i = 0; i != n; ++i) {
        const char t = x[i];
        x[i] = y[i];
        y[i] = t;
    }
}
}

namespace detail {
const char root[] = "/yaffs2/xy-forever";

void reset(Library& out) {
    for (uint32_t i = 0; i != sizeof(out); ++i) reinterpret_cast<char*>(&out)[i] = 0;
}
bool path(char* out, const char* a, const char* b, const char* c, const char* d) {
    uint32_t at = 0;
    out[0] = 0;
    return append(out, at, a) && append(out, at, b) && append(out, at, c) && append(out, at, d);
}
void add_entry(Library& out, const char* name) {
    if (!compare(name, ".") || !compare(name, "..")) return;
    if (!store::valid_id(name) || out.count == max_entries) {
        ++out.skipped;
        return;
    }
    for (uint32_t i = 0; i != out.count; ++i)
        if (!compare(out.entries[i].id, name)) {
            ++out.skipped;
            return;
        }
    copy(out.entries[out.count].id, sizeof(out.entries[0].id), name);
    ++out.count;
}
void sort(Library& out) {                          // insertion sort by id (count <= 16)
    for (uint32_t i = 1; i < out.count; ++i)
        for (uint32_t j = i; j && compare(out.entries[j].id, out.entries[j - 1].id) < 0; --j)
            swap(&out.entries[j], &out.entries[j - 1], sizeof(Entry));
}
void apply_state(Library& out, state::Source source, uint8_t* text, uint32_t length) {
    state::Choice choice;                               // fold into the running choice
    const char* from = reinterpret_cast<const char*>(&out.state);
    char* to = reinterpret_cast<char*>(&choice.state);
    for (uint32_t i = 0; i != sizeof(out.state); ++i) to[i] = from[i];
    choice.source = state::Source(out.state_source);
    choice.seq = out.state_seq;
    state::consider(choice, source, reinterpret_cast<char*>(text), length);
    if (choice.source == state::Source(out.state_source) && choice.seq == out.state_seq && out.has_state) return;
    if (choice.source == state::source_none) return;
    from = reinterpret_cast<const char*>(&choice.state);
    to = reinterpret_cast<char*>(&out.state);
    for (uint32_t i = 0; i != sizeof(out.state); ++i) to[i] = from[i];
    out.state_source = choice.source;
    out.state_seq = choice.seq;
    out.has_state = true;
}
void finish(Library& out, Entry& e) {
    e.machines = e.has_info && e.info.has_machines ? e.info.machines : 0;
    e.usable = e.image_present && !e.content_missing && !e.invalid_record;
    if (!e.usable) ++out.skipped;
    if (!e.has_info || !e.info.name[0]) copy(e.info.name, sizeof(e.info.name), e.id);
}
}

int32_t find(const Library& library, const char* id) {
    if (!id || !*id) return -1;
    for (uint32_t i = 0; i != library.count; ++i)
        if (!compare(library.entries[i].id, id)) return int32_t(i);
    return -1;
}

Choice boot_choice(const Library& library, uint32_t& index) {
    const int32_t once = find(library, library.state.once);
    if (once >= 0 && library.entries[once].usable) {
        index = uint32_t(once);
        return Choice::once;
    }
    const int32_t fallback = find(library, library.state.default_id);
    if (fallback >= 0 && library.entries[fallback].usable) {
        index = uint32_t(fallback);
        return Choice::by_default;
    }
    index = 0;
    return Choice::menu;
}
}}

namespace xyf { namespace firmware_inbox {
// Same size limit as a pending pack's id. Only literal, printable inbox file names.
bool archive_name(const char* name) {
    uint32_t n = 0;
    if (!name) return false;
    for (; name[n]; ++n) {
        const uint8_t c = uint8_t(name[n]);
        if (n == 63 || c < 32 || c > 126 || c == '/' || c == '\\' || c == ':') return false;
    }
    return n > 4 && xyf_core::text::same_ignoring_case(name + n - 4, ".tfw") &&
           !xyf_core::text::contains_ignoring_case(name, n, "bootloader");
}
bool preview(const uint8_t* h, uint32_t size, Preview& p) {
    if (size < 0x45 || h[0] != 0xba || h[1] != 0xbe || h[2] != 0xca || h[3] != 0xfe || h[64] != 0xbe || h[65] != 0xef ||
        h[66] != 0xca || h[67] != 0xfe || h[68] != 1)
        return false;
    uint32_t* fields = p.fields;
    for (uint32_t i = 0; i < 4; ++i) fields[i] = uint32_t(h[8 + 2 * i]) | uint32_t(h[9 + 2 * i]) << 8;
    char* version = p.version;
    for (uint32_t i = 0; i < 4; ++i) {
        if (i == 3 && !fields[i]) break;
        if (i) *version++ = i == 3 ? '+' : '.';
        uint32_t value = fields[i];
        static const uint16_t places[5] = {10000, 1000, 100, 10, 1};
        char* start = version;
        for (uint32_t place : places) {
            char digit = '0';
            while (value >= place) {
                ++digit;
                value -= place;
            }
            if (version != start || digit != '0' || place == 1) *version++ = digit;
        }
    }
    *version = 0;
    char* id = p.id;
    for (const char* s = "opxy-"; *s; ++s) *id++ = *s;
    for (const char* s = p.version; *s; ++s) {
        if (*s == '.' || *s == '+') {
            if (version - p.version > 5) *id++ = '-';
        } else *id++ = *s;
    }
    *id = 0;
    return true;
}
}}
