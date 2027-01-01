#include "content/open_xy_mods.hpp"
#include "platform/crc32.hpp"
#include "../../native/text.hpp"
namespace xyf { namespace open_xy {
namespace xt = xyf_core::text;
namespace {
struct Span {
    uint32_t at, end;
};
// A JSON text read in place, front to back: ok goes false at the first thing that is not JSON (every call after that
// does nothing). Objects: open('{'), then member(key) until it is false, taking each value.
struct Json {
    const char* s;
    uint32_t n, at, values, depth, deepest;
    bool ok, first;
    Json(const char* text, uint32_t from, uint32_t to)
        : s(text), n(to), at(from), values(0), depth(0), deepest(0), ok(true), first(false) {}
    bool fail() { return ok = false; }
    char peek() {
        while (at < n && (s[at] == ' ' || s[at] == '\n' || s[at] == '\r' || s[at] == '\t')) ++at;
        return ok && at < n ? s[at] : 0;
    }
    bool take(char c) {
        if (peek() != c) return false;
        ++at;
        return true;
    }
    bool string(Span& raw) { // what is between the quotes, as written
        if (!take('"')) return fail();
        raw.at = at;
        for (; at < n && s[at] != '"'; ++at) {
            if (uint8_t(s[at]) < 0x20) return fail();
            if (s[at] != '\\') continue;
            if (++at >= n) return fail();
            const char c = s[at];
            if (c == 'u') {
                for (uint32_t k = 0; k != 4; ++k)
                    if (++at >= n || xt::hex_digit(xt::lower(s[at])) == 16) return fail();
            } else if (c != '"' && c != '\\' && c != '/' && c != 'b' && c != 'f' && c != 'n' && c != 'r' && c != 't')
                return fail();
        }
        if (at >= n) return fail();
        raw.end = at++;
        return true;
    }
    bool open(char c) {
        if (!take(c)) return fail();
        ++values;
        if (++depth > deepest) deepest = depth;
        first = true;
        return true;
    }
    // The next element of the container open now, or false at its end (c: what closes it).
    bool more(char c) {
        if (!ok) return false;
        if (take(c)) {
            first = false;
            --depth;
            return false;
        }
        if (!first && !take(',')) return fail();
        first = false;
        return true;
    }
    bool member(Span& key) {
        if (!more('}') || !string(key)) return false;
        ++values;
        return take(':') || fail();
    }
    uint32_t digits() {
        const uint32_t from = at;
        while (at < n && s[at] >= '0' && s[at] <= '9') ++at;
        return at - from;
    }
    bool number() {
        if (at < n && s[at] == '-') ++at;
        const uint32_t from = at, whole = digits();
        if (!whole || (whole > 1 && s[from] == '0')) return fail();
        if (at < n && s[at] == '.') {
            ++at;
            if (!digits()) return fail();
        }
        if (at < n && (s[at] == 'e' || s[at] == 'E')) {
            ++at;
            if (at < n && (s[at] == '+' || s[at] == '-')) ++at;
            if (!digits()) return fail();
        }
        return true;
    }
    bool word(const char* w) {
        for (; *w; ++w, ++at)
            if (at >= n || s[at] != *w) return fail();
        return true;
    }
    // Any value, whole. Containers by a bit each (32 deep at most), never by calling itself: the stack is small.
    bool skip(Span& value) {
        peek();
        value.at = at;
        const uint32_t base = depth;
        uint32_t objects = 0;
        for (;;) {
            Span text;
            const char c = peek();
            if (c == '{' || c == '[') {
                if (depth - base == 32) return fail();
                open(c);
                objects = objects << 1 | (c == '{');
            } else {
                ++values;
                if (c == '"' ? !string(text) :
                    c == 't' ? !word("true") :
                    c == 'f' ? !word("false") :
                    c == 'n' ? !word("null") :
                               !number())
                    return false;
            }
            while (depth != base && !(objects & 1 ? member(text) : more(']'))) { // each container that ends here
                if (!ok) return false;
                objects >>= 1;
            }
            if (depth == base) break;
        }
        value.end = at;
        return ok;
    }
    bool ended() { return ok && !peek() && at == n; }
    bool is(const Span& v, const char* text) const { return xt::same(s + v.at, v.end - v.at, text); }
    bool object(const Span& v) const { return s[v.at] == '{'; }
    // A JSON string value's text into out (room bytes, cut): what the font can't draw as '?'. "" for anything else.
    void text(const Span& v, char* out, uint32_t room) const {
        uint32_t o = 0;
        if (s[v.at] == '"')
            for (uint32_t i = v.at + 1; i + 1 < v.end && o + 1 < room; ++i) {
                uint8_t c = uint8_t(s[i]);
                if (c >= 0x80 && c < 0xc0) continue; // inside a character
                if (c == '\\') {
                    c = uint8_t(s[++i]);
                    if (c == 'u') i += 4;
                    if (c != '"' && c != '\\' && c != '/') c = '?';
                }
                out[o++] = c < 0x20 || c > 0x7e ? '?' : char(c);
            }
        out[o] = 0;
    }
};
uint32_t word_at(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
uint32_t decimal(const char* s, uint32_t n) { // digits alone, else ~0
    uint32_t v = 0;
    for (uint32_t i = 0; i != n; ++i) {
        if (s[i] < '0' || s[i] > '9' || i == 6) return ~0u;
        v = v * 10 + uint32_t(s[i] - '0');
    }
    return n ? v : ~0u;
}
// "0.6" as one number that sorts; 0 when it is not a version.
uint32_t version_word(const char* s) {
    uint32_t dot = 0;
    while (s[dot] && s[dot] != '.') ++dot;
    if (!s[dot]) return 0;
    const uint32_t major = decimal(s, dot), minor = decimal(s + dot + 1, xt::length(s + dot + 1));
    return major > 0x7fffu || minor > 0xffffu ? 0 : (major << 16 | minor);
}
uint32_t hex_word(const char* s) {
    uint8_t b[4];
    if (!xt::hex_bytes(s, xt::length(s), b, 4)) return 0;
    return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
}
// The value of name (n bytes) in the object v of j; false: none, or v is no object.
bool field_named(const Json& j, const Span& v, const char* name, uint32_t n, Span& out) {
    if (!j.object(v)) return false;
    Json o(j.s, v.at, v.end);
    Span key, value;
    bool found = false;
    o.open('{');
    while (o.member(key) && o.skip(value))
        if (key.end - key.at == n) {
            uint32_t i = 0;
            while (i != n && j.s[key.at + i] == name[i]) ++i;
            if (i != n) continue;
            out = value;
            found = true;
        }
    return found && o.ok;
}
bool field(const Json& j, const Span& v, const char* name, Span& out) {
    return field_named(j, v, name, xt::length(name), out);
}
bool same_field(const Json& j, const Span& v, const char* name, const char* text) {
    Span f;
    return field(j, v, name, f) && j.is(f, text);
}
// A record: text whole as JSON, its root an object of this schema (quoted, as written). version: its schema_version
// (~0: none, or not a whole number).
bool record(const char* text, uint32_t n, const char* schema, Json& j, Span& root, uint32_t& version) {
    if (!n || !j.skip(root) || !j.ended() || !j.object(root) || !same_field(j, root, "schema", schema)) return false;
    Span v;
    version = field(j, root, "schema_version", v) ? decimal(text + v.at, v.end - v.at) : ~0u;
    return true;
}
struct Settings {
    uint32_t state, values, deepest;
    Span root, modules, options; // modules, options: at == end when it has none
};
void parse(const char* text, uint32_t n, Settings& s) {
    Json j(text, 0, n);
    uint32_t version = 0;
    s.state = s_damaged;
    s.modules.at = s.modules.end = s.options.at = s.options.end = 0;
    if (!record(text, n, "\"open-xy.settings\"", j, s.root, version)) return;
    s.values = j.values;
    s.deepest = j.deepest;
    const bool modules = field(j, s.root, "modules", s.modules), options = field(j, s.root, "options", s.options);
    const bool usable = (!modules || j.object(s.modules)) && (!options || j.object(s.options));
    if (version != ~0u && version > 1) {
        s.state = s_newer;
        if (!usable) s.modules.end = s.modules.at;
    } else if (version == 1 && usable) s.state = s_ok;
}
bool past_limits(const Settings& s, uint32_t n, uint32_t enabled) {
    return n > max_settings || s.values > max_values || enabled > max_enabled;
}
// Damaged file, whatever the loader called it; reasons that also depend on the other mods.
bool in(uint32_t set, uint32_t reason) { return reason < 32 && (set >> reason & 1u); }
const uint32_t damage = 1u << 2 | 1u << 3 | 1u << 4 | 1u << 12 | 1u << 13 | 1u << 14 | 1u << 15 | 1u << 16,
               shared = 1u << 17 | 1u << 18 | 1u << 19 | 1u << 23 | 1u << 28 | 1u << 29;
const uint32_t off = 22, crashed = 24, no_mods = 25, no_numbers = 26; // (the status says "off" for the last two too)
// Whether role's reason is about the file that is there now.
bool current(const Row& r, uint32_t role) {
    const bool file = (r.flags & f_file) != 0;
    if (r.last_crc[role]) return file && (r.flags & f_crc) && r.crc == r.last_crc[role];
    // a row without a CRC-32 tells less: the loader found no file, or no package in it, and now there is one
    return r.reason[role] == 1 ? !file : !in(damage, r.reason[role]) || !file || r.problem != p_none;
}
// Where the row of id (n bytes) is in t.place, or would be.
uint16_t& place_of(Table& t, const char* id, uint32_t n) {
    uint32_t at = 0x811c9dc5u; // FNV-1a
    for (uint32_t i = 0; i != n; ++i) at = (at ^ uint8_t(id[i])) * 0x01000193u;
    at ^= at >> 16;
    for (;; ++at) {
        uint16_t& row = t.place[at & (places - 1)];
        if (row == no_row || xt::same(id, n, t.rows[row].id)) return row;
    }
}
struct Out {
    char* s;
    uint32_t n, room;
    void put(char c) {
        if (n < room) s[n] = c;
        ++n;
    }
    void put(const char* t) {
        while (*t) put(*t++);
    }
    void put(const char* from, uint32_t at, uint32_t end) {
        while (at < end) put(from[at++]);
    }
};
}

void clear(Table& t) {
    t.count = t.settings = t.has_status = t.offers[0] = t.offers[1] = t.files = t.filter = t.shown = 0;
    t.more = t.over = t.over_sent = false;
    t.held = held_none;
    for (uint32_t i = 0; i != places; ++i) t.place[i] = no_row;
}

uint32_t row_of(Table& t, const char* id, uint32_t n, bool make) {
    uint16_t& place = place_of(t, id, n);
    if (place != no_row) return place;
    if (!make || !n || n >= sizeof(t.rows[0].id) || t.count == max_rows) return no_row;
    Row& r = t.rows[t.count];
    for (uint32_t i = 0; i != n; ++i) r.id[i] = id[i];
    r.id[n] = 0;
    xt::copy(r.name, r.id);
    r.version[0] = r.kind[0] = 0;
    r.print = r.marked = r.mark = 0;
    r.crc = r.size = r.needs = r.last_crc[0] = r.last_crc[1] = 0;
    r.other[0] = r.other[1] = no_row;
    r.reason[0] = r.reason[1] = r.refused = r.listed = r.flags = r.problem = 0;
    r.kept = 0;
    place = uint16_t(t.count);
    return t.count++;
}

void list_begin(Table& t) {
    t.more = false;
    for (uint32_t i = 0; i != t.count; ++i) t.rows[i].flags &= uint8_t(~(f_seen | f_head));
}
bool list_file(Table& t, const char* name, uint32_t n, uint32_t size) {
    static const char tail[] = ".xymod";
    const uint32_t cut = sizeof(tail) - 1;
    if (n <= cut || name[0] == '.' || !xt::same(name + n - cut, cut, tail)) return false; // (._x: a computer's own)
    const uint32_t i = row_of(t, name, n - cut, true);
    if (i == no_row) {
        t.more = true; // (or a name no mod can have: too long for an ID)
        return false;
    }
    t.rows[i].flags |= f_seen;
    t.rows[i].size = size;
    return true;
}
void list_end(Table& t) {
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        if (r.flags & f_seen) r.flags |= f_file;
        else file_gone(r);
    }
}

uint32_t print_of(uint32_t inode, uint32_t size, const uint8_t* data, uint32_t n) {
    uint8_t own[8];
    for (uint32_t i = 0; i != 8; ++i) own[i] = uint8_t((i < 4 ? inode : size) >> 8 * (i & 3u));
    const uint32_t crc = crc::update(crc::update(0, own, 8), data, n);
    return crc ? crc : 1u;
}
void file_gone(Row& r) {
    r.flags &= uint8_t(~(f_file | f_crc | f_head));
    r.print = r.kept = 0;
    unmark(r);
    turn(r, (r.flags & f_saved) != 0);
}
void unread(Row& r) {
    xt::copy(r.name, r.id);
    r.version[0] = r.kind[0] = 0;
    r.needs = 0;
    r.flags = uint8_t((r.flags & ~f_crc) | f_head);
    r.problem = p_unread;
}
bool head(Row& r, const uint8_t* d, uint32_t n, uint32_t& at, uint32_t& bytes) {
    unread(r);
    r.problem = p_damaged;
    if (r.size < header_bytes || n < header_bytes || d[0] != 'X' || d[1] != 'Y' || d[2] != 'M' || d[3] != 'D' ||
        word_at(d + 8) != r.size)
        return true;
    r.crc = word_at(d + 12);
    r.flags |= f_crc;
    if ((word_at(d + 4) & 0xffffu) != format) { // a newer Open-XY may well read it: only the loader can say
        r.problem = p_none;
        return true;
    }
    at = word_at(d + 20);
    bytes = word_at(d + 24);
    if (at < header_bytes || at > r.size || !bytes || bytes > max_manifest || bytes > r.size - at) return true;
    if (at + bytes > n) return false;
    manifest(r, reinterpret_cast<const char*>(d) + at, bytes);
    return true;
}
void manifest(Row& r, const char* text, uint32_t n) {
    Json j(text, 0, n);
    Span root, v;
    uint32_t version = 0;
    r.problem = p_damaged;
    char own[24];
    if (!record(text, n, "\"open-xy.module\"", j, root, version) || !field(j, root, "id", v)) return;
    j.text(v, own, sizeof(own));
    if (field(j, root, "kind", v)) j.text(v, r.kind, sizeof(r.kind));
    const uint32_t most = xt::same(r.kind, "extension") ? 19 : 15, length = xt::length(own);
    bool valid = length && length <= most && own[0] >= 'a' && own[0] <= 'z';
    for (uint32_t i = 0; i != length; ++i)
        valid = valid && ((own[i] >= 'a' && own[i] <= 'z') || (own[i] >= '0' && own[i] <= '9') || own[i] == '_');
    if (!valid) {
        r.kind[0] = 0;
        return;
    }
    xt::copy(r.name, own);
    static const char* const names[2] = {"name", "title"}; // an extension's own longer name is its title
    for (uint32_t i = 0; i != 2; ++i) {
        char name[sizeof(r.name)];
        name[0] = 0;
        if (field(j, root, names[i], v)) j.text(v, name, sizeof(name));
        if (name[0]) xt::copy(r.name, name);
    }
    if (xt::same(r.kind, "sample")) xt::copy(r.kind, "sampler");
    if (!xt::same(own, r.id)) {
        xt::copy(r.version, own);
        r.problem = p_misnamed;
        return;
    }
    r.problem = p_none;
    if (field(j, root, "version", v)) j.text(v, r.version, sizeof(r.version));
    if (xt::same(r.version, "0.0.0")) r.version[0] = 0; // what the builder writes for a mod without one
    if (field(j, root, "imports", v) && field(j, v, "open-xy", v)) {
        char needs[16];
        j.text(v, needs, sizeof(needs));
        r.needs = version_word(needs);
    }
}

void about(const char* text, uint32_t n, char* out, uint32_t room) {
    Json j(text, 0, n);
    Span root, v;
    uint32_t version = 0, o = 0;
    out[0] = 0;
    if (!record(text, n, "\"open-xy.module\"", j, root, version) || !field(j, root, "description", v) ||
        text[v.at] != '"')
        return;
    for (uint32_t i = v.at + 1; i + 1 < v.end && o + 1 < room; ++i) { // (an escape is whole: string() has checked it)
        uint32_t c = uint8_t(text[i]);
        if (c == '\\') {
            c = uint8_t(text[++i]);
            if (c == 'u') {
                c = 0;
                for (uint32_t k = 0; k != 4; ++k) c = c << 4 | xt::hex_digit(xt::lower(text[++i]));
            } else if (c != '"' && c != '\\' && c != '/') c = ' '; // \n, \t and the like
        }
        if (c == '\n' || c == '\t' || c == '\r') c = ' ';
        if (c < ' ' || c > '~' || (c == ' ' && (!o || out[o - 1] == ' '))) continue;
        out[o++] = char(c);
    }
    if (o && out[o - 1] == ' ') --o;
    out[o] = 0;
}

void read_settings(Table& t, const char* text, uint32_t n) {
    for (uint32_t i = 0; i != t.count; ++i) { // bit f_seen: a change not saved yet (it stays)
        Row& r = t.rows[i];
        r.flags = uint8_t((r.flags & ~(f_saved | f_seen)) | (edited(r) ? f_seen : 0));
    }
    Settings s;
    parse(text, n, s);
    t.settings = n ? s.state : uint32_t(s_ok);
    uint32_t on_n = 0;
    if (n && s.state != s_damaged && s.modules.end != s.modules.at) {
        Json j(text, s.modules.at, s.modules.end);
        Span key, value;
        j.open('{');
        while (j.member(key) && j.skip(value)) {
            const bool enabled = same_field(j, value, "enabled", "true");
            on_n += enabled;
            const uint32_t i = row_of(t, text + key.at, key.end - key.at, enabled);
            if (i == no_row) continue;
            t.rows[i].flags = uint8_t((t.rows[i].flags & ~f_saved) | (enabled ? f_saved : 0));
        }
    }
    t.over = n && s.state == s_ok && past_limits(s, n, on_n);
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        const bool now = (r.flags & f_saved) != 0;
        if (!(r.flags & f_seen) || fixed(t)) {
            turn(r, now);
            r.mark = uint8_t((r.mark & ~m_was) | (now ? m_was : 0)); // (a computer changed it since it was marked)
        }
        if (fixed(t)) unmark(r);
        r.flags &= uint8_t(~f_seen);
    }
}

bool settings_whole(const char* text, uint32_t n) {
    Settings s;
    if (n) parse(text, n, s);
    return n && s.state != s_damaged;
}
void settings_unread(Table& t) {
    t.settings = s_unread;
    for (uint32_t i = 0; i != t.count; ++i) {
        t.rows[i].flags &= uint8_t(~(f_on | f_saved));
        unmark(t.rows[i]);
    }
}
void put_back(Table& t, bool additions) {
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        if (!additions || stays(r)) turn(r, (r.flags & f_saved) != 0);
        if (!additions) unmark(r);
    }
}
uint32_t wire(const char* text, uint32_t n, char* out) {
    uint32_t o = 0;
    for (uint32_t i = 0; i < n;) {
        uint32_t end = i;
        while (end < n && text[end] != ',') ++end;
        const bool mark = text[i] == '!' && end - i > 10;
        const uint32_t id = end - (mark ? i + 10 : i);
        if (o + (mark ? 2 * id + 5 : id + 1) >= switches_bytes) break; // (switches has seen to it)
        if (o) out[o++] = ',';
        for (uint32_t twice = mark ? 2 : 1; twice--;) {
            if (mark && twice) out[o++] = '-';
            else if (mark) {
                out[o++] = ',';
                out[o++] = '!';
                out[o++] = uint32_t(text[i + 1] - '0') & mark_on ? '+' : '-';
            }
            for (uint32_t k = end - id; k != end; ++k) out[o++] = text[k];
        }
        i = end + 1;
    }
    return o;
}
Switches switches(Table& t, char* out) {
    static const char digits[] = "0123456789abcdef";
    uint32_t n = 0, sent = 0, marks = 0, marks_sent = 0; // sent: its bytes as wire has it; marks: the marks' alone
    out[0] = 0;
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        if (!(r.flags & f_file)) {
            turn(r, (r.flags & f_saved) != 0);
            unmark(r);
        }
        if (!gone(r) && !edited(r)) continue;
        uint32_t id = 0;
        for (const char* c = r.id; *c; ++c, ++id)
            if (*c < ' ' || *c > '~' || *c == ',' || *c == '"' || *c == '\\') return sw_bad;
        const uint32_t at = n, bytes = id + (gone(r) ? 10 : 1), says = gone(r) ? 2 * id + 5 : id + 2;
        n += bytes + (n != 0); // (a comma)
        sent += says;
        if (gone(r)) {
            marks += bytes + (marks != 0);
            marks_sent += says;
        }
        if (n >= switches_bytes || sent >= switches_bytes) continue; // (none after it fits either)
        char* o = out + at;
        if (at) *o++ = ',';
        *o++ = gone(r) ? '!' : on(r) ? '+' : '-';
        if (gone(r)) *o++ = digits[(on(r) ? mark_on : 0u) | (r.mark & (m_was | m_failed))];
        for (uint32_t k = 32; gone(r) && k; k -= 4) *o++ = digits[r.marked >> (k - 4) & 15u];
        for (const char* c = r.id; *c; ++c) *o++ = *c;
        *o = 0;
    }
    return n < switches_bytes && sent < switches_bytes           ? sw_fit :
           marks < switches_bytes && marks_sent < switches_bytes ? sw_many :
                                                                   sw_bad;
}
void switch_mods(Table& t, const char* text, bool own) {
    while (*text) {
        uint32_t n = 0;
        while (text[n] && text[n] != ',') ++n;
        const bool marks = own && *text == '!' && n > 10;
        const uint32_t id = marks ? 10 : 1;
        const uint32_t i =
            n > 1 && (marks || *text == '+' || *text == '-') ? row_of(t, text + id, n - id, false) : no_row;
        if (i != no_row) {
            Row& r = t.rows[i];
            uint8_t b[4];
            const uint32_t digit = uint32_t(text[1] - '0');
            if (!marks) {
                turn(r, *text == '+');
                if (!own) unmark(r);
            } else if (digit < 8 && xt::hex_bytes(text + 2, 8, b, 4)) {
                r.marked = uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
                r.mark = uint8_t(digit & (m_was | m_failed));
                turn(r, (digit & mark_on) != 0);
            }
        }
        text += text[n] ? n + 1 : n;
    }
}
bool unsaved(const Table& t) {
    for (uint32_t i = 0; i != t.count; ++i)
        if (due(t.rows[i])) return true;
    return false;
}
bool drop_marks(Table& t) {
    bool any = false;
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        if (!gone(r) || !r.print || r.print == r.marked) continue;
        unmark(r);
        any = true;
    }
    return any;
}
uint32_t count(const Table& t) {
    uint32_t n = 0;
    for (uint32_t i = 0; i != t.files; ++i) n += !gone(t.rows[t.order[i]]);
    return n;
}
uint32_t count_on(const Table& t) {
    uint32_t n = 0;
    for (uint32_t i = 0; i != t.files; ++i) n += stays(t.rows[t.order[i]]);
    return n;
}
bool takes(const Table& t, uint32_t more) {
    if (unlimited(t)) return true;
    for (uint32_t i = 0; i != t.count; ++i) more += on(t.rows[i]); // (one without its file counts too)
    return more <= max_enabled;
}

