#ifndef XYF_PACK_PLAN_HPP
#define XYF_PACK_PLAN_HPP
#include <stdint.h>
#include "../../native/text.hpp"
// Content packs at boot. Turning a pack on or off, or deleting it, only saves an input (config.json, desired
// packs and the delete marks: config.hpp's text view, `packs=` and `deleted=`; one choice for every base);
// the boot plan does the work, one step at a time, as the mods' converge does (converge.hpp). plan() compares the
// inputs with
// the packs on the device and returns only the steps still needed, always in this order: deletes, then freeing space
// (the blob collector) when anything was deleted, then unlinks, links and imports. Running the plan and planning
// again returns nothing (tests/native/pack_plan_test.cpp). usb_menu_pack_plan.cpp runs the steps.
//
// A pack on the device is one of: an archive (a `.tfw` in xy-forever/inbox/: its file name is its id until it is
// imported), retained (xy-forever/packs/<id>/ with its records in xy-forever/pack-records/<id>/), enabled
// (content/dlc/<id>/ with its records). An imported pack's record names the `.tfw` it came from (source=), so an input
// that names the `.tfw` still finds the pack after its import. An official firmware `.tfw` in the inbox (header byte
// 0x44 = 1; content packs have 6) is never a pack: it is left for the firmware list. Packs in content/dlc/
// without our records (k_foreign: teenage engineering's updater put them there) count as installed and on. One
// turned off (its name in the off list: `off=`, saved apart because the packs= lists saved before never named these
// packs) is taken over first (op_take: its files sealed into the blob store and linked back in place, then our records,
// usb_menu_pack_take.cpp), then turned off as ours; one deleted is deleted as it is (no take-over). One pack
// is one
// pack, by its folder (the manifest's, which the Sound packs page reads from a .tfw: its peek): a .tfw whose pack is on
// the device already (duplicate()) is no pack of its own; the menu removes it quietly (usb_menu_pack_list.cpp),
// never a plan step. A .tfw turned on whose folder is there already (retained, enabled or not ours) is installed:
// the import step only removes the .tfw (usb_menu_pack_plan.cpp), never a second copy.
// Compatibility (keeps base switching possible): every record says the bases the pack runs on (runs_on=official: teenage
// engineering's sound packs). A sound pack is only data the OS reads from content/dlc/, so it runs on any base (the
// previous OS, Open-XY: all 1.2.1); content/dlc/ is the same on every base (a base switch never moves it). Unknown means
// unavailable: such a pack is never linked. runs() is the one rule (the Sound packs page and the plan).
// A firmware in the library marked for deletion (the Firmware page's m4: its id among the delete marks) is k_library:
// the boot plan adds it (never the scan), and plan() only deletes it, then frees space, as a pack.
// Pure and header-only: static functions (an inline, weak function is a register call on Blackfin).
namespace xyf { namespace packs {
// a firmware marked for deletion is no pack: plan() takes a mask of library rows (at most max_firmware) and its
// steps name a row as pack = max_packs + row (is_firmware).
static const uint32_t max_packs = 24, max_firmware = 16, name_bytes = 64,
                      max_steps = 2 * max_packs + 2 + 2 * max_firmware, label_bytes = 32,
                      heading_chars = 26; // about what the progress heading shows whole (300 px of body text)
enum Kind : uint8_t { k_none = 0, k_archive, k_retained, k_enabled, k_firmware, k_foreign, k_library };
struct Pack {
    uint8_t kind, runs_official;        // runs_official: its record says runs_on=official
    char id[name_bytes];                // its folder (retained, enabled) or its .tfw file name (archive, firmware)
    char source[name_bytes];            // the .tfw it was imported from (its record's source=); "": not known
};
struct Actual {
    uint32_t count, overflow;           // overflow: more packs than max_packs (the plan refuses then)
    Pack packs[max_packs];
    // Inbox firmware has a separate quota. Its id is the file name, source the prospective library id.
    uint32_t firmware_count;
    Pack firmware[max_firmware];
};
enum Op : uint8_t { op_delete = 1, op_collect, op_unlink, op_link, op_import, op_take };
struct Step {
    uint8_t op, link, pack;             // pack: its index in Actual (op_collect: none); link: an import then links it
};
static inline bool is_firmware(const Step& s) { return s.op != op_collect && s.pack >= max_packs; }
static const uint32_t inbox_first = max_packs + max_firmware;
static inline bool is_inbox(const Step& s) { return s.pack >= inbox_first; }
struct Plan {
    uint32_t count;
    Step steps[max_steps];
};
using xyf_core::text::same;
// Is name one of list's comma-separated names (list: a config text view value, n bytes; 0: none)?
static inline bool listed(const char* list, uint32_t n, const char* name) {
    if (!name[0]) return false;
    for (uint32_t at = 0; list && at < n;) {
        uint32_t end = at, k = 0;
        while (end < n && list[end] != ',') ++end;
        while (at + k < end && name[k] && list[at + k] == name[k]) ++k;
        if (at + k == end && !name[k]) return true;
        at = end + 1;
    }
    return false;
}
// A pack is named by its id, or by the .tfw it was imported from.
static inline bool named(const char* list, uint32_t n, const Pack& p) {
    return listed(list, n, p.id) || (p.source[0] && listed(list, n, p.source));
}
// The .tfw an archive is, already imported: a retained or enabled pack whose source is its name. deleted, deleted_n:
// the delete marks; a pack marked for deletion does not count (a new copy of a pack being deleted is imported).
static inline bool imported(const Actual& a, const char* tfw, const char* deleted = 0, uint32_t deleted_n = 0) {
    for (uint32_t i = 0; i != a.count; ++i)
        if ((a.packs[i].kind == k_retained || a.packs[i].kind == k_enabled) && same(a.packs[i].source, tfw) &&
            !named(deleted, deleted_n, a.packs[i]))
            return true;
    return false;
}
// archive i is a pack on the device already: imported from it (a record's source=), or its folder (folders[j]:
// archive j's, from its peek; "" not read yet) is a retained, enabled or unrecorded pack, or an earlier archive's.
// gone[j]: pack j is marked for deletion (0: none is): it does not count (a new copy of a pack being deleted stays).
// duplicate_of: the pack it is (its index), or a.count: none.
static inline uint32_t duplicate_of(const Actual& a, uint32_t i, const char* const* folders, const bool* gone = 0) {
    const Pack& k = a.packs[i];
    if (k.kind != k_archive || (gone && gone[i])) return a.count;
    const char* folder = folders[i];
    for (uint32_t j = 0; j != a.count; ++j) {
        const Pack& o = a.packs[j];
        if (gone && gone[j]) continue;
        const bool installed = o.kind == k_retained || o.kind == k_enabled || o.kind == k_foreign;
        if (installed && o.kind != k_foreign && same(o.source, k.id)) return j; // imported from it
        if (!folder[0]) continue;
        if (installed && same(o.id, folder)) return j;
        if (j < i && o.kind == k_archive && same(folders[j], folder)) return j;
    }
    return a.count;
}
static inline bool duplicate(const Actual& a, uint32_t i, const char* const* folders, const bool* gone = 0) {
    return duplicate_of(a, i, folders, gone) != a.count;
}
// A pack named by name (its id, or the .tfw it came from), or not.
static inline bool names_one(const Actual& a, const char* name) {
    for (uint32_t i = 0; i != a.count; ++i)
        if (same(a.packs[i].id, name) || (a.packs[i].source[0] && same(a.packs[i].source, name))) return true;
    return false;
}
static inline bool runs(const Pack& k) { return k.kind == k_archive || k.runs_official; } // a .tfw: a TE sound pack
static inline void add(Plan& p, uint8_t op, uint32_t pack, uint8_t link = 0) {
    if (p.count == max_steps) return;
    p.steps[p.count].op = op;
    p.steps[p.count].pack = uint8_t(pack);
    p.steps[p.count].link = link;
    ++p.count;
}
// on, on_n: the packs turned on; deleted, deleted_n: the delete marks; off, off_n: the packs without our
// records turned off (by their folder).
static inline void plan(const char* on, uint32_t on_n, const char* deleted, uint32_t deleted_n, const Actual& a,
                        Plan& p, const char* off = 0, uint32_t off_n = 0, uint32_t firmware = 0,
                        bool retry_delete = false) {
    p.count = 0;
    // A cut after moving a package out of its library hides it from the new scan.
    // Its delete mark survives until collection has removed its unreferenced aliases.
    bool freed = retry_delete;
    for (uint32_t i = 0; i != a.count; ++i) { // deletes: a marked pack (a .tfw already imported: the menu's)
        const Pack& k = a.packs[i];
        if (k.kind == k_firmware) continue;
        if (named(deleted, deleted_n, k)) {
            add(p, op_delete, i);
            freed = freed || k.kind != k_archive;
        }
    }
    // the firmwares marked for deletion (library rows), the last row first: a delete reads the library again,
    // which closes the gap it left, so a row before it still names the same firmware
    for (uint32_t row = max_firmware; row-- != 0;)
        if (firmware >> row & 1) {
            add(p, op_delete, max_packs + row);
            freed = true;
        }
    if (freed) add(p, op_collect, 0);
    for (uint32_t pass = 0; pass != 3; ++pass)
        for (uint32_t i = 0; i != a.count; ++i) {
            const Pack& k = a.packs[i];
            if (k.kind == k_firmware || k.kind == k_library || named(deleted, deleted_n, k)) continue;
            if (k.kind == k_foreign) { // on until turned off; then taken over, and turned off as ours
                if (pass == 0 && listed(off, off_n, k.id)) add(p, op_take, i), add(p, op_unlink, i);
                continue;
            }
            const bool want = named(on, on_n, k);
            if (pass == 0 && k.kind == k_enabled && !want) add(p, op_unlink, i);
            if (pass == 1 && k.kind == k_retained && want && runs(k)) add(p, op_link, i);
            if (pass == 2 && k.kind == k_archive && want && !imported(a, k.id, deleted, deleted_n))
                add(p, op_import, i, 1);
        }
}
// The step's label as the progress screen shows it ("Importing snaps"), at most label_bytes - 1 bytes. Name, the
// pack's name as the Sound packs page shows it (its manifest's, a .tfw's from its peek); 0: a folder's own name, a .tfw's
// not known ("a sound pack": a .tfw's file name is not the pack's); "": "a sound pack". A label over heading_chars
// could be cut in the screen's heading: "a sound pack" then too.
static inline void label(const Step& s, const Actual& a, char* out, const char* name = 0) {
    const char* verb = s.op == op_delete ?
                           (!is_firmware(s) && a.packs[s.pack].kind == k_archive ? "Removing " : "Deleting ") :
                       s.op == op_collect ? "Freeing space" :
                       s.op == op_unlink  ? "Turning off " :
                       s.op == op_link    ? "Turning on " :
                       s.op == op_take    ? "Taking over " :
                                            "Importing ";
    uint32_t n = 0;
    while (*verb && n + 1 < label_bytes) out[n++] = *verb++;
    const bool firmware = is_firmware(s);
    if (!name && s.op != op_collect && !firmware && a.packs[s.pack].kind != k_archive) name = a.packs[s.pack].id;
    const char* some = firmware ? "a firmware" : "a sound pack";
    if (s.op == op_collect) name = "";
    else if (!name || !*name) name = some;
    uint32_t k = 0;
    while (name[k]) ++k;
    if (n + k > heading_chars) name = some;
    while (*name && n + 1 < label_bytes) out[n++] = *name++;
    out[n] = 0;
}
// A pack name as a save takes it (its folder, or its .tfw in the inbox): 1..63 printable ASCII bytes, none of / \ : , "
// and not ending in '.' or ' ' (as usb_menu's pack names, mods_io pack_save).
static inline bool name_ok(const char* s, uint32_t n) {
    if (!n || n >= name_bytes || s[n - 1] == '.' || s[n - 1] == ' ') return false;
    for (uint32_t i = 0; i != n; ++i)
        if (s[i] < 0x20 || s[i] > 0x7e || s[i] == '/' || s[i] == '\\' || s[i] == ':' || s[i] == ',' || s[i] == '"')
            return false;
    return true;
}
// The saved pack inputs as config.set version 2 sends them (n bytes, the record's text view lines): at most one
// `packs=` line (the packs turned on, the same for every base), then at most one `deleted=` line and at
// most one `off=` line, in either order; each line ends in LF and lists names (name_ok) comma-separated, none twice; a
// list may be empty.
static inline bool inputs_ok(const char* t, uint32_t n) {
    uint32_t lines = 0; // 1: packs= seen; 2: deleted= seen; 4: off= seen (8: any line)
    for (uint32_t at = 0; at < n;) {
        uint32_t end = at;
        while (end < n && t[end] != '\n') ++end;
        if (end == n) return false;                            // a line without its LF
        uint32_t eq = at;
        while (eq < end && t[eq] != '=') ++eq;
        if (eq == end) return false;
        const bool packs = eq - at == 5 && t[at] == 'p' && t[at + 1] == 'a' && t[at + 2] == 'c' && t[at + 3] == 'k' &&
                           t[at + 4] == 's';
        const bool marks = eq - at == 7 && t[at] == 'd' && t[at + 1] == 'e' && t[at + 2] == 'l' && t[at + 3] == 'e' &&
                           t[at + 4] == 't' && t[at + 5] == 'e' && t[at + 6] == 'd';
        const bool offs = eq - at == 3 && t[at] == 'o' && t[at + 1] == 'f' && t[at + 2] == 'f';
        const uint32_t bit = packs ? 1u : marks ? 2u : offs ? 4u : 0u;
        if (!bit || (lines & bit) || (packs && lines)) return false; // packs= first, each line once
        lines |= bit | 8u;
        for (uint32_t s = eq + 1; s < end;) {
            uint32_t e = s;
            while (e < end && t[e] != ',') ++e;
            if (!name_ok(t + s, e - s)) return false;
            for (uint32_t o = eq + 1; o < s;) {                    // none twice
                uint32_t f = o;
                while (t[f] != ',') ++f;
                uint32_t k = 0;
                while (f - o == e - s && k != e - s && t[o + k] == t[s + k]) ++k;
                if (f - o == e - s && k == e - s) return false;
                o = f + 1;
            }
            s = e + 1;
            if (e != end && s == end) return false;                // a trailing comma
        }
        at = end + 1;
    }
    return true;
}
// An inbox file's first bytes (n of them): k_firmware for an official firmware .tfw (babecafe, beefcafe at 0x40, then
// byte 0x44 = 1), else k_archive (a content pack's is 6; the import itself checks the rest).
static inline uint8_t tfw_kind(const uint8_t* head, uint32_t n) {
    const bool outer = n > 0x44 && head[0] == 0xba && head[1] == 0xbe && head[2] == 0xca && head[3] == 0xfe &&
                       head[0x40] == 0xbe && head[0x41] == 0xef && head[0x42] == 0xca && head[0x43] == 0xfe;
    return outer && head[0x44] == 1 ? k_firmware : k_archive;
}
// a content pack .tfw's identity from its first n bytes: the SHA-256 its header declares for its ciphertext (the
// import's record keeps it as sha256=), as tfw::parse places it (babecafe + beefcafe: header at 0x80; beefcafe: 0x40).
// False: no such header in those bytes.
static const uint32_t identity_head = 0x80 + 0x9c + 32;
static inline bool tfw_identity(const uint8_t* head, uint32_t n, uint8_t* digest) {
    auto magic = [&](uint32_t at, uint8_t a, uint8_t b) {
        return n >= at + 4 && head[at] == a && head[at + 1] == b && head[at + 2] == 0xca && head[at + 3] == 0xfe;
    };
    const uint32_t base = magic(0, 0xba, 0xbe) && magic(0x40, 0xbe, 0xef) ? 0x80u : magic(0, 0xbe, 0xef) ? 0x40u : 0u;
    if (!base || n < base + 0x9c + 32) return false;
    for (uint32_t i = 0; i != 32; ++i) digest[i] = head[base + 0x9c + i];
    return true;
}
// the Sound packs page's figures (usb_menu_pack_list.cpp). A pack manifest's text (teenage engineering's
// manifest.json: "name", "version", "author"): key's string value, printable ASCII (any other byte as '?'; escapes
// as the character escaped), cut to room - 1 bytes. False: no such key with a string value (out "").
static inline bool manifest_text(const char* json, uint32_t n, const char* key, char* out, uint32_t room) {
    out[0] = 0;
    uint32_t k = 0;
    while (key[k]) ++k;
    for (uint32_t at = 0; at + k + 2 < n; ++at) {
        if (json[at] != '"') continue;
        uint32_t i = 0;
        while (i != k && json[at + 1 + i] == key[i]) ++i;
        if (i != k || json[at + 1 + k] != '"') continue;
        uint32_t v = at + k + 2;
        while (v < n && (json[v] == ' ' || json[v] == '\t' || json[v] == '\r' || json[v] == '\n')) ++v;
        if (v >= n || json[v] != ':') continue;
        ++v;
        while (v < n && (json[v] == ' ' || json[v] == '\t' || json[v] == '\r' || json[v] == '\n')) ++v;
        if (v >= n || json[v] != '"') return false;
        uint32_t o = 0;
        for (++v; v < n && json[v] != '"'; ++v) {
            if (json[v] == '\\' && v + 1 < n) ++v;
            const char c = json[v];
            if (o + 1 < room) out[o++] = c >= 0x20 && c <= 0x7e ? c : '?';
        }
        out[o] = 0;
        return v < n;
    }
    return false;
}
// Bytes in KiB, rounded up.
static inline uint32_t kib(uint32_t bytes) { return (bytes >> 10) + ((bytes & 1023u) ? 1u : 0u); }
// The disk free after the next boot, in KiB (free_kib: free now): a .tfw turned on and not imported yet costs its
// unpacked size less the .tfw (the import deletes it); a pack marked for deletion frees its unpacked size, a marked
// .tfw its own. Turning an imported pack on or off only adds or removes links. Unknown sizes (0) count nothing.
struct Cost {
    uint8_t kind;           // Kind
    bool on, marked;
    uint32_t bytes, file;   // unpacked; the .tfw's own size
};
static inline uint32_t disk_after(uint32_t free_kib, const Cost* costs, uint32_t count) {
    uint32_t gain = free_kib, cost = 0;   // 32-bit sums, saturated (no 64-bit helpers on Blackfin)
    auto add = [](uint32_t& sum, uint32_t v) { sum = sum + v < sum ? 0xffffffffu : sum + v; };
    for (uint32_t i = 0; i != count; ++i) {
        const Cost& c = costs[i];
        if (c.marked) add(gain, c.kind == k_archive ? kib(c.file) : kib(c.bytes));
        else if (c.kind == k_archive && c.on && c.bytes) {
            add(gain, kib(c.file));
            add(cost, kib(c.bytes));
        }
    }
    return gain > cost ? gain - cost : 0u;
}
// how much the packs the next boot unpacks do not fit by, in KiB (0: they fit; the boot is refused
// otherwise). Each import unpacks next to its .tfw (deleted only once it is done), after the deletes freed theirs.
static inline uint32_t disk_short(uint32_t free_kib, const Cost* costs, uint32_t count) {
    uint32_t have = free_kib, need = 0;
    auto add = [](uint32_t& sum, uint32_t v) { sum = sum + v < sum ? 0xffffffffu : sum + v; };
    for (uint32_t i = 0; i != count; ++i) {
        const Cost& c = costs[i];
        if (c.marked) add(have, c.kind == k_archive ? kib(c.file) : kib(c.bytes));
        else if (c.kind == k_archive && c.on && c.bytes) add(need, kib(c.bytes));
    }
    return need > have ? need - have : 0u;
}
// A size as the menu shows it: "1,856 MiB", under 100 MiB with one decimal ("34.2 MiB"), under 1 MiB "812 KiB" (kib:
// KiB; rounded down). out: 16 bytes. No division (Blackfin).
static inline void size_text(char* out, uint32_t kib_value) {
    uint32_t whole = kib_value >> 10, tenth = ((kib_value & 1023u) * 10u) >> 10, n = 0;
    const bool mib = whole != 0, gib = whole >= 1024;
    if (gib) {
        tenth = ((whole & 1023u) * 10u) >> 10;
        whole >>= 10;
    } else if (!mib) whole = kib_value;
    char digits[10];
    uint32_t d = 0;
    static const uint32_t tens[9] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u};
    for (uint32_t t = 0; t != 9; ++t) {
        uint32_t q = 0;
        while (whole >= tens[t]) {
            whole -= tens[t];
            ++q;
        }
        if (q || d) digits[d++] = char('0' + q);
    }
    digits[d++] = char('0' + whole);
    for (uint32_t i = 0; i != d; ++i) {
        if (i && (d - i == 3 || d - i == 6)) out[n++] = ',';
        out[n++] = digits[i];
    }
    if (mib && d < 3) {
        out[n++] = '.';
        out[n++] = char('0' + tenth);
    }
    const char* unit = gib ? " GiB" : mib ? " MiB" : " KiB";
    while (*unit) out[n++] = *unit++;
    out[n] = 0;
}
// The same, never less than it is: what is missing, or to be freed.
static inline void size_text_up(char* out, uint32_t kib_value) {
    size_text(out, kib_value + (kib_value < 1024u               ? 0u :
                                kib_value < (100u << 10) - 102u ? 102u :
                                kib_value < (1023u << 10)       ? 1023u :
                                                                  104857u));
}
}}
#endif
