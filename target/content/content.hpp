#ifndef XYF_CONTENT_HPP
#define XYF_CONTENT_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "../../native/text.hpp"
// What /yaffs2/content/ currently matches (the content state record, docs/storage/state.md "Content
// state"), and the one path rule for every write the content switch makes (allowed). Freestanding, header
// only: processor A reads the record's head in the library scan (library.hpp), processor B runs the
// switch (content_job.hpp). Functions are static: an inline (weak) function is a register call on Blackfin,
// which the builder's call audit rejects.
//
// The record, /yaffs2/xy-forever/content-state.json (schema xy-forever.content-state), written as .part and renamed
// over. Its layout is the format (the switch writes it; A reads its head by the exact bytes, B its files line by line):
//   {"schema":"xy-forever.content-state","schema_version":1,"state":"<state>"<id>,"files":[    the head, one line
//   ["<path>","<64 hex>"],                         one line per file XY Forever installed in /yaffs2/content/
//   ["<path>"]                                     (relative to it, any order; the SHA-256 written, or none)
//   ]}
// state "official" (also: no record at all); "installed" with ,"entry":"<id>": content/ matches library entry <id>
// (an assembled mod set); "switching" with ,"target":"<id>": a switch started and has not finished: nothing boots.
// A's engine never renames onto an existing file, so the record is replaced in steps: record -> .old,
// .part -> record, .old removed. Only a .old (a cut between) reads as switching, never as official.
namespace xyf { namespace content {
// what the first start found: {"differs":true|false}, whether OS 1.2.1's content as found differs from official
// (a file changed or missing: its list is not the official one; schema xy-forever.found).
XYF_SHARED_CONST char found_note[] = "/yaffs2/xy-forever/found.json";
// the previous OS's entry. Its own files stay only in content/ (the first start copies none of them); a switch
// away moves each into firmware/previous/content/ first (content_job.hpp st_keep).
XYF_SHARED_CONST char previous_entry[] = "previous";
XYF_SHARED_CONST char found_schema[] = "xy-forever.found";
XYF_SHARED_CONST char record_path[] = "/yaffs2/xy-forever/content-state.json";
XYF_SHARED_CONST char record_old[] = "/yaffs2/xy-forever/content-state.json.old"; // the record while it is replaced
XYF_SHARED_CONST char head_text[] = "{\"schema\":\"xy-forever.content-state\",\"schema_version\":1,\"state\":\"";
XYF_SHARED_CONST char files_text[] = "\",\"files\":[\n";
XYF_SHARED_CONST char saved_folder[] = "/yaffs2/xy-forever/content-official";
XYF_SHARED_CONST char saved_list[] = "/yaffs2/xy-forever/content-official/content.sha256";
XYF_SHARED_CONST char managed_list[] = "/yaffs2/xy-forever/content-official/managed.sha256";
XYF_SHARED_CONST char original_list[] = "/yaffs2/xy-forever/firmware/opxy-121/content.sha256";
XYF_SHARED_CONST char saved_catalog[] = "/yaffs2/xy-forever/content-official/op1_factory.json";
// A stock restore began: its files are ordinary ones, as an owner's are, until the next switch has replaced them.
XYF_SHARED_CONST char restored[] = "/yaffs2/xy-forever/recovery/restored";
XYF_SHARED_CONST char root[] = "/yaffs2/content/";         // the OS's content folder
XYF_SHARED_CONST char catalog[] = "op1_factory.json";       // relative to root
static const uint32_t root_bytes = sizeof(root) - 1;
static const uint32_t max_path = 240;                   // bytes with the NUL (file_engine::max_path)
static const uint32_t max_rel = 160;                    // a listed path (docs/storage/packages.md files.sha256)
static const uint32_t head_bytes = 128;                 // A reads only this much of the record (the head)

enum Kind : uint32_t { official = 0, installed = 1, switching = 2, removed = 3 };
struct State {
    uint32_t kind;
    char entry[32];
};        // entry: for installed

static inline bool id_char(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}
static inline bool starts(const uint8_t* t, uint32_t n, const char* s, uint32_t& at) {
    for (at = 0; s[at]; ++at)
        if (at >= n || t[at] != uint8_t(s[at])) return false;
    return true;
}
// The record's head. Anything but the official and installed heads is "switching" (needs repair: nothing boots).
static inline void parse(const uint8_t* t, uint32_t n, State& s) {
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
// Processor A (library scan, read-only direct API): no record (and no .old) = official; only a .old, or a
// record it cannot read whole enough = switching.
template<class Fs> static void read_state(Fs& fs, State& s) {
    s.kind = official;
    s.entry[0] = 0;
    const int fd = fs.direct_open(record_path);
    if (fd < 0) {
        const int old = fs.direct_open(record_old);
        if (old >= 0) {
            fs.direct_close(old);
            s.kind = switching;
        }
        return;
    }
    uint8_t head[head_bytes];
    uint32_t n = 0;
    for (uint32_t guard = 0; guard != 8 && n != head_bytes; ++guard) {
        const int got = fs.direct_read(fd, head + n, head_bytes - n);
        if (got <= 0 || uint32_t(got) > head_bytes - n) break;
        n += uint32_t(got);
    }
    fs.direct_close(fd);
    parse(head, n, s);
}
using xyf_core::text::same;
// THE rule (library content_installed): an assembled mod set's (or an entry's own) content is installed when
// the state is
// installed for it; every other entry runs on the official content. Switching: nothing is installed.
static inline bool matches(const State& s, const char* id, bool mod_set) {
    if (s.kind == switching) return false;
    return mod_set ? s.kind == installed && same(s.entry, id) : s.kind == official;
}

// ---- the path rule: every path the content switch writes, renames onto, removes or makes
enum class Use : uint32_t {
    blob,            // verified raw SHA-256 cache and its scratch folder
    record,          // the record (or its .part)
    saved,           // the saved official catalog and list (or their .part), their folder
    catalog,         // /yaffs2/content/op1_factory.json (or its .part)
    install,         // a file of the target entry's files.sha256 (or its .part)
    make_folder,     // a folder for an install path
    remove_file,     // a file the record says XY Forever installed (or its .part)
    remove_folder    // a folder left empty by remove_file
};
static inline bool prefix(const char* s, const char* p) {
    for (; *p; ++p, ++s)
        if (*s != *p) return false;
    return true;
}
static inline bool with_part(const char* path, const char* name) {      // name, or name + ".part"
    while (*name && *path == *name) ++path, ++name;
    return !*name && (!*path || same(path, ".part"));
}
// /yaffs2/..., below max_path, components neither empty nor . or .., printable ASCII without \ : and " (the record
// holds paths as JSON text, unescaped), no name
// holding "bootloader" (any case: /yaffs2/bootloader.dev is never touched).
static inline bool well_formed(const char* path) {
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
// official: the path (relative to root, without ".part") is listed in the official content.sha256 (install,
// remove_file) or is a folder of a listed path (remove_folder). Writes: only the record, the saved official
// files and, in /yaffs2/content/, the catalog and non-official paths outside dlc/. Never user/, the boot
// partition or bootloader.dev (not under these roots, or refused by well_formed).
static inline bool allowed(Use use, const char* path, bool official) {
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
    if (use == Use::record) return with_part(path, record_path) || same(path, record_old);
    if (use == Use::saved)
        return same(path, saved_folder) || with_part(path, saved_list) || with_part(path, saved_catalog);
    if (!prefix(path, root) || !path[root_bytes]) return false;
    const char* rel = path + root_bytes;
    if (use == Use::catalog) return with_part(rel, catalog);
    if (with_part(rel, catalog)) return false;
    const bool dlc =
        (rel[0] | 0x20) == 'd' && (rel[1] | 0x20) == 'l' && (rel[2] | 0x20) == 'c' && (!rel[3] || rel[3] == '/');
    if (dlc || ((rel[0] | 0x20) == 'u' && (rel[1] | 0x20) == 's' && (rel[2] | 0x20) == 'e' && (rel[3] | 0x20) == 'r' &&
                (!rel[4] || rel[4] == '/')))
        return false;
    if (use == Use::make_folder) return true;           // making a folder that exists changes nothing
    return !official;
}

// ---- shasum lists (files.sha256, content.sha256): `<64 hex><space><space or *><path>` LF
struct Line {
    uint32_t hash, path, bytes, next;
};      // offsets into the text
using xyf_core::text::is_hex_digit;
// The line at `at`. False at the end (bad = false) or on a malformed line (bad = true).
static inline bool line(const uint8_t* t, uint32_t n, uint32_t at, Line& l, bool& bad) {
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
// Bytewise order of two byte strings (LC_ALL=C sort).
static inline int order(const uint8_t* a, uint32_t an, const uint8_t* b, uint32_t bn) {
    for (uint32_t i = 0; i != an && i != bn; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return an == bn ? 0 : an < bn ? -1 : 1;
}
static inline uint32_t unhex(uint8_t c) { return c <= '9' ? uint32_t(c - '0') : uint32_t(c - 'a' + 10); }
static inline bool hash_equal(const uint8_t* hex, const uint8_t* digest) {
    uint32_t d = 0;
    for (uint32_t i = 0; i != 32; ++i) d |= (unhex(hex[2 * i]) << 4 | unhex(hex[2 * i + 1])) ^ digest[i];
    return !d;
}
// the catalog's line in a list: files.sha256 names it as list_catalog, content.sha256 as catalog. A reads the
// list in pieces (find_feed, any split): hex is the first well-formed LF-ended line with exactly that path's hash.
XYF_SHARED_CONST char list_catalog[] = "content/op1_factory.json";
struct LineFinder {
    const char* path;
    uint32_t column, length;
    bool alive, found;
    uint8_t line[64], hex[64];
};
static inline void find_begin(LineFinder& f, const char* path) {
    f.path = path;
    f.length = 0;
    while (path[f.length]) ++f.length;
    f.column = 0;
    f.alive = true;
    f.found = false;
}
static inline void find_feed(LineFinder& f, const uint8_t* t, uint32_t n) {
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
}}
#endif