namespace {
// Whether the entry v says "enabled" and nothing else, or nothing at all.
bool plain(const Json& j, const Span& v) {
    if (!j.object(v)) return false;
    Json o(j.s, v.at, v.end);
    Span key, value;
    o.open('{');
    while (o.member(key) && o.skip(value))
        if (!o.is(key, "enabled")) return false;
    return o.ok;
}
// text (s: parsed) with every change into o. bare: without the entries that only say off, which the loader takes a mod
// without one for. Returns the mods on in it.
uint32_t write_settings(Table& t, const Settings& s, const char* text, uint32_t n, bool bare, Out& o) {
    for (uint32_t i = 0; i != t.count; ++i) t.rows[i].flags &= uint8_t(~f_seen); // f_seen: in the text already
    uint32_t enabled = 0;
    const bool has = s.modules.end != s.modules.at;
    const uint32_t root_end = s.root.end - 1; // its closing brace
    uint32_t from = 0, last = has ? s.modules.at + 1 : root_end; // last: where a new entry goes, after the last one
    bool empty = true;
    if (has) {
        Json j(text, s.modules.at, s.modules.end);
        Span key, value;
        j.open('{');
        while (j.member(key) && j.skip(value)) {
            const uint32_t before = last;
            last = value.end;
            const uint32_t i = row_of(t, text + key.at, key.end - key.at, false);
            const bool now = same_field(j, value, "enabled", "true");
            const bool change = i != no_row && due(t.rows[i]);
            if (bare && (change ? !stays(t.rows[i]) : same_field(j, value, "enabled", "false")) &&
                (plain(j, value) || (change && !j.object(value)))) {
                if (change) t.rows[i].flags |= f_seen;
                o.put(text, from, before);
                from = last;
                continue;
            }
            if (empty && before != s.modules.at + 1) // the first one kept: without the comma before it
                while (text[from++] != ',') {}
            empty = false;
            enabled += change ? stays(t.rows[i]) : now;
            if (!change) continue;
            const char* const to = stays(t.rows[i]) ? "true" : "false";
            t.rows[i].flags |= f_seen;
            Span v;
            o.put(text, from, value.at);
            from = value.end;
            if (field(j, value, "enabled", v)) {
                o.put(text, value.at, v.at);
                o.put(to);
                o.put(text, v.end, value.end);
                continue;
            }
            o.put("{\"enabled\": ");
            o.put(to);
            Json entry(text, value.at, value.end);
            if (j.object(value) && entry.take('{') && entry.peek() != '}') {
                o.put(", ");
                o.put(text, entry.at, value.end);
            } else o.put('}');
        }
    }
    const auto before = [&](uint32_t at) { // the text up to at, without the white space there
        while (at > from && uint8_t(text[at - 1]) <= ' ') --at;
        o.put(text, from, at);
        from = at;
    };
    if (has) {
        o.put(text, from, last);
        from = last;
    } else {
        before(root_end);
        o.put(",\n \"modules\": {");
    }
    for (uint32_t i = 0; i != t.count; ++i) {
        const Row& r = t.rows[i];
        if (!due(r) || (r.flags & f_seen) || (bare && !stays(r))) continue;
        o.put(empty ? "\n  \"" : ",\n  \"");
        for (const char* c = r.id; *c; ++c) {
            if (*c == '"' || *c == '\\') o.put('\\');
            o.put(*c);
        }
        o.put(stays(r) ? "\": {\"enabled\": true}" : "\": {\"enabled\": false}");
        enabled += stays(r);
        empty = false;
    }
    if (!has) o.put('}');
    if (s.options.end == s.options.at) {
        before(root_end);
        o.put(",\n \"options\": {}");
    }
    o.put(text, from, n);
    return enabled;
}
}

