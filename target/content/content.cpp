#include "content/content_job.hpp"
namespace xyf { namespace content {
namespace {
bool id_char(uint8_t c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; }
bool prefix(const char* s, const char* p) {
    for (; *p; ++p, ++s)
        if (*s != *p) return false;
    return true;
}
bool with_part(const char* path, const char* name) {      // name, or name + ".part"
    while (*name && *path == *name) ++path, ++name;
    return !*name && (!*path || same(path, ".part"));
}
// /yaffs2/..., below max_path, components neither empty nor . or .., printable ASCII without \ : and " (the record
// holds paths as JSON text, unescaped), no name
// holding "bootloader" (any case: /yaffs2/bootloader.dev is never touched).
bool well_formed(const char* path) {
    if (!prefix(path, "/yaffs2/")) return false;
    uint32_t component = 8, i = 8;
    for (;; ++i) {
        if (i == max_path) return false;
        const char c = path[i];
        if (c == '/' || !c) {
            const uint32_t n = i - component;
            if (!n || (n == 1 && path[component] == '.') ||
                (n == 2 && path[component] == '.' && path[component + 1] == '.'))
                return false;
            if (!c) break;
            component = i + 1;
        } else if (c < 0x20 || c > 0x7e || c == '\\' || c == ':' || c == '"') return false;
    }
    for (uint32_t k = 8; path[k]; ++k) {
        static const char word[] = "bootloader";
        uint32_t m = 0;
        while (word[m] && (path[k + m] | 0x20) == word[m]) ++m;
        if (!word[m]) return false;
    }
    return true;
}
}
bool starts(const uint8_t* t, uint32_t n, const char* s, uint32_t& at) {
    for (at = 0; s[at]; ++at)
        if (at >= n || t[at] != uint8_t(s[at])) return false;
    return true;
}
void parse(const uint8_t* t, uint32_t n, State& s) {
    s.kind = switching;
    s.entry[0] = 0;
    uint32_t at = 0, more = 0;
    if (!starts(t, n, head_text, at)) return;
    t += at;
    n -= at;
    if (starts(t, n, "official", at) && starts(t + at, n - at, files_text, more)) {
        s.kind = official;
        return;
    }
    if (starts(t, n, "removed", at) && starts(t + at, n - at, files_text, more)) {
        s.kind = removed;
        return;
    }
    if (!starts(t, n, "installed\",\"entry\":\"", at)) return;
    uint32_t k = 0;
    for (; at < n && k != 31 && id_char(t[at]); ++at, ++k) s.entry[k] = char(t[at]);
    s.entry[k] = 0;
    if (!k || !starts(t + at, n - at, files_text, more)) {
        s.entry[0] = 0;
        return;
    }
    s.kind = installed;
}
bool allowed(Use use, const char* path, bool official) {
    if (!path || !well_formed(path)) return false;
    if (use == Use::blob) {
        if (same(path, "/yaffs2/xy-forever/tmp") || same(path, "/yaffs2/xy-forever/blobs")) return true;
        static const char scratch[] = "/yaffs2/xy-forever/tmp/put-";
        if (prefix(path, scratch)) {
            const char* name = path + sizeof(scratch) - 1;
            for (uint32_t i = 0; i != 17; ++i) {
                if (i == 8) {
                    if (name[i] != '-') return false;
                } else if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f'))) return false;
            }
            return !name[17];
        }
        static const char base[] = "/yaffs2/xy-forever/blobs/";
        if (!prefix(path, base)) return false;
        const char* name = path + sizeof(base) - 1;
        uint32_t n = 0;
        for (; name[n] && n != 64; ++n)
            if (!((name[n] >= '0' && name[n] <= '9') || (name[n] >= 'a' && name[n] <= 'f'))) return false;
        return n == 64 && !name[n];
    }
    if (use == Use::record) return same(path, record_path) || same(path, record_old);
    if (use == Use::saved) return same(path, saved_folder) || same(path, saved_list) || same(path, saved_catalog);
    if (!prefix(path, root) || !path[root_bytes]) return false;
    const char* rel = path + root_bytes;
    if (use == Use::catalog) return same(rel, catalog);
    if (with_part(rel, catalog)) return false;
    const bool dlc =
        (rel[0] | 0x20) == 'd' && (rel[1] | 0x20) == 'l' && (rel[2] | 0x20) == 'c' && (!rel[3] || rel[3] == '/');
    if (dlc || ((rel[0] | 0x20) == 'u' && (rel[1] | 0x20) == 's' && (rel[2] | 0x20) == 'e' && (rel[3] | 0x20) == 'r' &&
                (!rel[4] || rel[4] == '/')))
        return false;
    if (use == Use::make_folder) return true;           // making a folder that exists changes nothing
    return !official;
}
bool line(const uint8_t* t, uint32_t n, uint32_t at, Line& l, bool& bad) {
    bad = false;
    if (at >= n) return false;
    bad = true;
    if (n - at < 68) return false;
    for (uint32_t i = 0; i != 64; ++i)
        if (!is_hex_digit(t[at + i])) return false;
    if (t[at + 64] != ' ' || (t[at + 65] != ' ' && t[at + 65] != '*')) return false;
    uint32_t e = at + 66;
    while (e < n && t[e] != '\n') {
        if (t[e] < 0x20 || t[e] > 0x7e) return false;
        ++e;
    }
    if (e >= n || e == at + 66 || e - at - 66 > max_rel) return false;
    l.hash = at;
    l.path = at + 66;
    l.bytes = e - at - 66;
    l.next = e + 1;
    bad = false;
    return true;
}
int order(const uint8_t* a, uint32_t an, const uint8_t* b, uint32_t bn) {
    for (uint32_t i = 0; i != an && i != bn; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return an == bn ? 0 : an < bn ? -1 : 1;
}
bool hash_equal(const uint8_t* hex, const uint8_t* digest) {
    uint32_t d = 0;
    for (uint32_t i = 0; i != 32; ++i) d |= (unhex(hex[2 * i]) << 4 | unhex(hex[2 * i + 1])) ^ digest[i];
    return !d;
}
void find_begin(LineFinder& f, const char* path) {
    f.path = path;
    f.length = 0;
    while (path[f.length]) ++f.length;
    f.column = 0;
    f.alive = true;
    f.found = false;
}
void find_feed(LineFinder& f, const uint8_t* t, uint32_t n) {
    for (uint32_t i = 0; i != n && !f.found; ++i) {
        const uint8_t c = t[i];
        if (c == '\n') {
            if (f.alive && f.column == 66 + f.length) {
                for (uint32_t k = 0; k != 64; ++k) f.hex[k] = f.line[k];
                f.found = true;
            }
            f.column = 0;
            f.alive = true;
            continue;
        }
        if (!f.alive) continue;
        const uint32_t at = f.column;
        if (at < 64) {
            f.alive = is_hex_digit(c);
            f.line[at] = c;
        } else if (at == 64) f.alive = c == ' ';
        else if (at == 65) f.alive = c == ' ' || c == '*';
        else f.alive = at - 66 < f.length && uint8_t(f.path[at - 66]) == c;
        ++f.column;
    }
}
bool join(char* out, const char* a, const uint8_t* b, uint32_t bn, const char* c) {
    uint32_t n = 0;
    for (; *a; ++a) {
        if (n + 1 >= max_path) return false;
        out[n++] = *a;
    }
    for (uint32_t i = 0; i != bn; ++i) {
        if (n + 1 >= max_path || !b[i]) return false;
        out[n++] = char(b[i]);
    }
    for (; *c; ++c) {
        if (n + 1 >= max_path) return false;
        out[n++] = *c;
    }
    out[n] = 0;
    return true;
}
bool join(char* out, const char* a, const uint8_t* b, uint32_t bn) { return join(out, a, b, bn, ""); }
bool join(char* out, const char* a) { return join(out, a, 0, 0); }
bool live_path(char* out, const uint8_t* rel, uint32_t n) { return join(out, root, rel, n); }
bool entry_path(char* out, const char* entry, const char* rest) {
    return join(out, firmware, bytes(entry), length(entry), rest);
}
void note(Job& j, const char* text) {             // the detail: the text's last 31 bytes
    uint32_t n = length(text), k = 0;
    for (const char* t = n > 31 ? text + n - 31 : text; *t; ++t) j.detail[k++] = *t;
    j.detail[k] = 0;
}
void fail(Job& j, uint32_t error, uint32_t code, const char* why) {
    j.error = error;
    j.code = code;
    j.stage = st_failed;
    note(j, why);
}
void fail(Job& j, uint32_t error, const char* why) { fail(j, error, 0, why); }
}}
