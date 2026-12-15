#include "xyf_mods.hpp"
#include "xyf_menu.hpp"
#include "xyf_store.hpp"
#include "ui_pages.hpp"
#include "usb_proto_ids.hpp"
#include "xyf_settings.hpp"
#include "../native/mod_job.hpp"
// The Mods page's pure part (xyf_mods.hpp). Every loop is bounded by its input or a fixed size.
namespace xyf { namespace mods {
namespace {
using namespace xyf::menu;
namespace mj = xyf_core::mod_job;
bool same(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
// Unsigned decimal value (at most 9 digits: no overflow); false when it is not one.
bool number(const char* s, uint32_t& out) {
    uint32_t v = 0, n = 0;
    for (; s[n]; ++n) {
        if (s[n] < '0' || s[n] > '9' || n == 9) return false;
        v = v * 10u + uint32_t(s[n] - '0');
    }
    out = v;
    return n != 0;
}
// "0x" and 1-8 hex digits; false when it is not one.
bool hex(const char* s, uint32_t& out) {
    if (s[0] != '0' || s[1] != 'x') return false;
    uint32_t v = 0, n = 2;
    for (; s[n]; ++n) {
        const char c = s[n];
        const uint32_t d = c >= '0' && c <= '9' ? uint32_t(c - '0') :
                           c >= 'a' && c <= 'f' ? uint32_t(c - 'a' + 10) :
                           c >= 'A' && c <= 'F' ? uint32_t(c - 'A' + 10) :
                                                  16u;
        if (d == 16u || n == 10) return false;
        v = v << 4 | d;
    }
    out = v;
    return n > 2;
}
// Copies s (at most max chars) into the pool; the offset, or 0xffff when it does not fit.
uint16_t keep(Page& p, const char* s, uint32_t max) {
    uint32_t n = 0;
    while (s[n] && n < max) ++n;
    if (p.pool_used + n + 1 > pool_bytes) return 0xffffu;
    const uint32_t at = p.pool_used;
    for (uint32_t i = 0; i != n; ++i) p.pool[at + i] = s[i];
    p.pool[at + n] = 0;
    p.pool_used += n + 1;
    return uint16_t(at);
}
// As keep, reusing a text the pool already holds (#292: a kit's versions and authors repeat); 0 for "".
uint16_t keep_shared(Page& p, const char* s, uint32_t max) {
    if (!*s) return 0;
    for (uint32_t at = 1; at < p.pool_used;) {
        uint32_t n = 0;
        while (n < max && s[n] && p.pool[at + n] == s[n]) ++n;
        if ((n == max || !s[n]) && !p.pool[at + n]) return uint16_t(at);
        while (p.pool[at]) ++at;
        ++at;
    }
    return keep(p, s, max);
}
void put(char*& at, const char* end, const char* s) {
    while (*s && at < end) *at++ = *s++;
}
void put_number(char*& at, const char* end, uint32_t v) {
    char d[12];
    decimal(d, v);
    put(at, end, d);
}
bool token_char(char c, bool dot) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || (dot && c == '.');
}
bool token(const char* t, bool dot) {           // mods.apply's job_token: 1-31 of a-z 0-9 _ - (.), alnum first
    uint32_t n = 0;
    for (; t[n]; ++n)
        if (n >= 31 || !token_char(t[n], dot) || (!n && (t[n] == '_' || t[n] == '-' || t[n] == '.'))) return false;
    return n != 0;
}
// Keys of a key=value text into a small record.
struct Fields {
    uint32_t values[9];
    bool have[9];
    const char* const* names;
    uint32_t count, hex;  // hex: bit i, names[i] is "0x" hex (the base's addresses)
    char a[32], b[32];                          // two text fields (base: profile, generation; package: name, machine)
    char list[128];                             // services=
    const char *a_key, *b_key;
    char c[32], d[32], wide[128];               // #292: package: version, profile, source; base: needs_os (wide)
    const char *c_key, *d_key, *wide_key;
};
void visit(void* context, const char* key, const char* value) {
    Fields& f = *static_cast<Fields*>(context);
    for (uint32_t i = 0; i != f.count; ++i)
        if (same(key, f.names[i])) {
            f.have[i] = f.hex >> i & 1u ? hex(value, f.values[i]) : number(value, f.values[i]);
            return;
        }
    char* dest = same(key, f.a_key)    ? f.a :
                 same(key, f.b_key)    ? f.b :
                 same(key, "services") ? f.list :
                 same(key, f.c_key)    ? f.c :
                 same(key, f.d_key)    ? f.d :
                 same(key, f.wide_key) ? f.wide :
                                         0;
    if (!dest) return;
    const uint32_t room = dest == f.list || dest == f.wide ? sizeof(f.list) : sizeof(f.a);
    uint32_t n = 0;
    while (value[n] && n + 1 < room) {
        dest[n] = value[n];
        ++n;
    }
    dest[n] = 0;
}
void clear(Fields& f, const char* const* names, uint32_t count, const char* a, const char* b) {
    for (uint32_t i = 0; i != 9; ++i) {
        f.values[i] = 0;
        f.have[i] = false;
    }
    f.names = names;
    f.count = count;
    f.hex = 0;
    f.a[0] = f.b[0] = f.list[0] = f.c[0] = f.d[0] = f.wide[0] = 0;
    f.a_key = a;
    f.b_key = b;
    f.c_key = f.d_key = f.wide_key = "\x01";   // none (no key is this)
}
bool before(const Package& a, const Package& b) {   // machines by order, then extensions by order
    const bool ea = a.kind == kind_extension, eb = b.kind == kind_extension;
    if (ea != eb) return eb;
    return a.order < b.order;
}
// The display order: kind (Kind order: synths, drums, samplers, effects, players, extensions), then name
// ignoring case, then folder.
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; }
int compare_text(const char* a, const char* b, bool fold) {
    while (*a && (fold ? lower(*a) == lower(*b) : *a == *b)) {
        ++a;
        ++b;
    }
    const unsigned char x = (unsigned char)(fold ? lower(*a) : *a), y = (unsigned char)(fold ? lower(*b) : *b);
    return x == y ? 0 : x < y ? -1 : 1;
}
bool sooner(const Page& p, const Package& a, const Package& b) {
    if (a.kind != b.kind) return a.kind < b.kind;
    const int c = compare_text(text_at(p, a.name), text_at(p, b.name), true);
    return c ? c < 0 : compare_text(text_at(p, a.id), text_at(p, b.id), false) < 0;
}
// list = the sorted rows the filter shows. fresh: filter_on takes what is on now; else it keeps what it listed
// (a row turned off stays until the filter changes).
// The selection stays on its package while listed; on the first row (or none, or unlisted): the first row.
void relist(Page& p, bool fresh) {
    const bool top = !p.listed || p.selected == p.list[0];
    uint32_t n = 0;
    for (uint32_t r = 0; r != p.shown; ++r) {
        Package& m = p.packages[p.sorted[r]];
        const uint8_t had = fresh ? flag_on : flag_listed;
        const bool in =
            p.filter == filter_all || (p.filter == filter_on ? (m.flags & had) != 0 : m.kind + 1u == p.filter);
        m.flags = uint8_t(in ? m.flags | flag_listed : m.flags & ~flag_listed);
        if (in) p.list[n++] = p.sorted[r];
    }
    p.listed = n;
    if (top || p.selected >= p.count || !(p.packages[p.selected].flags & flag_listed))
        p.selected = n ? p.list[0] : no_row;
}
// A toggle: the last result line no longer applies (nor a note: the line shows the status again).
void toggled(Page& p) {
    if (p.view == View::list) p.line = line_none;
}
}

uint32_t position(const Page& p) {
    for (uint32_t r = 0; r != p.listed; ++r)
        if (p.list[r] == p.selected) return r;
    return 0;
}

void set_filter(Page& p, uint32_t filter) {
    p.filter = filter > filter_on ? filter_all : filter;
    relist(p, true);
}

bool all_on(const Page& p) {
    for (uint32_t r = 0; r != p.listed; ++r)
        if (!(p.packages[p.list[r]].flags & flag_on) && available(p, p.packages[p.list[r]])) return false;
    return p.listed != 0;
}

const char* filter_name(uint32_t f) {
    static const char* const names[filter_on + 1] = {"all",     "synths",  "drums",      "samplers",
                                                     "effects", "players", "extensions", "on only"};
    return f <= filter_on ? names[f] : "";
}

uint32_t decimal(char* out, uint32_t v) {
    static const uint32_t tens[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
                                      10000u,      1000u,      100u,      10u,      1u};
    uint32_t n = 0;
    for (uint32_t k = 0; k != 10; ++k) {
        char d = '0';
        while (v >= tens[k]) {
            v -= tens[k];
            ++d;
        }
        if (d != '0' || n || k == 9) out[n++] = d;
    }
    out[n] = 0;
    return n;
}

void reset(Page& p) {
    p.view = View::reading;
    p.count = p.shown = 0;
    p.selected = no_row;
    p.request = request_none;
    p.filter = filter_all;
    p.listed = 0;
    p.profile[0] = p.generation[0] = p.needs_os[0] = 0;
    p.base_other = p.kind_page = p.detail = false;
    p.fact = 0;
    p.limit = p.expanded_limit = p.base_bytes = p.service_count = 0;
    p.pool_used = 1;
    p.pool[0] = 0;              // offset 0: the empty text
    p.line = line_none;
    p.text[0] = 0;
    p.saved_missing = 0;
    p.unknown_ok = false;
}

const char* text_at(const Page& p, uint16_t offset) { return offset < pool_bytes ? p.pool + offset : ""; }

void say(Page& p, Line line, const char* a, const char* b, const char* c) {
    char* at = p.text;
    const char* end = p.text + sizeof(p.text) - 1;
    put(at, end, a);
    put(at, end, b);
    put(at, end, c);
    *at = 0;
    p.line = line;
}

bool available(const Page& p, const Package& m) { return !p.base_other && !m.runs; }
const char* runs_on(const Page& p, const Package& m) { return m.runs ? text_at(p, m.runs) : p.profile; }
void set_base_other(Page& p, const char* sha256) {
    p.base_other = sha256[0] && p.needs_os[0] && !same(sha256, p.needs_os);
}
void author_of(const char* source, char* out, uint32_t room) {
    uint32_t end = 0, slash = 0, before = 0;
    while (source[end] && source[end] != '@') ++end;
    for (uint32_t i = 0; i != end; ++i)
        if (source[i] == '/' && i + 1 != end) {
            before = slash;
            slash = i + 1;
        }
    const uint32_t from = slash ? before : 0, to = slash ? slash - 1 : end;
    uint32_t n = 0;
    for (uint32_t i = from; i < to && n + 1 < room; ++i) out[n++] = source[i];
    out[n] = 0;
}

namespace {
// The selected package on or off (it changed: redraw); never on where it does not run (the line says why).
Effect set_on(Page& p, bool on) {
    if (p.selected >= p.count) return effect_none;
    Package& m = p.packages[p.selected];
    if (((m.flags & flag_on) != 0) == on) return effect_none;
    if (on && !available(p, m)) {
        say(p, line_error, "Not made for this firmware: it runs on ", runs_on(p, m), ".");
        return effect_redraw;
    }
    m.flags ^= flag_on;
    toggled(p);
    return effect_redraw;
}
// A knob turn's next row: clamped to 0 .. last.
uint32_t clamped(uint32_t at, uint32_t last, bool forward) {
    return forward ? (at < last ? at + 1 : last) : at ? at - 1 : 0;
}
}

Effect key(Page& p, uint32_t k, bool pressed) {
    if (k == key_shift) {                       // its labels (SHIFT + m3)
        const bool was = p.shift;
        p.shift = pressed;
        return was != pressed ? effect_redraw : effect_none;
    }
    if (!pressed) return effect_none;
    if (k == key_track1) {                      // m1: back
        if (p.shift) {                          // SHIFT + m1: unknown bases
            p.unknown_ok = !p.unknown_ok;
            say(p, line_info,
                p.unknown_ok ? "Unknown mod bases allowed for the next build." : "Unknown mod bases refused.");
        } else if (p.detail) p.detail = false;
        else if (p.kind_page) p.kind_page = false;
        else return effect_leave;
        return effect_redraw;
    }
    if (k == key_track1 + 2) {                  // SHIFT + m3: every listed row on, or (all on) off
        if (!p.shift || p.detail || !p.listed) return effect_none;
        const bool on = !all_on(p);
        for (uint32_t r = 0; r != p.listed; ++r) {
            Package& m = p.packages[p.list[r]];
            if (on && !available(p, m)) continue;   // #292: never on where it does not run
            m.flags = uint8_t(on ? m.flags | flag_on : m.flags & ~flag_on);
        }
        toggled(p);
        return effect_redraw;
    }
    const bool turn = (k & key_turn) != 0, forward = (k & ~(key_turn | knob_bits)) == key_plus;
    if (!turn && k - key_knob1 >= knobs) return effect_none;
    const uint32_t knob = turn ? turn_knob(k) : k - key_knob1 + 1;
    if (p.detail) {                             // a mod's page: fact . value (only on/off turns)
        if (knob == 1 && turn) {
            const uint32_t to = clamped(p.fact, facts - 1, forward);
            if (to == p.fact) return effect_none;
            p.fact = to;
            return effect_redraw;
        }
        if (knob != 2 || p.fact) return effect_none;
        return set_on(p, turn ? forward : !(p.packages[p.selected].flags & flag_on));
    }
    const uint32_t column = knob - 1 + (p.kind_page ? 1u : 0u);
    if (column == 0) {                          // the kind
        if (!turn) {
            p.kind_page = true;
            return effect_redraw;
        }
        const uint32_t to = clamped(p.filter, filter_on, forward);
        if (to == p.filter) return effect_none;
        set_filter(p, to);
        return effect_redraw;
    }
    if (!p.listed || p.selected >= p.count) return effect_none;
    if (column == 1) {                          // the mod
        if (!turn) {
            p.detail = true;
            p.fact = 0;
            p.line = line_none;
            return effect_redraw;
        }
        const uint32_t at = position(p), to = clamped(at, p.listed - 1, forward);
        if (to == at) return effect_none;
        p.selected = p.list[to];
        return effect_redraw;
    }
    if (column != 2) return effect_none;        // its on/off
    return set_on(p, turn ? forward : !(p.packages[p.selected].flags & flag_on));
}

bool generation_token(const char* t) {
    uint32_t n = 0;
    for (; t[n]; ++n) {
        const char c = t[n];
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (n >= 31 || !(alnum || c == '_' || c == '-' || c == '.') || (!n && !alnum)) return false;
    }
    return n != 0;
}

int compare_generation(const char* a, const char* b) {
    // `<n>.<n>.<n>-<hex>`: numbers compared as numbers up to the '-', then the text.
    while (*a && *a != '-' && *b && *b != '-') {
        uint32_t x = 0, y = 0, nx = 0, ny = 0;
        while (a[nx] >= '0' && a[nx] <= '9' && nx < 9) x = x * 10u + uint32_t(a[nx++] - '0');
        while (b[ny] >= '0' && b[ny] <= '9' && ny < 9) y = y * 10u + uint32_t(b[ny++] - '0');
        if (x != y) return x > y ? 1 : -1;
        if (!nx || !ny) {
            if (*a != *b) return *a > *b ? 1 : -1;
            ++a;
            ++b;
            continue;
        }
        a += nx;
        b += ny;
        if (*a == '.' && *b == '.') {
            ++a;
            ++b;
            continue;
        }
        if (*a != *b) return (*a == '.') ? 1 : (*b == '.') ? -1 : (*a > *b ? 1 : -1);
    }
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b ? 0 : (unsigned char)*a > (unsigned char)*b ? 1 : -1;
}

bool parse_base(Page& p, const char* text, uint32_t length) {
    static const char* const names[9] = {"module_bytes",  "code",         "data",
                                         "state",         "runtime_code", "runtime_data",
                                         "runtime_state", "module_base",  "expanded_module_base"};
    Fields f;
    clear(f, names, 9, "profile", "generation");
    f.wide_key = "needs_os";
    f.hex = 3u << 7;
    if (store::parse_key_values(text, length, visit, &f) < 0) return false;
    for (uint32_t i = 0; i != 7; ++i)
        if (!f.have[i]) return false;
    if (!f.values[0] || !token(f.a, true) || !token(f.b, true)) return false;
    p.limit = f.values[0];
    // The 4 MiB layout's region (the assembler's mod_patch::layout checks the layout itself)
    const uint32_t x = f.values[8], below = f.values[7] - x;
    p.expanded_limit = f.have[7] && f.have[8] && x && x < f.values[7] && below <= 0x10000000u ? p.limit + below : 0u;
    p.base_bytes = f.values[1] + f.values[2] + f.values[3] + f.values[4] + f.values[5] + f.values[6];
    for (uint32_t i = 0; i != 32; ++i) {
        p.profile[i] = f.a[i];
        p.generation[i] = f.b[i];
    }
    uint32_t n = 0;                             // 64 hex digits, else unknown
    for (; n != 64 && ((f.wide[n] >= '0' && f.wide[n] <= '9') || (f.wide[n] >= 'a' && f.wide[n] <= 'f')); ++n)
        p.needs_os[n] = f.wide[n];
    p.needs_os[n == 64 && !f.wide[64] ? 64 : 0] = 0;
    return true;
}

bool parse_services(Page& p, const char* text, uint32_t length) {
    p.service_count = 0;
    uint32_t i = 0;
    while (i < length) {
        uint32_t end = i;
        while (end < length && text[end] != '\n') ++end;
        if (text[i] != '#' && end > i) {
            char line[128];
            uint32_t n = 0;
            for (uint32_t k = i; k < end && n + 1 < sizeof(line); ++k)
                if (text[k] != '\r') line[n++] = text[k];
            line[n] = 0;
            char* word = line;
            uint32_t bytes = 0, fields = 0;
            char* name = 0;
            for (char* at = line;; ++at) {
                const bool last = !*at;
                if (*at != ' ' && !last) continue;
                *at = 0;
                if (!name) name = word;
                else if (*word) {
                    char* eq = word;
                    while (*eq && *eq != '=') ++eq;
                    if (*eq) {
                        *eq = 0;
                        uint32_t v = 0;
                        if ((same(word, "code") || same(word, "data") || same(word, "state")) && number(eq + 1, v)) {
                            bytes += v;
                            ++fields;
                        }
                    }
                }
                if (last) break;
                word = at + 1;
            }
            if (!name || !*name || fields != 3 || p.service_count == max_services) return false;
            const uint16_t at = keep(p, name, 31);
            if (at == 0xffffu) return false;
            p.service_names[p.service_count] = at;
            p.service_bytes[p.service_count++] = bytes;
        }
        i = end + 1;
    }
    return true;
}

int add_package(Page& p, const char* folder) {
    if (p.count == max_packages || same(folder, "base")) return -1;
    const bool extension = folder[0] == 'e' && folder[1] == 'x' && folder[2] == 't' && folder[3] == '-';
    const char* id = extension ? folder + 4 : folder;
    if (!store::valid_id(id)) return -1;
    const uint16_t at = keep(p, id, 31);
    if (at == 0xffffu) return -1;
    Package& m = p.packages[p.count];
    m.id = at;
    m.name = 0;
    m.kind = extension ? kind_extension : kind_other;
    m.flags = 0;
    m.order = 0;
    m.services[0] = m.services[1] = 0;
    m.bytes = 0;
    m.version = m.author = m.runs = 0;
    return int(p.count++);
}

bool parse_package(Page& p, uint32_t index, const char* text, uint32_t length) {
    static const char* const names[5] = {"order", "objects", "code", "data", "state"};
    static const char* const kinds[6] = {"synth", "drum", "sample", "effect", "player", "extension"};
    if (index >= p.count) return false;
    Package& m = p.packages[index];
    Fields f;
    clear(f, names, 5, "name", "machine");
    f.c_key = "version";
    f.d_key = "profile";
    f.wide_key = "source";
    if (store::parse_key_values(text, length, visit, &f) < 0) return false;
    for (uint32_t i = 0; i != 5; ++i)
        if (!f.have[i]) return false;
    uint32_t kind = kind_other;
    for (uint32_t i = 0; i != 6; ++i)
        if (same(f.b, kinds[i])) kind = i;
    if (kind == kind_other || (kind == kind_extension) != (m.kind == kind_extension)) return false;
    uint32_t services[2] = {0, 0};
    if (!same(f.list, "-")) {
        for (char* word = f.list;;) {
            char* at = word;
            while (*at && *at != ',') ++at;
            const bool more = *at == ',';
            *at = 0;
            for (uint32_t s = 0; s != p.service_count; ++s)
                if (same(word, text_at(p, p.service_names[s]))) services[s >> 5] |= 1u << (s & 31);
            if (!more) break;
            word = at + 1;
        }
    }
    const uint16_t name = keep(p, *f.a ? f.a : text_at(p, m.id), name_chars);
    if (name == 0xffffu) return false;
    char author[24];
    author_of(f.wide, author, sizeof(author));
    const uint16_t version = keep_shared(p, f.c, 31), by = keep_shared(p, author, sizeof(author) - 1);
    const uint16_t runs = *f.d && !same(f.d, p.profile) ? keep_shared(p, f.d, 31) : 0;
    if (version == 0xffffu || by == 0xffffu || runs == 0xffffu) return false;
    m.version = version;
    m.author = by;
    m.runs = runs;
    m.name = name;
    m.kind = uint8_t(kind);
    m.order = uint16_t(f.values[0] > 0xffffu ? 0xffffu : f.values[0]);
    m.services[0] = services[0];
    m.services[1] = services[1];
    m.bytes = f.values[2] + f.values[3] + f.values[4] + 8u * f.values[1];
    m.flags |= flag_read;
    uint32_t r = p.shown;                       // insert in build order
    while (r && before(m, p.packages[p.rows[r - 1]])) {
        p.rows[r] = p.rows[r - 1];
        --r;
    }
    p.rows[r] = uint8_t(index);
    r = p.shown;                                // and in the display order (one insertion: bounded per read)
    while (r && sooner(p, m, p.packages[p.sorted[r - 1]])) {
        p.sorted[r] = p.sorted[r - 1];
        --r;
    }
    p.sorted[r] = uint8_t(index);
    ++p.shown;
    relist(p, false);
    return true;
}

uint32_t shared(const Page& p) {
    uint32_t services[2] = {0, 0}, total = 0;
    for (uint32_t r = 0; r != p.shown; ++r) {
        const Package& m = p.packages[p.rows[r]];
        if (!(m.flags & flag_on)) continue;
        services[0] |= m.services[0];
        services[1] |= m.services[1];
    }
    for (uint32_t s = 0; s != p.service_count; ++s)
        if (services[s >> 5] >> (s & 31) & 1u) total += p.service_bytes[s];
    return total;
}

uint32_t used(const Page& p) {
    uint32_t total = p.base_bytes + shared(p);
    for (uint32_t r = 0; r != p.shown; ++r) {
        const Package& m = p.packages[p.rows[r]];
        if (m.flags & flag_on) total += m.bytes;
    }
    return total;
}

uint32_t memory_limit(const Page& p) { return p.expanded && p.expanded_limit ? p.expanded_limit : p.limit; }

uint32_t memory_row(const Page& p, bool read) {
    using namespace xyf::settings;
    if (p.expanded) return memory_expanded;     // it can always go back to standard
    if (!p.limit) return read ? memory_unavailable : memory_reading;
    return p.expanded_limit ? memory_standard : memory_unavailable;
}

const char* flip_memory(Page& p, bool read) {
    using namespace xyf::settings;
    const uint32_t row = memory_row(p, read);
    if (row == memory_reading) return "Still reading the mod packages.";
    if (row == memory_unavailable) return "These mod packages have no 4 MiB layout.";
    p.expanded = !p.expanded;
    toggled(p);
    return 0;
}

uint32_t chosen(const Page& p, bool extensions) {
    uint32_t n = 0;
    for (uint32_t r = 0; r != p.shown; ++r) {
        const Package& m = p.packages[p.rows[r]];
        if ((m.flags & flag_on) && (m.kind == kind_extension) == extensions) ++n;
    }
    return n;
}

const char* build_refusal(const Page& p) {
    if (p.view == View::reading) return "Still reading the mod packages.";
    if (!p.limit) return "No mod packages to build from.";
    const uint32_t machines = chosen(p, false), extensions = chosen(p, true);
    if (!machines) return "Turn on at least one machine first.";
    if (machines > max_machines) return "At most 64 machines in one build.";
    if (extensions > max_extensions) return "At most 8 extensions in one build.";
    if (p.expanded && !p.expanded_limit) return "4 MiB mod memory needs newer mod packages: set it to 2 MiB.";
    if (used(p) > memory_limit(p)) return "Too big for the mods memory: turn some mods off.";
    return 0;
}

bool changed(const Page& p) {
    if (p.saved_missing || p.expanded != p.expanded_saved) return true;
    for (uint32_t r = 0; r != p.shown; ++r) {
        const uint8_t f = p.packages[p.rows[r]].flags;
        if (!(f & flag_on) != !(f & flag_saved)) return true;
    }
    return false;
}

const char* save_refusal(const Page& p) {
    if (p.view == View::reading) return "Still reading the mod packages.";
    return chosen(p, false) + chosen(p, true) ? build_refusal(p) : 0;
}

uint32_t request(const Page& p, const char* base, bool unverified, bool expanded, uint8_t which, char* name,
                 uint32_t name_capacity, uint8_t* out, uint32_t capacity) {
    {
        char* at = name;
        const char* end = name + name_capacity - 1;
        uint32_t count = 0;
        for (uint32_t r = 0; r != p.shown; ++r) count += p.packages[p.rows[r]].flags & which ? 1u : 0u;
        put(at, end, "Mods: ");
        put_number(at, end, count);
        *at = 0;
    }
    uint32_t n = 0;
    bool fits = true;
    auto add = [&](const char* s) {
        for (; *s; ++s) {
            if (n == capacity) {
                fits = false;
                return;
            }
            out[n++] = uint8_t(*s);
        }
    };
    auto end_field = [&]() {
        if (n == capacity) fits = false;
        else out[n++] = 0;
    };
    add(base);
    end_field();
    add(p.profile);
    end_field();
    add(p.generation);
    end_field();
    for (uint32_t pass = 0; pass != 2; ++pass) {
        bool first = true;
        for (uint32_t r = 0; r != p.shown; ++r) {
            const Package& m = p.packages[p.rows[r]];
            if (!(m.flags & which) || (m.kind == kind_extension) != (pass == 1)) continue;
            if (!first) add(",");
            add(text_at(p, m.id));
            first = false;
        }
        end_field();
    }
    add(name);
    end_field();
    const uint32_t flags = (unverified ? 1u : 0u) | (expanded ? 2u : 0u);
    for (uint32_t i = 0; i != 4; ++i) {
        if (n == capacity) fits = false;
        else out[n++] = uint8_t(flags >> (8 * i));
    }
    return fits ? n : 0;
}

Effect progress_key(Progress& r, uint32_t k, bool pressed) {
    if (!pressed || (as_play(k & ~key_turn) != key_stop && k != key_track1) || r.cancel)
        return effect_none; // only STOP or m1 (#187), once: the running step stops (#291), what is done stays done
    r.cancel = 1;
    if (r.job_commit || r.save_stage) stop_later(r); // the library commit, installing content, saving: to the end
    return effect_redraw;
}

void stop_later(Progress& r) {
    r.cancel = 1;
    char* at = r.note;
    put(at, r.note + sizeof(r.note) - 1, "Stopping after the changes.");
    *at = 0;
}

void reading_line(Page& p, uint32_t at) {
    char a[12], tail[24];
    tail[0] = ' ';
    tail[1] = 'o';
    tail[2] = 'f';
    tail[3] = ' ';
    decimal(a, at);
    const uint32_t n = 4 + decimal(tail + 4, p.count);
    tail[n] = '.';
    tail[n + 1] = '.';
    tail[n + 2] = '.';
    tail[n + 3] = 0;
    say(p, line_info, "Reading mod packages: ", a, tail);
}

void start_refused(Page& p, uint32_t status, uint32_t missing) {
    using namespace xyf::usbp;
    const char* why = status == s_busy        ? "busy (a job, an upload or a save is running): try again." :
                      status == s_link        ? "the storage side did not answer." :
                      status == s_bad_request ? "the request was refused (names or counts)." :
                      status == s_state && missing == missing_ids_taken ?
                                                "both mod slots are in use by the default and boot-once." :
                      status == s_state       ? "XY Forever cannot start a job now." :
                      status == s_unsupported ? "the mod packages need a newer XY Forever." :
                                                0;
    if (status == s_not_found)
        why = missing == 1 ? "the base firmware has no os.ldr." :
              missing == 2 ? "content.sha256 missing beside the base." :
              missing == 3 ? "content/op1_factory.json is missing." :
              missing == 4 ? "the mod base package is missing." :
              missing == 5 ? "the mod packages are in an older layout: push them again." :
                             "an input is missing.";
    if (why) {
        say(p, line_error, "Build failed: ", why);
        return;
    }
    char d[12];
    decimal(d, status);
    say(p, line_error, "Build failed: status ", d, ".");
}

void job_ended(Page& p, const char* name, uint32_t phase, uint32_t error, uint32_t status, uint32_t debris) {
    if (phase == uint32_t(mj::Phase::done)) {   // committed; an assembled set is never installed
        say(p, line_done, "Built: ", name, " (content not installed yet).");
        return;
    }
    if (phase == uint32_t(mj::Phase::cancelled)) {
        say(p, line_info, debris ? "Stopped: leftovers stay in tmp/." : "Stopped: nothing kept.");
        return;
    }
    using E = mj::Error;
    const E e = E(error);
    const char* why = 0;
    if (error == 21) why = "the storage side stopped answering.";                       // usb_service job_link_error
    else if (e == E::content && status == uint32_t(xyf_core::mod_content::Status::catalog))
        why = "mods need OP-XY 1.2.1's own op1_factory.json."; // #407: the as-found catalog
    else if (e == E::content && status == uint32_t(xyf_core::mod_content::Status::official))
        why = "a mod would replace official content.";
    else if ((e == E::patch || e == E::base) && status == uint32_t(xyf_core::mod_patch::Status::unverified)) {
        say(p, line_error, "Unknown mod base: SHIFT + m1 on the Mods page allows it.");
        return;
    } else if (e == E::patch && status == uint32_t(xyf_core::mod_patch::Status::stock))
        why = "the base firmware is not the stock image the mods need.";
    else if (e == E::link && status == uint32_t(xyf_core::mod_link::Status::capacity))
        why = "the mods do not fit in the mods memory.";
    else if (e == E::open || e == E::read || e == E::truncated) why = "a package file is missing or unreadable.";
    else if (e == E::list || e == E::unlisted || e == E::sha256) why = "a package file is damaged.";
    else if (e == E::write || e == E::rename || e == E::verify) why = "writing to storage failed.";
    if (why) {
        say(p, line_error, "Build failed: ", why);
        return;
    }
    static const char* const errors[21] = {"none",      "argument",  "path",  "region",   "open",   "read",
                                           "truncated", "size",      "list",  "unlisted", "sha256", "info",
                                           "base",      "link",      "patch", "content",  "write",  "rename",
                                           "verify",    "cancelled", "image"};
    char line[40];
    char* at = line;
    put(at, line + sizeof(line) - 1, error < 21 ? errors[error] : "error");
    put(at, line + sizeof(line) - 1, " ");
    put_number(at, line + sizeof(line) - 1, status);
    *at = 0;
    say(p, line_error, "Build failed: ", line, ".");
}

// The stages' shares of the bar and typical device times: the simulator's stage times of real one- and
// seven-mod builds (the published set, measured in the simulator before #233), averaged as
// shares and scaled to the device's 9 s and 12 s; the near-instant stages (start, content, finish, commit)
// get a small floor so the bar visibly passes them.
namespace {
//                                  start  inputs    link  patch content   write   check finish commit
const uint32_t shares[bar_stages] = {10000, 230000, 150000, 20000, 10000, 280000, 260000, 20000, 20000};
const uint16_t times[bar_stages] = {100, 2400, 1600, 200, 100, 2900, 2700, 200, 200};
}
uint32_t stage_share(uint32_t i) { return i < bar_stages ? shares[i] : 0; }
uint32_t stage_ms(uint32_t i) { return i < bar_stages ? times[i] : 0; }

Measure measure(const Progress& p) {
    if (p.reading || p.mb) return measure_count;
    if (p.steps) return p.job_total || p.counted ? measure_count : measure_time; // counted: its count not known yet
    if (!p.save || ((p.save & save_build) && !p.save_stage)) return measure_stages; // a build (the Mods page's alone)
    return p.save_stage == 2 || !p.job_total ? measure_time : measure_count;
}

uint32_t plan_bar(const Progress& p) {
    const uint32_t steps = p.plan_steps > 1000 ? 1000u : p.plan_steps;
    if (steps < 2 || !p.plan_now) return p.bar;
    const uint32_t now = p.plan_now > steps ? steps : p.plan_now;
    return ui::scale(bar_full, (now - 1) * bar_full + p.bar, steps * bar_full);
}

uint32_t progress(Progress& p, uint32_t ms) {
    p.ms = ms;
    if (p.bar_of != p.plan_now) { // #418: a new plan step, its own bar from 0
        p.bar_of = p.plan_now;
        p.bar = 0;
        p.bar_step = ~0u;
        p.pass_from = 0;
    }
    const uint32_t total = p.job_total ? p.job_total : 1u, done = p.job_done > total ? total : p.job_done;
    uint32_t value;
    switch (measure(p)) {
    case measure_count: {
        if (!p.job_total) return p.bar; // its count not known yet: the bar waits for it, never ahead
        const uint32_t phase = p.job_phase < 31 ? p.job_phase : 31;
        if (!(p.passes >> phase & 1)) { // one pass: exactly the count the screen shows
            value = ui::scale(bar_full, done, total);
            break;
        }
        // #418: a job of several passes over one file: each its share of the step's bar, from the first one the step
        // saw (the setup checks the OS in one step and copies it in the next), so the bar never goes back
        if (!p.pass_from) p.pass_from = phase;
        const uint32_t ahead = p.passes & ~((1u << p.pass_from) - 1u), before = ahead & ((1u << phase) - 1u);
        if (!(ahead >> phase & 1)) return p.bar; // a pass of a job after the step's first one: the bar holds
        uint32_t n_before = 0, n_ahead = 0; // (no popcount: B links no libgcc)
        for (uint32_t bits = ahead; bits; bits &= bits - 1u) ++n_ahead;
        for (uint32_t bits = before; bits; bits &= bits - 1u) ++n_before;
        value = ui::scale(bar_full, n_before * total + done, n_ahead * total);
        break;
    }
    case measure_time: {
        const uint32_t key = 0xff000000u | (p.job_phase & 0xffu);
        if (p.bar_step != key) {
            p.bar_step = key;
            p.bar_since = ms;
        }
        const uint32_t t = ms - p.bar_since;
        value = ui::scale(bar_full, t, t + plan_step_ms);
        break;
    }
    default: { // a build's stages
        const uint32_t stage = p.job_commit ? 8u : p.job_phase > 7 ? 7u : p.job_phase;
        const uint32_t step = stage << 16 | (done > 0xffffu ? 0xffffu : done);
        if (step != p.bar_step) {
            p.bar_step = step;
            p.bar_since = ms;
        }
        uint32_t base = 0;
        for (uint32_t i = 0; i != stage; ++i) base += shares[i];
        const uint32_t share = shares[stage];
        const uint32_t from = base + ui::scale(share, done, total);
        const uint32_t to = done < total ? base + ui::scale(share, done + 1, total) : from;
        // Within the step: t / (t + typical step time, at least 0.5 s) of its width, which keeps moving and stays
        // below its end.
        const uint32_t step_ms = ui::scale(times[stage], 1, total), t = ms - p.bar_since;
        const uint32_t typical = step_ms < 500 ? 500 : step_ms;
        value = from + ui::scale(to - from, t, t + typical);
    }
    }
    if (value > p.bar) p.bar = value > bar_full ? bar_full : value;
    return p.bar;
}

const char* phase_text(uint32_t phase) {
    static const char* const names[11] = {"Starting", "Reading inputs", "Linking", "Patching", "Content",  "Writing",
                                          "Checking", "Finishing",      "Done",    "Failed",   "Cancelled"};
    return phase < 11 ? names[phase] : "";
}
}}