uint32_t edit_settings(Table& t, const char* text, uint32_t n, char* out, uint32_t room, uint32_t& why) {
    static const char fresh[] =
        "{\n \"schema\": \"open-xy.settings\",\n \"schema_version\": 1,\n \"modules\": {},\n \"options\": {}\n}\n";
    Settings s;
    why = e_newer;
    if (n) parse(text, n, s);
    if (n && s.state == s_newer) return 0;
    if (!n || s.state == s_damaged) {
        text = fresh;
        n = sizeof(fresh) - 1;
        parse(text, n, s);
    }
    bool adds = false;
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        r.flags = uint8_t((r.flags & ~f_sent) | (stays(r) ? f_sent : 0));
        adds = adds || (due(r) && stays(r));
    }
    Settings check;
    uint32_t bytes = 0;
    for (uint32_t bare = 0; bare != 2;
         ++bare) { // the plain "off" entries go only where the limits leave no room for them
        Out o = {out, 0, room};
        const uint32_t enabled = write_settings(t, s, text, n, bare != 0, o);
        why = o.n > room ? e_room : e_none;
        if (!why) {
            parse(out, o.n, check);
            t.over_sent = past_limits(check, o.n, enabled);
        }
        bytes = o.n;
        if (unlimited(t) || (!why && !t.over_sent)) break;
    }
    if (why) return 0;
    // turning mods off always works: it is the way back under the limits
    if (adds && (check.state != s_ok || check.deepest > max_depth || (t.over_sent && !unlimited(t)))) {
        why = e_too_many;
        return 0;
    }
    return bytes;
}
void saved(Table& t) {
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        r.flags = uint8_t((r.flags & ~f_saved) | (r.flags & f_sent ? f_saved : 0));
        if (gone(r) && r.flags & f_sent) r.mark |= m_was; // (marked while the text was written)
    }
    t.settings = s_ok;
    t.over = t.over_sent;
}

