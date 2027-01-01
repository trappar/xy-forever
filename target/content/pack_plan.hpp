#ifndef XYF_PACK_PLAN_HPP
#define XYF_PACK_PLAN_HPP
#include <stdint.h>
#include "../../native/pack_names.hpp"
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
// max_packs: what the tables hold (menu/usb_menu_pack_list.hpp, boot/mods_io.hpp). Packs past it are not listed and stay
// as they are (Actual::overflow): everything works on with those listed, which are the installed ones first.
static const uint32_t max_packs = 256, max_firmware = 16, name_bytes = 64,
                      max_steps = 2 * max_packs + 4 + 2 * max_firmware, label_bytes = 32,
                      heading_chars = 26; // about what the progress heading shows whole (300 px of body text)
enum Kind : uint8_t { k_none = 0, k_archive, k_retained, k_enabled, k_firmware, k_foreign, k_library };
struct Pack {
    uint8_t kind, runs_official;        // runs_official: its record says runs_on=official
    char id[name_bytes];                // its folder (retained, enabled) or its .tfw file name (archive, firmware)
    char source[name_bytes];            // the .tfw it was imported from (its record's source=); "": not known
};
struct Actual {
    uint32_t count, overflow;           // overflow: there are more packs than max_packs
    Pack packs[max_packs];
    // Inbox firmware has a separate quota. Its id is the file name, source the prospective library id.
    uint32_t firmware_count;
    Pack firmware[max_firmware];
};
enum Op : uint8_t { op_delete = 1, op_collect, op_unlink, op_link, op_import, op_take };
struct Step {
    uint8_t op, link;                   // link: an import then links it
    uint16_t pack;                      // its index in Actual (op_collect: none)
};
static inline bool is_firmware(const Step& s) { return s.op != op_collect && s.pack >= max_packs; }
static const uint32_t inbox_first = max_packs + max_firmware;
static inline bool is_inbox(const Step& s) { return s.pack >= inbox_first; }
struct Plan {
    uint32_t count;
    Step steps[max_steps];
};
using xyf_core::text::same;
static inline bool installed(const Pack& k) { return k.kind == k_retained || k.kind == k_enabled; }

// ---- names to packs, in the same time however many there are ----
// Open addressing over the caller's names: a slot is a tag + 1 (0: free). At most half of the slots are used.
static const uint32_t index_slots = 1024;
struct Index {
    uint16_t at[index_slots];
};
static inline void clear(Index& x) {
    for (uint32_t i = 0; i != index_slots; ++i) x.at[i] = 0;
}
static inline uint32_t hash(const char* name) {
    uint32_t h = 5381;
    while (*name) h = (h << 5) + h + uint8_t(*name++);
    return h ^ h >> 10;
}
static inline void put(Index& x, const char* name, uint32_t tag) {
    uint32_t h = hash(name) & (index_slots - 1);
    while (x.at[h]) h = (h + 1) & (index_slots - 1);
    x.at[h] = uint16_t(tag + 1);
}
static const uint32_t no_tag = ~0u;
// The first tag put under name that is(tag) takes.
template<class Is> static inline uint32_t find(const Index& x, const char* name, Is is) {
    for (uint32_t h = hash(name) & (index_slots - 1); x.at[h]; h = (h + 1) & (index_slots - 1))
        if (is(x.at[h] - 1u)) return x.at[h] - 1u;
    return no_tag;
}

