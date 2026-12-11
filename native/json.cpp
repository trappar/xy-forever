#include "json.hpp"
// Keep the pinned parser implementation unchanged. Its only required libc helpers
// are these small ASCII operations; optional numeric getters are never called.
namespace {
int ascii_digit(int c) { return c >= '0' && c <= '9'; }
int ascii_hex(int c) { return ascii_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int ascii_compare(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return int(static_cast<unsigned char>(*a)) - int(static_cast<unsigned char>(*b));
}
}
#undef isdigit
#undef isxdigit
#define isdigit ascii_digit
#define isxdigit ascii_hex
#define strcmp ascii_compare
#define XYF_TINY_JSON_FREESTANDING
#include "../third_party/tiny-json/tiny-json.c"
#undef XYF_TINY_JSON_FREESTANDING
#undef isdigit
#undef isxdigit
#undef strcmp

namespace xyf_core { namespace json {
bool same(const char* a, const char* b) { return a && b && !ascii_compare(a, b); }
const json_t* get(const json_t* object, const char* name) {
    return object && object->type == JSON_OBJ ? json_getProperty(object, name) : 0;
}
bool unsigned_value(const json_t* p, uint32_t& out) {
    if (!p || p->type != JSON_INTEGER) return false;
    const char* s = p->u.value;
    uint32_t n = 0, v = 0;
    while (s[n]) {
        const char c = s[n++];
        if (c < '0' || c > '9' || n > 10 || v > 429496729u || (v == 429496729u && c > '5')) return false;
        v = v * 10u + uint32_t(c - '0');
    }
    if (!n) return false;
    out = v;
    return true;
}
bool bool_value(const json_t* p, bool& out) {
    if (!p || p->type != JSON_BOOLEAN) return false;
    if (same(p->u.value, "true")) {
        out = true;
        return true;
    }
    if (same(p->u.value, "false")) {
        out = false;
        return true;
    }
    return false;
}
bool text_value(const json_t* p, uint32_t maximum) {
    if (!p || p->type != JSON_TEXT) return false;
    uint32_t n = 0;
    for (const char* s = p->u.value; *s; ++s)
        if (uint8_t(*s) < 0x20 || uint8_t(*s) > 0x7e || ++n > maximum) return false;
    return true;
}
Document parse(const char* source, uint32_t bytes, Workspace& work, const char* expected) {
    Document d = {0, size};
    if (!source || !bytes || bytes > document_bytes) return d;
    for (uint32_t i = 0; i != bytes; ++i) work.text[i] = source[i];
    return parse_in_place(work.text, bytes, work.properties, property_count, expected);
}
Document parse_in_place(char* text, uint32_t bytes, json_t* pool, uint32_t count, const char* expected) {
    Document d = {0, size};
    if (!text || !bytes || bytes > document_bytes) return d;
    // This is a representation restriction, not another JSON syntax validator:
    // tiny-json's Unicode decoder is lossy. Do not silently turn identifiers into '?'.
    bool escaped = false;
    for (uint32_t i = 0; i != bytes; ++i) {
        const char c = text[i];
        if (!c) {
            d.status = syntax;
            return d;
        }
        if (escaped && c == 'u') {
            d.status = unicode;
            return d;
        }
        escaped = !escaped && c == '\\';
    }
    text[bytes] = 0;
    d.root = json_create(text, pool, count);
    d.status = syntax;
    if (!d.root || d.root->type != JSON_OBJ) return d;
    // Bounded iterative traversal: the parser itself uses no recursion. Check all
    // object duplicates, so even fields a future version consumes stay unambiguous.
    const json_t* pending[max_depth];
    uint32_t level = 0, visited = 0;
    const json_t* p = d.root;
    while (p) {
        if (++visited > count) {
            d.status = capacity;
            return d;
        }
        if (p->name) {
            uint32_t n = 0;
            while (p->name[n])
                if (++n > key_bytes) {
                    d.status = capacity;
                    return d;
                }
        }
        if (p->type == JSON_TEXT && !text_value(p)) {
            d.status = value;
            return d;
        }
        if (p->type == JSON_OBJ || p->type == JSON_ARRAY) {
            if (level == max_depth) {
                d.status = depth;
                return d;
            }
            uint32_t children = 0;
            for (const json_t* a = p->u.c.child; a; a = a->sibling) {
                if (++children > (p->type == JSON_OBJ ? field_count + 2 : list_count)) {
                    d.status = capacity;
                    return d;
                }
                if (p->type == JSON_OBJ) {
                    if (!a->name) {
                        d.status = syntax;
                        return d;
                    }
                    for (const json_t* b = p->u.c.child; b != a; b = b->sibling)
                        if (same(a->name, b->name)) {
                            d.status = duplicate;
                            return d;
                        }
                }
            }
            if (p->u.c.child) {
                pending[level++] = p->sibling;
                p = p->u.c.child;
                continue;
            }
        }
        p = p->sibling;
        while (!p && level) p = pending[--level];
    }
    const json_t* s = get(d.root, "schema");
    if (!text_value(s) || !same(s->u.value, expected)) {
        d.status = schema;
        return d;
    }
    uint32_t v = 0;
    if (!unsigned_value(get(d.root, "schema_version"), v) || v != 1) {
        d.status = version;
        return d;
    }
    d.status = ok;
    return d;
}
const char* text_field(const json_t* object, const char* name, uint32_t maximum) {
    const json_t* p = get(object, name);
    return text_value(p, maximum) ? p->u.value : 0;
}
uint32_t schema_version(const Document& doc) {
    uint32_t v = 0;
    return doc.status == version && unsigned_value(get(doc.root, "schema_version"), v) ? v : 0;
}
namespace {
struct Out {
    char* data;
    uint32_t bytes, capacity;
    bool fits;
    void byte(char c) {
        if (bytes == capacity) fits = false;
        else data[bytes++] = c;
    }
    void text(const char* s) {
        while (*s) byte(*s++);
    }
    void number(uint32_t n) {
        static const uint32_t powers[] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
                                          10000u,      1000u,      100u,      10u,      1u};
        bool started = false;
        for (uint32_t i = 0; i != 10; ++i) {
            char c = '0';
            while (n >= powers[i]) {
                n -= powers[i];
                ++c;
            }
            if (c != '0' || started || i == 9) {
                char s[2] = {c, 0};
                text(s);
                started = true;
            }
        }
    }
};
}
void Writer::begin(char* out, uint32_t room, const char* schema) {
    data = out;
    bytes = 0;
    capacity = room;
    fits = true;
    raw("{\"schema\":\"");
    raw(schema);
    raw("\",\"schema_version\":1");
}
void Writer::raw(const char* s) {
    for (; *s; ++s) {
        if (bytes == capacity) fits = false;
        else data[bytes++] = *s;
    }
}
namespace {
void key(Writer& w, const char* name) {
    w.raw(",\"");
    w.raw(name);
    w.raw("\":");
}
}
void Writer::text(const char* name, const char* value) {
    key(*this, name);
    raw("\"");
    for (char c[3] = {0, 0, 0}; *value; ++value) {
        c[0] = *value == '"' || *value == '\\' ? '\\' : *value;
        c[1] = c[0] == '\\' ? *value : 0;
        raw(c);
    }
    raw("\"");
}
void Writer::number(const char* name, uint32_t value) {
    key(*this, name);
    Out o = {data, bytes, capacity, fits};   // its divide-free decimal digits
    o.number(value);
    bytes = o.bytes;
    fits = o.fits;
}
void Writer::boolean(const char* name, bool value) {
    key(*this, name);
    raw(value ? "true" : "false");
}
uint32_t Writer::end() {
    raw("}\n");
    return fits ? bytes : 0;
}
namespace {
bool word(const char* value, const char* words) {
    for (const char* p = words; *p;) {
        uint32_t i = 0;
        while (p[i] && p[i] != ' ' && value[i] && p[i] == value[i]) ++i;
        if ((!p[i] || p[i] == ' ') && !value[i]) return true;
        while (*p && *p != ' ') ++p;
        if (*p) ++p;
    }
    return false;
}
bool mod_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; }
uint32_t mod_name_bytes(const char* name) {
    return name[0] == 'e' && name[1] == 'x' && name[2] == 't' && name[3] == '-' ? 36 : 31;
}
// #290: a pack's name (its folder, or the .tfw it is in): printable ASCII without / \\ : , ", at most 63 bytes, not
// ending in . or a space.
bool pack_char(char c) { return c >= 0x20 && c <= 0x7e && c != '/' && c != '\\' && c != ':' && c != ',' && c != '"'; }
bool pack_name(const char* s, uint32_t n) {
    if (!n || n > 63 || s[n - 1] == '.' || s[n - 1] == ' ') return false;
    for (uint32_t i = 0; i != n; ++i)
        if (!pack_char(s[i])) return false;
    return true;
}
bool key_ok(const char* key) {
    uint32_t n = 0;
    for (; key[n]; ++n) {
        const char c = key[n];
        if (n == key_bytes || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return n != 0;
}
bool identifier(const char* s, bool entry, bool empty) {
    if (!*s) return empty;
    if (!entry && !((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9'))) return false;
    for (; *s; ++s)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-' || (!entry && *s == '.')))
            return false;
    return true;
}
bool digest(const char* s) {
    for (uint32_t i = 0; i != 64; ++i)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false;
    return !s[64];
}
enum Shape { text_shape, number_shape, address_shape, null_shape, list_shape, pair_shape };
Status scalar_size(const json_t* p, const char* key, uint32_t& size, Shape& shape) {
    const bool number = word(
        key,
        "bytes machines module_base module_bytes stock_bytes edits objects extensions code data state runtime_code runtime_data runtime_state catalog_engine_at catalog_fx_at catalog_seq_at stock_records reserved_bytes heap_fill_base heap_fill_bytes expanded_module_base order link presets");
    const bool optional = word(key, "engine effect player page");
    size = 0;
    shape = text_shape;
    if (number || optional) {
        uint32_t v = 0;
        if (optional && p->type == JSON_NULL) {
            shape = null_shape;
            size = 1;
            return ok;
        }
        if (!unsigned_value(p, v)) return type;
        shape = word(key, "module_base heap_fill_base expanded_module_base") ? address_shape : number_shape;
        if (shape == address_shape) {
            size = 10;
            return ok;
        }
    } else if (word(key, "services features claims accessors")) {
        shape = list_shape;
        if (p->type != JSON_ARRAY) return type;
        uint32_t count = 0;
        for (const json_t* item = p->u.c.child; item; item = item->sibling) {
            if (!text_value(item) || !item->u.value[0]) return value;
            if (count++) ++size;
            for (const char* text = item->u.value; *text; ++text) {
                if (*text == ',') return value;
                ++size;
            }
        }
        if (!count) size = 1;
        return size <= value_bytes ? ok : value;
    } else if (same(key, "catalog_number")) {
        if (p->type == JSON_NULL) {
            shape = null_shape;
            size = 1;
            return ok;
        }
        shape = pair_shape;
        if (p->type != JSON_ARRAY) return type;
        uint32_t count = 0, v = 0;
        for (const json_t* item = p->u.c.child; item; item = item->sibling) {
            if (++count > 2 || !unsigned_value(item, v)) return value;
            if (count == 2) ++size;
            for (const char* text = item->u.value; *text; ++text) ++size;
        }
        return count == 2 ? ok : value;
    } else if (same(key, "cpu_peak_percent")) {
        if (p->type != JSON_INTEGER && p->type != JSON_REAL) return type;
    } else if (!text_value(p)) return type;
    for (const char* text = p->u.value; *text; ++text)
        if (++size > value_bytes) return value;
    return ok;
}
Status scalar(Out& out, const json_t* p, const char* key) {
    uint32_t size = 0;
    Shape shape;
    const Status status = scalar_size(p, key, size, shape);
    if (status != ok) return status;
    if (shape == null_shape) out.text("-");
    else if (shape == address_shape) {
        uint32_t v = 0;
        unsigned_value(p, v);
        char digits[11] = {'0', 'x'};
        for (uint32_t i = 0; i != 8; ++i) digits[i + 2] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15u];
        digits[10] = 0;
        out.text(digits);
    } else if (shape == list_shape || shape == pair_shape) {
        uint32_t count = 0;
        for (const json_t* item = p->u.c.child; item; item = item->sibling) {
            if (count++) out.text(",");
            out.text(item->u.value);
        }
        if (!count) out.text("-");
    } else out.text(p->u.value);
    return ok;
}
Status field(Out& out, const json_t* p, const char* key) {
    if (!p) return value;
    out.text(key);
    out.text("=");
    const uint32_t start = out.bytes;
    const Status status = scalar(out, p, key);
    if (out.bytes - start > value_bytes) return value;
    out.text("\n");
    return status;
}
}
Status package_field_size(const json_t* p, uint32_t& bytes) {
    if (!p || !key_ok(p->name)) return capacity;
    Shape shape;
    return scalar_size(p, p->name, bytes, shape);
}
Status package_text(const Document& doc, char* out, uint32_t capacity_, uint32_t& bytes) {
    bytes = 0;
    if (doc.status != ok) return doc.status;
    Out o = {out, 0, capacity_, true};
    uint32_t fields = 0;
    for (const json_t* p = doc.root->u.c.child; p; p = p->sibling) {
        if (same(p->name, "schema") || same(p->name, "schema_version")) continue;
        if (++fields > field_count || !key_ok(p->name)) return capacity;
        const Status status = field(o, p, p->name);
        if (status != ok) return status;
    }
    if (!get(doc.root, "type")) return value;
    bytes = o.bytes;
    return o.fits ? ok : capacity;
}
// #290: a list of pack names (no duplicates) as "a,b".
Status pack_list(Out& o, const json_t* list) {
    if (!list || list->type != JSON_ARRAY) return type;
    uint32_t count = 0;
    for (const json_t* p = list->u.c.child; p; p = p->sibling) {
        if (++count > list_count || p->type != JSON_TEXT) return value;
        uint32_t n = 0;
        while (p->u.value[n]) ++n;
        if (!pack_name(p->u.value, n)) return value;
        for (const json_t* prior = list->u.c.child; prior != p; prior = prior->sibling)
            if (same(prior->u.value, p->u.value)) return duplicate;
        if (count != 1) o.text(",");
        o.text(p->u.value);
    }
    return ok;
}
// #290: desired.packs (per base, the packs turned on) and desired.deleted (delete marks), both optional, as the text
// view's packs:<base>= lines and its deleted= line (only when not empty).
Status pack_text(Out& o, const json_t* desired) {
    if (const json_t* packs = get(desired, "packs")) {
        if (packs->type != JSON_OBJ) return type;
        for (const json_t* base = packs->u.c.child; base; base = base->sibling) {
            uint32_t n = 0;
            while (base->name[n]) ++n;
            if (n > 31 || !identifier(base->name, true, false)) return value;
            o.text("packs:");
            o.text(base->name);
            o.text("=");
            const Status status = pack_list(o, base);
            if (status != ok) return status;
            o.text("\n");
        }
    }
    if (const json_t* deleted = get(desired, "deleted")) {
        if (deleted->type != JSON_ARRAY) return type;
        if (deleted->u.c.child) {
            o.text("deleted=");
            const Status status = pack_list(o, deleted);
            if (status != ok) return status;
            o.text("\n");
        }
    }
    return ok;
}
// #290: "a,b" as a JSON array of pack names ("": []).
Status pack_array(Out& o, const char* p, uint32_t n) {
    o.byte('[');
    for (uint32_t at = 0, count = 0; at < n;) {
        uint32_t end = at;
        while (end < n && p[end] != ',') ++end;
        if (++count > list_count || !pack_name(p + at, end - at)) return value;
        if (count != 1) o.byte(',');
        o.byte('"');
        for (uint32_t i = at; i != end; ++i) o.byte(p[i]);
        o.byte('"');
        at = end + 1;
        if (end + 1 == n) return value; // a trailing comma
    }
    o.byte(']');
    return ok;
}
Status config_text(const Document& doc, char* out, uint32_t capacity_, uint32_t& bytes) {
    bytes = 0;
    if (doc.status != ok) return doc.status;
    const json_t* desired = get(doc.root, "desired");
    if (!desired || desired->type != JSON_OBJ) return type;
    Out o = {out, 0, capacity_, true};
    o.text("format=1\n");
    const char* const keys[] = {"base", "profile", "generation", "memory"};
    for (uint32_t i = 0; i != 4; ++i) {
        const json_t* p = get(desired, keys[i]);
        if (!text_value(p, 31)) return value;
        if (i < 3 && !identifier(p->u.value, i == 0, i != 0)) return value;
        if (same(keys[i], "memory") && !word(p->u.value, "standard expanded")) return value;
        o.text(keys[i]);
        o.text("=");
        o.text(p->u.value);
        o.text("\n");
    }
    bool unverified = false;
    if (!bool_value(get(desired, "unverified"), unverified)) return type;
    o.text(unverified ? "unverified=1\n" : "unverified=0\n");
    const json_t* safe_field = get(desired, "safe");
    bool safe = false;
    if (safe_field && !bool_value(safe_field, safe)) return type;
    if (safe) o.text("safe=1\n");
    const json_t* built = get(doc.root, "built");
    if (!built || (built->type != JSON_NULL && built->type != JSON_OBJ)) return type;
    if (built->type == JSON_OBJ) {
        const char* const names[] = {"base", "generation", "set", "count", "memory", "slot", "sha256"};
        for (uint32_t i = 0; i != 7; ++i) {
            const json_t* p = get(built, names[i]);
            if (i == 2 || i == 3) {
                uint32_t v;
                if (!unsigned_value(p, v)) return type;
            } else if (!text_value(p, i == 6 ? 64 : 31)) return value;
        }
        if (!word(get(built, "memory")->u.value, "standard expanded") ||
            !word(get(built, "slot")->u.value, "mods-a mods-b"))
            return value;
        if (!identifier(get(built, "base")->u.value, true, false) ||
            !identifier(get(built, "generation")->u.value, false, false) || !digest(get(built, "sha256")->u.value))
            return value;
        o.text("built=");
        o.text(get(built, "base")->u.value);
        o.text(" ");
        o.text(get(built, "generation")->u.value);
        o.text(" ");
        uint32_t set = 0, count = 0;
        unsigned_value(get(built, "set"), set);
        unsigned_value(get(built, "count"), count);
        if (count > list_count) return value;
        char digits[9];
        for (uint32_t i = 0; i != 8; ++i) digits[i] = "0123456789abcdef"[(set >> (28 - 4 * i)) & 15u];
        digits[8] = 0;
        o.text(digits);
        o.text(" ");
        o.number(count);
        if (same(get(built, "memory")->u.value, "expanded")) o.text(" expanded");
        o.text("\nslot=");
        o.text(get(built, "slot")->u.value);
        o.text("\nstamp=");
        o.text(get(built, "sha256")->u.value);
        o.text("\n");
    }
    const Status packs = pack_text(o, desired);
    if (packs != ok) return packs;
    o.text("mods=");
    const json_t* mods = get(desired, "mods");
    if (!mods || mods->type != JSON_ARRAY) return type;
    uint32_t count = 0;
    for (const json_t* p = mods->u.c.child; p; p = p->sibling) {
        if (++count > list_count || p->type != JSON_TEXT || !text_value(p, mod_name_bytes(p->u.value)) ||
            !p->u.value[0])
            return value;
        for (const char* s = p->u.value; *s; ++s)
            if (!mod_char(*s)) return value;
        for (const json_t* prior = mods->u.c.child; prior != p; prior = prior->sibling)
            if (same(prior->u.value, p->u.value)) return duplicate;
        if (count != 1) o.text(",");
        o.text(p->u.value);
    }
    o.text("\n");
    bytes = o.bytes;
    return o.fits ? ok : capacity;
}
Status config_document(const Config& c, char* out, uint32_t capacity_, uint32_t& bytes) {
    bytes = 0;
    if (!identifier(c.base, true, false) || !identifier(c.profile, false, true) ||
        !identifier(c.generation, false, true))
        return value;
    Out o = {out, 0, capacity_, true};
    o.text("{\"schema\":\"xy-forever.config\",\"schema_version\":1,\"desired\":{\"base\":\"");
    o.text(c.base);
    o.text("\",\"profile\":\"");
    o.text(c.profile);
    o.text("\",\"generation\":\"");
    o.text(c.generation);
    o.text(c.expanded ? "\",\"memory\":\"expanded\"" : "\",\"memory\":\"standard\"");
    o.text(c.unverified ? ",\"unverified\":true" : ",\"unverified\":false");
    if (c.safe) o.text(",\"safe\":true");
    o.text(",\"mods\":[");
    const char* p = c.mods;
    for (uint32_t n = 0; *p;) {
        if (++n > list_count) return capacity;
        o.byte('"');
        uint32_t length = 0;
        const uint32_t limit = mod_name_bytes(p);
        while (*p && *p != ',') {
            if (!mod_char(*p) || ++length > limit) return value;
            o.byte(*p++);
        }
        if (!length) return value;
        o.byte('"');
        if (*p) {
            o.byte(*p++);
            if (!*p) return value;
        }
    }
    o.text("]");
    // #290: the pack lines of a text view (packs:<base>=a,b), then the delete marks
    bool any = false;
    for (const char* line = c.packs; line && *line;) {
        const char* end = line;
        while (*end && *end != '\n') ++end;
        const char* eq = line;
        while (eq != end && *eq != '=') ++eq;
        const char prefix[] = "packs:";
        uint32_t k = 0;
        while (k != 6 && line + k != eq && line[k] == prefix[k]) ++k;
        if (k == 6 && eq != end) {
            char base[32];
            const uint32_t n = uint32_t(eq - line) - 6;
            if (n > 31) return value;
            for (uint32_t i = 0; i != n; ++i) base[i] = line[6 + i];
            base[n] = 0;
            if (!identifier(base, true, false)) return value;
            o.text(any ? ",\"" : ",\"packs\":{\"");
            any = true;
            o.text(base);
            o.text("\":");
            const Status status = pack_array(o, eq + 1, uint32_t(end - eq - 1));
            if (status != ok) return status;
        }
        line = *end ? end + 1 : end;
    }
    if (any) o.byte('}');
    if (c.deleted && *c.deleted) {
        uint32_t n = 0;
        while (c.deleted[n] && c.deleted[n] != '\n') ++n;
        o.text(",\"deleted\":");
        const Status status = pack_array(o, c.deleted, n);
        if (status != ok) return status;
    }
    o.text("},\"built\":");
    if (const ConfigBuild* b = c.built) {
        if (!identifier(b->base, true, false) || !identifier(b->generation, false, false) || b->count > list_count ||
            !word(b->slot, "mods-a mods-b") || !digest(b->sha256))
            return value;
        o.text("{\"base\":\"");
        o.text(b->base);
        o.text("\",\"generation\":\"");
        o.text(b->generation);
        o.text("\",\"set\":");
        o.number(b->set);
        o.text(",\"count\":");
        o.number(b->count);
        o.text(b->expanded ? ",\"memory\":\"expanded\"" : ",\"memory\":\"standard\"");
        o.text(",\"slot\":\"");
        o.text(b->slot);
        o.text("\",\"sha256\":\"");
        o.text(b->sha256);
        o.text("\"}");
    } else o.text("null");
    o.text("}\n");
    if (!o.fits) return capacity;
    bytes = o.bytes;
    return ok;
}
const char* message(Status s) {
    switch (s) {
    case ok: return "ok";
    case size: return "JSON document size";
    case syntax: return "JSON syntax or property limit";
    case depth: return "JSON nesting limit";
    case duplicate: return "duplicate JSON field or selection";
    case schema: return "unsupported JSON schema";
    case version: return "unsupported JSON schema version";
    case type: return "JSON field type";
    case value: return "JSON field value";
    case capacity: return "JSON capacity";
    case unicode: return "Unicode escapes unsupported in native JSON";
    }
    return "JSON error";
}
}}