void read_status(Table& t, uint32_t role, const char* text, uint32_t n, bool cut) {
    const uint32_t bit = 1u << role;
    t.has_status &= ~bit;
    t.offers[role] = 0;
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        r.listed &= uint8_t(~bit);
        r.refused &= uint8_t(~bit);
    }
    Json j(text, 0, n);
    Span root, modules, v, imports = {0, 0}, name;
    uint32_t version = 0;
    if (cut) { // Open-XY writes the mods after what it says of itself
        j.open('{');
        while (j.member(name) && !j.is(name, "modules") && j.skip(v))
            if (j.is(name, "imports")) imports = v;
        if (!imports.end || !j.is(name, "modules") || j.peek() != '{') return;
        modules.at = j.at;
        modules.end = n;
    } else if (!record(text, n, "\"open-xy.status\"", j, root, version) || version != 1 ||
               !field(j, root, "modules", modules) || !j.object(modules))
        return;
    else if (!field(j, root, "imports", imports)) imports.end = 0;
    t.has_status |= bit;
    if (imports.end && field(j, imports, "open-xy", v)) {
        char offers[16];
        j.text(v, offers, sizeof(offers));
        t.offers[role] = version_word(offers);
    }
    Json m(text, modules.at, modules.end);
    Span key, row;
    m.open('{');
    while (m.member(key) && m.skip(row)) {
        if (!field(j, row, "reason", v)) continue;
        const uint32_t reason = decimal(text + v.at, v.end - v.at);
        const uint32_t i = reason < 256 ? row_of(t, text + key.at, key.end - key.at, true) : no_row;
        if (i == no_row) continue;
        Row& r = t.rows[i];
        r.listed |= uint8_t(bit);
        r.reason[role] = uint8_t(reason);
        if (same_field(j, row, "state", "\"refused\"") || same_field(j, row, "state", "\"skipped\"") ||
            reason == no_mods || reason == no_numbers)
            r.refused |= uint8_t(bit);
        char word[48];
        word[0] = 0;
        if (field(j, row, "crc32", v)) j.text(v, word, sizeof(word));
        r.last_crc[role] = hex_word(word);
        r.other[role] = no_row;
        if (reason != 29 || !field(j, row, "why", v)) continue;
        j.text(v, word, sizeof(word)); // "conflict:<id>"
        const char* id = word;
        while (*id && *id != ':') ++id;
        if (*id) t.rows[i].other[role] = uint16_t(row_of(t, id + 1, xt::length(id + 1), true));
    }
}
void status_end(Table& t) {
    if (!t.has_status) return;
    const uint32_t role = t.has_status & 1 ? 0 : 1; // the audio processor's says it, else the GUI's
    for (uint32_t i = 0; i != t.count; ++i) {
        Row& r = t.rows[i];
        const bool ran = (t.has_status >> role & 1) && (r.listed >> role & 1) && r.reason[role] != off;
        r.flags = uint8_t((r.flags & ~f_was) | (ran ? f_was : 0));
    }
}
bool wants_state(const Table& t) {
    for (uint32_t i = 0; i != t.count; ++i)
        for (uint32_t role = 0; role != 2; ++role)
            if ((t.rows[i].listed >> role & 1) && t.rows[i].reason[role] == crashed && !t.rows[i].last_crc[role])
                return true;
    return false;
}
void read_state(Table& t, const char* text, uint32_t n) {
    Json j(text, 0, n);
    Span root, skipped, key, value, v;
    uint32_t version = 0;
    if (!record(text, n, "\"open-xy.state\"", j, root, version) || version != 1 ||
        !field(j, root, "skipped", skipped) || !j.object(skipped))
        return;
    Json m(text, skipped.at, skipped.end);
    m.open('{');
    while (m.member(key) && m.skip(value)) {
        const uint32_t i = row_of(t, text + key.at, key.end - key.at, false);
        if (i == no_row || !field(j, value, "crc32", v)) continue;
        char word[12];
        j.text(v, word, sizeof(word));
        for (uint32_t role = 0; role != 2; ++role)
            if (t.rows[i].reason[role] == crashed && !t.rows[i].last_crc[role])
                t.rows[i].last_crc[role] = hex_word(word);
    }
}