// ---- the saved pack inputs (config.json desired.packs, deleted, off) ----
// A row per name, whatever lists name it: a pack's folder, a .tfw in the inbox, or a firmware's library id. saved: a
// choice of packs turned on is saved (false: the enabled packs stay on).
using xyf_core::names::in_deleted;
using xyf_core::names::in_off;
using xyf_core::names::in_packs;
static const uint32_t max_names = max_packs + max_firmware + 48; // (a few names of packs not listed, or gone)
struct Choice {
    xyf_core::names::List list;
    xyf_core::names::Row rows[max_names];
    uint32_t used; // names with a list (the rest of count: free again)
    Index index;
};
static inline uint32_t row_of(const Choice& c, const char* name) {
    return find(c.index, name, [&](uint32_t r) { return c.rows[r].lists && same(c.rows[r].name, name); });
}
static inline uint32_t lists_of(const Choice& c, const char* name) {
    const uint32_t r = name[0] ? row_of(c, name) : no_tag;
    return r == no_tag ? 0u : c.rows[r].lists;
}
// The lists that name pack k: by its id, or by the .tfw it was imported from.
static inline uint32_t lists_of(const Choice& c, const Pack& k) { return lists_of(c, k.id) | lists_of(c, k.source); }
static inline void clear(Choice& c) {
    c.list.rows = c.rows;
    c.list.count = c.used = 0;
    c.list.saved = false;
    clear(c.index);
}
// name put in the lists add and taken out of drop. False: no room for one more name (nothing changed).
static inline bool edit(Choice& c, const char* name, uint32_t add, uint32_t drop) {
    uint32_t r = row_of(c, name);
    if (r == no_tag) {
        if (!add) return true;
        if (c.list.count == max_names) { // the rows free again go
            if (c.used == max_names) return false;
            clear(c.index);
            uint32_t n = 0;
            for (uint32_t i = 0; i != max_names; ++i) {
                if (!c.rows[i].lists) continue;
                if (n != i) c.rows[n] = c.rows[i];
                put(c.index, c.rows[n].name, n);
                ++n;
            }
            c.list.count = n;
        }
        r = c.list.count++;
        ++c.used;
        uint32_t n = 0;
        for (; name[n] && n + 1 < name_bytes; ++n) c.rows[r].name[n] = name[n];
        c.rows[r].name[n] = 0;
        c.rows[r].lists = 0;
        put(c.index, c.rows[r].name, r);
    }
    c.rows[r].lists = uint8_t((c.rows[r].lists & ~drop) | add);
    if (!c.rows[r].lists) --c.used;
    return true;
}
// Whether any name is in one of lists.
static inline bool any(const Choice& c, uint32_t lists) {
    for (uint32_t i = 0; i != c.list.count; ++i)
        if (c.rows[i].lists & lists) return true;
    return false;
}