namespace {
// The numbers that entries of state.json hold, a bit each. The loader gives them from three pools: engines with effects,
// players, pages. One in a field that this version doesn't know is held in all three, as an older loader takes it.
struct Numbers {
    uint32_t held[3][8];
};
// Every whole number from 1 to 255 in v, at any depth, in pools (a bit each): added to held, or (add false) whether one is
// held already.
bool take_numbers(const Json& j, const Span& v, uint32_t pools, Numbers& t, bool add) {
    for (uint32_t at = v.at; at < v.end; ++at) {
        const char c = j.s[at];
        if (c == '"') {
            while (j.s[++at] != '"') at += j.s[at] == '\\';
            continue;
        }
        if (c != '-' && (c < '0' || c > '9')) continue;
        const uint32_t from = at;
        while (at + 1 < v.end && j.s[at + 1] != ',' && j.s[at + 1] != ']' && j.s[at + 1] != '}' && j.s[at + 1] > ' ')
            ++at;
        const uint32_t n = decimal(j.s + from, at + 1 - from);
        if (!n || n > 255) continue;
        for (uint32_t p = 0; p != 3; ++p) {
            uint32_t& word = t.held[p][n / 32];
            if (!(pools >> p & 1u)) continue;
            if (add) word |= 1u << n % 32;
            else if (word >> n % 32 & 1u) return true;
        }
    }
    return false;
}
bool entry_numbers(const Json& j, const Span& entry, Numbers& t, bool add) {
    if (!j.object(entry)) return take_numbers(j, entry, 7, t, add);
    Json o(j.s, entry.at, entry.end);
    Span key, value;
    o.open('{');
    while (o.member(key) && o.skip(value)) {
        const uint32_t pools = o.is(key, "engine") || o.is(key, "effect") ? 1 :
                               o.is(key, "player")                        ? 2 :
                               o.is(key, "page")                          ? 4 :
                                                                            7;
        if (take_numbers(j, value, pools, t, add)) return true;
    }
    return false;
}
}
uint32_t own_state(const char* test, uint32_t n, const char* own, uint32_t m, char* out, uint32_t room) {
    static const char schema[] = "\"open-xy.state\"",
                      none[] =
                          "{\"schema\": \"open-xy.state\", \"schema_version\": 1, \"numbers\": {}, \"skipped\": {}}\n";
    if (!m) {
        own = none;
        m = sizeof(none) - 1;
    }
    Json t(test, 0, n), o(own, 0, m);
    Span root, before, found, had, key, value;
    uint32_t version = 0, mods = 0, added = 0;
    if (!record(test, n, schema, t, root, version) || version != 1 || !field(t, root, "numbers", found) ||
        !t.object(found))
        return 0;
    if (!record(own, m, schema, o, before, version) || version != 1) return 0;
    const bool some = field(o, before, "numbers", had);
    if (some && !o.object(had)) return 0;
    Numbers held;
    for (uint32_t i = 0; i != 24; ++i) held.held[i / 8][i % 8] = 0;
    uint32_t at = some ? had.at + 1 : before.end - 1; // where the entries go: after the last one there
    if (some) {
        Json each(own, had.at, had.end);
        each.open('{');
        while (each.member(key) && each.skip(value)) {
            entry_numbers(o, value, held, true);
            at = value.end;
            ++mods;
        }
    }
    Out to = {out, 0, room};
    to.put(own, 0, at);
    Json each(test, found.at, found.end);
    each.open('{');
    while (each.member(key) && each.skip(value)) {
        Span there;
        if ((some && field_named(o, had, test + key.at, key.end - key.at, there)) ||
            entry_numbers(t, value, held, false))
            continue;
        if (!some && !added) to.put(", \"numbers\": {");
        if (mods) to.put(", ");
        to.put(test, key.at - 1, value.end);
        ++mods;
        ++added;
    }
    if (!some) to.put('}');
    to.put(own, at, m);
    if (!added || to.n > room || to.n > max_settings || mods > max_enabled) return 0;
    Json whole(out, 0, to.n); // what Open-XY reads of a file at most
    return record(out, to.n, schema, whole, root, version) && whole.values <= max_values && whole.deepest <= max_depth ?
               to.n :
               0;
}
Held starts_held(const char* text, uint32_t n) {
    Json j(text, 0, n);
    Span root, v;
    uint32_t version = 0;
    if (!record(text, n, "\"open-xy.starting\"", j, root, version)) return held_marker;
    if (version != 1) return !version || version == ~0u ? held_marker : held_none;
    if (!field(j, root, "attempts", v)) return held_marker;
    return j.is(v, "1") ? held_none : j.is(v, "2") ? held_starts : held_marker;
}
Held crashes_held(const char* text, uint32_t n) {
    Json j(text, 0, n);
    Span root, v;
    uint32_t version = 0;
    if (!record(text, n, "\"open-xy.crash\"", j, root, version) || version != 1 ||
        !field(j, root, "unattributed_in_a_row", v))
        return held_none;
    const uint32_t crashes = decimal(text + v.at, v.end - v.at);
    return crashes != ~0u && crashes >= 2 ? held_crashes : held_none;
}
const char* held_line(const Table& t) {
    return t.held == held_starts ? "Two starts didn't finish, so your mods are paused." :
           t.held == held_marker ? "The start record is damaged, so mods are paused." :
                                   "Open-XY crashed twice, so your mods are paused.";
}

bool unchanged(const Table& t) {
    if (!t.has_status) return false;
    for (uint32_t i = 0; i != t.count; ++i) {
        const Row& r = t.rows[i];
        if (on(r) != was(r)) return false;
        for (uint32_t role = 0; role != 2; ++role)
            if ((r.listed >> role & 1) && r.reason[role] != off && !current(r, role)) return false;
    }
    return true;
}

const char* problem(const Table& t, uint32_t i, bool same, char* out) {
    const Row& r = t.rows[i];
    const auto say = [out](const char* a, const char* b, const char* c) {
        Out o = {out, 0, problem_bytes - 1};
        o.put(a);
        o.put(b);
        o.put(c);
        out[o.n < problem_bytes - 1 ? o.n : problem_bytes - 1] = 0;
        return static_cast<const char*>(out);
    };
    if (r.problem == p_damaged) return "The file is damaged.";
    if (r.problem == p_unread) return "The file can't be read.";
    if (r.problem == p_misnamed) return say("Its file has to be named ", r.version, ".xymod.");
    if (!on(r)) return 0;
    if (t.held) return held_line(t);
    uint32_t told = 2;
    for (uint32_t role = 0; role != 2; ++role) {
        if (!(r.refused >> role & 1) || !current(r, role) || (in(shared, r.reason[role]) && !same)) continue;
        // one processor's "the other refused it" (23) says less than the other's own reason
        if (told == 2 || (r.reason[told] == 23 && r.reason[role] != 23)) told = role;
    }
    if (told == 2) return 0;
    const uint32_t reason = r.reason[told], offers = t.offers[told];
    if (in(damage, reason)) return "The file is damaged.";
    switch (reason) {
    case 5:
    case 20:
    case 21:
    case 27: return "It needs a newer Open-XY.";
    case 6:
    case 7:
        return !r.needs || !offers ? "It was made for another version of Open-XY." :
               r.needs > offers    ? "It needs a newer Open-XY." :
                                     "It was made for an older Open-XY.";
    case 8: return "It was not made for the OP-XY.";
    case 9: return "It was made for another OS version.";
    case 10: return "Open-XY can't load this kind of mod.";
    case 17: return "There was no memory left for it.";
    case 18: return "Another mod had taken its number.";
    case 19: return "Too many mods were on.";
    case 23: return "It loaded on only one of the two processors.";
    case 24: return "It was skipped after a crash.";
    case no_mods: return "Open-XY started without mods.";
    case no_numbers: return "Open-XY had no number for it.";
    case 28: return "The other mods left it too little memory.";
    case 29: {
        const uint32_t other = r.other[told];
        return say("It can't run together with ", other < t.count ? t.rows[other].name : "another mod", ".");
    }
    case 30: return "It doesn't fit this Open-XY build.";
    default: return "It didn't load.";
    }
}