// ---- the packs by name ----
enum By : uint32_t { by_id = 1, by_source = 2, by_folder = 4 }; // a tag: the pack's index * 4 + 0, 1, 2
static inline void add_pack(Index& x, const Actual& a, uint32_t i) {
    put(x, a.packs[i].id, 4 * i);
    if (a.packs[i].source[0]) put(x, a.packs[i].source, 4 * i + 1);
}
static inline void index_packs(Index& x, const Actual& a) {
    clear(x);
    for (uint32_t i = 0; i != a.count; ++i) add_pack(x, a, i);
}
// The pack named name (by: its id, the .tfw it was imported from) that is(pack) takes, or a.count.
template<class Is>
static inline uint32_t pack_named(const Index& x, const Actual& a, const char* name, uint32_t by, Is is) {
    const uint32_t tag = find(x, name, [&](uint32_t t) {
        const Pack& k = a.packs[t >> 2];
        return (by >> (t & 3u) & 1u) && same(t & 1u ? k.source : k.id, name) && is(k);
    });
    return tag == no_tag ? a.count : tag >> 2;
}
// A pack named by name (its id, or the .tfw it came from), or not.
static inline bool names_one(const Index& x, const Actual& a, const char* name) {
    return pack_named(x, a, name, by_id | by_source, [](const Pack&) { return true; }) != a.count;
}
// The .tfw an archive is, already imported: a retained or enabled pack whose source is its name. c: a pack marked for
// deletion does not count (a new copy of a pack being deleted is imported); 0: none is marked.
static inline bool imported(const Index& x, const Actual& a, const char* tfw, const Choice* c = 0) {
    return pack_named(x, a, tfw, by_source,
                      [&](const Pack& k) { return installed(k) && !(c && lists_of(*c, k) & in_deleted); }) != a.count;
}
// Which archives are a pack on the device already: imported from it (a record's source=), or its folder (folders[i]:
// archive i's, from its peek; "" not read yet) is a retained, enabled or unrecorded pack, or an earlier archive's.
// gone[i]: pack i is marked for deletion (0: none is): it does not count (a new copy of a pack being deleted stays).
// of[i]: the pack it is (its index), or a.count: none. x: room to work in.
static inline void duplicates(const Actual& a, const char* const* folders, const bool* gone, Index& x, uint16_t* of) {
    clear(x);
    for (uint32_t i = 0; i != a.count; ++i) {
        const Pack& k = a.packs[i];
        if (!(gone && gone[i]) && (installed(k) || k.kind == k_foreign)) add_pack(x, a, i);
    }
    for (uint32_t i = 0; i != a.count; ++i) {
        const Pack& k = a.packs[i];
        of[i] = uint16_t(a.count);
        if (k.kind != k_archive || (gone && gone[i])) continue;
        uint32_t j = pack_named(x, a, k.id, by_source, [](const Pack& o) { return o.kind != k_foreign; });
        if (j == a.count && folders[i][0]) {
            const uint32_t tag = find(x, folders[i], [&](uint32_t t) {
                const uint32_t o = t >> 2;
                return (t & 3u) == 2 ? same(folders[o], folders[i]) : !(t & 3u) && same(a.packs[o].id, folders[i]);
            });
            if (tag != no_tag) j = tag >> 2;
        }
        of[i] = uint16_t(j);
        if (folders[i][0]) put(x, folders[i], 4 * i + 2);
    }
}
static inline bool runs(const Pack& k) { return k.kind == k_archive || k.runs_official; } // a .tfw: a TE sound pack
static inline void add(Plan& p, uint8_t op, uint32_t pack, uint8_t link = 0) {
    if (p.count == max_steps) return;
    p.steps[p.count].op = op;
    p.steps[p.count].pack = uint16_t(pack);
    p.steps[p.count].link = link;
    ++p.count;
}
// c: the saved inputs; x: the packs by name (index_packs).
static inline void plan(const Choice& c, const Index& x, const Actual& a, Plan& p, uint32_t firmware = 0,
                        bool retry_delete = false) {
    p.count = 0;
    // A cut after moving a package out of its library hides it from the new scan.
    // Its delete mark survives until collection has removed its unreferenced aliases.
    bool freed = retry_delete;
    for (uint32_t i = 0; i != a.count; ++i) { // deletes: a marked pack (a .tfw already imported: the menu's)
        const Pack& k = a.packs[i];
        if (k.kind != k_firmware && lists_of(c, k) & in_deleted) {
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
            const uint32_t turn = k.kind == k_foreign || k.kind == k_enabled ? 0u :
                                  k.kind == k_retained                       ? 1u :
                                  k.kind == k_archive                        ? 2u :
                                                                               3u;
            if (turn != pass) continue;
            const uint32_t in = lists_of(c, k);
            if (in & in_deleted) continue;
            if (k.kind == k_foreign) { // on until turned off; then taken over, and turned off as ours
                if (lists_of(c, k.id) & in_off) add(p, op_take, i), add(p, op_unlink, i);
                continue;
            }
            const bool want = c.list.saved ? (in & in_packs) != 0 : k.kind == k_enabled; // (none saved: as they are)
            if (k.kind == k_enabled && !want) add(p, op_unlink, i);
            if (k.kind == k_retained && want && runs(k)) add(p, op_link, i);
            if (k.kind == k_archive && want && !imported(x, a, k.id, &c)) add(p, op_import, i, 1);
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
// The pack lists as text, config.get's and config.set's: a `packs=` line (the packs turned on, the same for every base;
// none: no choice saved), then `deleted=` and `off=`, in either order, each at most once. A line lists names (name_ok),
// comma-separated, and ends in LF; a list may be empty. signs (config.set version 3): each name has + (put in the list)
// or - (taken out) before it; else the lists are whole (version 2), and a name is in one only once.
static const char* const list_keys[3] = {"packs", "deleted", "off"}; // (1 << i: its bit in names::Row)
// each(list, sign, name, bytes): every name, in order. False: not such a text, or each said so.
template<class Each> static inline bool each_input(const char* t, uint32_t n, bool signs, Each each) {
    uint32_t lines = 0;
    for (uint32_t at = 0; at < n;) {
        uint32_t end = at, i = 0;
        while (end < n && t[end] != '\n') ++end;
        if (end == n) return false;                            // a line without its LF
        uint32_t s = at;
        for (; i != 3; ++i) {
            const uint32_t k = xyf_core::text::length(list_keys[i]);
            s = at + k + 1;
            if (s <= end && t[at + k] == '=' && same(t + at, k, list_keys[i])) break;
        }
        if (i == 3 || lines >> i & 1u || (!i && lines)) return false; // packs= first, each line once
        lines |= 1u << i;
        for (const uint32_t first = s; s < end;) {
            uint32_t e = s;
            while (e < end && t[e] != ',') ++e;
            const char sign = signs ? t[s++] : '+';
            if ((sign != '+' && sign != '-') || !name_ok(t + s, e - s)) return false;
            for (uint32_t o = first; !signs && o < s;) {       // none twice
                uint32_t f = o;
                while (t[f] != ',') ++f;
                uint32_t k = 0;
                while (f - o == e - s && k != e - s && t[o + k] == t[s + k]) ++k;
                if (f - o == e - s && k == e - s) return false;
                o = f + 1;
            }
            if (!each(1u << i, sign == '+', t + s, e - s)) return false;
            s = e + 1;
            if (e != end && s == end) return false;            // a trailing comma
        }
        if (s < end || !each(1u << i, true, t, 0)) return false; // (the line itself: no name)
        at = end + 1;
    }
    return true;
}
static inline bool inputs_ok(const char* t, uint32_t n, bool signs = false) {
    return each_input(t, n, signs, [](uint32_t, bool, const char*, uint32_t) { return true; });
}
// The text (inputs_ok) saved in c: its changes (signs), or in place of what c had. False: no room for its names (nothing
// changed).
static inline bool take_inputs(Choice& c, const char* t, uint32_t n, bool signs) {
    uint32_t names = signs ? c.used : 0u;
    char own[name_bytes];
    for (uint32_t pass = 0; pass != 2; ++pass) { // counted, then taken
        each_input(t, n, signs, [&](uint32_t list, bool add, const char* name, uint32_t bytes) {
            if (!bytes) {
                if (pass && list == in_packs) c.list.saved = true;
                return true;
            }
            for (uint32_t i = 0; i != bytes; ++i) own[i] = name[i];
            own[bytes] = 0;
            if (pass) edit(c, own, add ? list : 0u, add ? 0u : list);
            else if (add && (!signs || row_of(c, own) == no_tag)) ++names;
            return true;
        });
        if (names > max_names) return false;
        if (!pass && !signs) clear(c);
    }
    return true;
}
// The lists' text (the whole lists): its bytes, and into out those from byte from on, at most room of them.
static inline uint32_t inputs_text(const Choice& c, char* out, uint32_t room, uint32_t from = 0) {
    uint32_t n = 0;
    auto byte = [&](char v) {
        if (n >= from && n - from < room) out[n - from] = v;
        ++n;
    };
    auto text = [&](const char* s) {
        while (*s) byte(*s++);
    };
    for (uint32_t i = 0; i != 3; ++i) {
        bool first = true;
        auto head = [&] {
            text(list_keys[i]);
            byte('=');
            first = false;
        };
        if (!i && c.list.saved) head();
        for (uint32_t r = 0, names = 0; r != c.list.count; ++r) {
            if (!(c.rows[r].lists >> i & 1u)) continue;
            if (first) head();
            if (names++) byte(',');
            text(c.rows[r].name);
        }
        if (!first) byte('\n');
    }
    return n;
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