namespace {
uint32_t kind_filter(const Row& r) { // the filter of r's kind; filters: none has it
    static const char* const kinds[filters - filter_kinds] = {"synth",  "drum",   "sampler",
                                                              "effect", "player", "extension"};
    uint32_t i = 0;
    while (i != filters - filter_kinds && !xt::same(r.kind, kinds[i])) ++i;
    return filter_kinds + i;
}
}
bool lists(const Row& r, uint32_t filter) {
    if (filter == filter_on || filter == filter_off) return on(r) == (filter == filter_on) || r.kept == filter;
    return filter == filter_all || kind_filter(r) == filter;
}
void show(Table& t, uint32_t filter, bool fresh) {
    t.filter = filter;
    t.shown = 0;
    for (uint32_t i = 0; i != t.files; ++i) {
        Row& r = t.rows[t.order[i]];
        if (fresh) r.kept = 0;
        if (!lists(r, filter)) continue;
        r.kept = uint8_t(filter < filter_kinds ? filter : 0u);
        t.list[t.shown++] = t.order[i];
    }
}
void sort(Table& t) {
    t.files = 0;
    const auto after = [&t](uint32_t a, uint32_t b) { // row a sorts after row b
        const bool k = !t.rows[a].kind[0], l = !t.rows[b].kind[0];
        if (k != l) return k;
        const char *x = t.rows[a].name, *y = t.rows[b].name;
        while (*x && xt::lower(*x) == xt::lower(*y)) ++x, ++y;
        const int d = int(xt::lower(*x)) - int(xt::lower(*y));
        return d ? d > 0 : xt::compare(t.rows[a].id, t.rows[b].id) > 0;
    };
    for (uint32_t i = 0; i != t.count; ++i) {
        if (!(t.rows[i].flags & f_file)) continue;
        if (t.files == max_files) {
            t.more = true;
            break;
        }
        t.order[t.files++] = uint16_t(i);
    }
    for (uint32_t run = 1; run < t.files; run *= 2) { // runs of this length are in order: merged in pairs, through list
        for (uint32_t a = 0, o = 0; o != t.files;) {
            const uint32_t mid = a + run < t.files ? a + run : t.files, end = mid + run < t.files ? mid + run : t.files;
            uint32_t b = mid;
            while (a != mid || b != end) {
                const bool second = a == mid || (b != end && after(t.order[a], t.order[b]));
                t.list[o++] = t.order[second ? b++ : a++];
            }
            a = end;
        }
        for (uint32_t i = 0; i != t.files; ++i) t.order[i] = t.list[i];
    }
    show(t, t.filter, false);
}
}}
