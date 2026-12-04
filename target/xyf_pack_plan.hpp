#ifndef XYF_PACK_PLAN_HPP
#define XYF_PACK_PLAN_HPP
#include <stdint.h>
// Content packs at boot (#290). Turning a pack on or off, or deleting it, only saves an input (config.json, desired
// packs per base and the delete marks: xyf_config.hpp's text view, `packs:<base>=` and `deleted=`); the boot plan
// does the work, one step at a time, as the mods' converge does (xyf_converge.hpp). plan() compares the inputs with
// the packs on the device and returns only the steps still needed, always in this order: deletes, then freeing space
// (the blob collector) when anything was deleted, then unlinks, links and imports. Running the plan and planning
// again returns nothing (tests/native/pack_plan_test.cpp). usb_service_pack_plan.ipp runs the steps.
//
// A pack on the device is one of: an archive (a `.tfw` in xy-forever/inbox/: its file name is its id until it is
// imported), retained (xy-forever/packs/<id>/ with its records in xy-forever/pack-records/<id>/), enabled
// (content/dlc/<id>/ with its records). An imported pack's record names the `.tfw` it came from (source=), so an input
// that names the `.tfw` still finds the pack after its import. An official firmware `.tfw` in the inbox (header byte
// 0x44 = 1; content packs have 6) is never a pack: it is left for the firmware list (#188). Packs in content/dlc/
// without our records (installed by teenage engineering's own updater) are not ours: the plan never touches them.
// Compatibility (keeps #188 possible): every record says the bases the pack runs on (runs_on=official: every official
// firmware, as teenage engineering's sound packs). Unknown means unavailable: such a pack is never linked.
// Pure and header-only: static functions (an inline, weak function is a register call on Blackfin).
namespace xyf { namespace packs {
static const uint32_t max_packs = 24, name_bytes = 64, max_steps = 2 * max_packs + 1, label_bytes = 32;
enum Kind : uint8_t { k_none = 0, k_archive, k_retained, k_enabled, k_firmware };
struct Pack {
    uint8_t kind, runs_official;        // runs_official: its record says runs_on=official
    char id[name_bytes];                // its folder (retained, enabled) or its .tfw file name (archive, firmware)
    char source[name_bytes];            // the .tfw it was imported from (its record's source=); "": not known
};
struct Actual {
    uint32_t count, overflow;           // overflow: more packs than max_packs (the plan refuses then)
    Pack packs[max_packs];
};
enum Op : uint8_t { op_delete = 1, op_collect, op_unlink, op_link, op_import };
struct Step {
    uint8_t op, link, pack;             // pack: its index in Actual (op_collect: none); link: an import then links it
};
struct Plan {
    uint32_t count;
    Step steps[max_steps];
};
static inline bool same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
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
// The .tfw an archive is, already imported: a retained or enabled pack whose source is its name.
static inline bool imported(const Actual& a, const char* tfw) {
    for (uint32_t i = 0; i != a.count; ++i)
        if ((a.packs[i].kind == k_retained || a.packs[i].kind == k_enabled) && same(a.packs[i].source, tfw))
            return true;
    return false;
}
static inline void add(Plan& p, uint8_t op, uint32_t pack, uint8_t link = 0) {
    if (p.count == max_steps) return;
    p.steps[p.count].op = op;
    p.steps[p.count].pack = uint8_t(pack);
    p.steps[p.count].link = link;
    ++p.count;
}
// on, on_n: the base's packs turned on; deleted, deleted_n: the delete marks; official: the base is an official
// firmware (the packs that run on every official firmware may be linked).
static inline void plan(const char* on, uint32_t on_n, const char* deleted, uint32_t deleted_n, bool official,
                        const Actual& a, Plan& p) {
    p.count = 0;
    bool freed = false;
    for (uint32_t i = 0; i != a.count; ++i) { // deletes: a marked pack, a .tfw already imported
        const Pack& k = a.packs[i];
        if (k.kind == k_firmware) continue;
        if (named(deleted, deleted_n, k) || (k.kind == k_archive && imported(a, k.id))) {
            add(p, op_delete, i);
            freed = freed || k.kind != k_archive;
        }
    }
    if (freed) add(p, op_collect, 0);
    for (uint32_t pass = 0; pass != 3; ++pass)
        for (uint32_t i = 0; i != a.count; ++i) {
            const Pack& k = a.packs[i];
            if (k.kind == k_firmware || named(deleted, deleted_n, k)) continue;
            const bool want = named(on, on_n, k);
            if (pass == 0 && k.kind == k_enabled && !want) add(p, op_unlink, i);
            if (pass == 1 && k.kind == k_retained && want && official && k.runs_official) add(p, op_link, i);
            if (pass == 2 && k.kind == k_archive && want && !imported(a, k.id))
                add(p, op_import, i, official ? 1 : 0); // a TE sound pack runs on every official firmware
        }
}
// The step's label as the progress screen shows it ("Importing snaps"), at most label_bytes - 1 bytes.
static inline void label(const Step& s, const Actual& a, char* out) {
    const char* verb = s.op == op_delete  ? (a.packs[s.pack].kind == k_archive ? "Removing " : "Deleting ") :
                       s.op == op_collect ? "Freeing space" :
                       s.op == op_unlink  ? "Turning off " :
                       s.op == op_link    ? "Turning on " :
                                            "Importing ";
    uint32_t n = 0;
    while (*verb && n + 1 < label_bytes) out[n++] = *verb++;
    const char* name = s.op == op_collect ? "" : a.packs[s.pack].id;
    while (*name && n + 1 < label_bytes) out[n++] = *name++;
    out[n] = 0;
}
// A pack name as a save takes it (its folder, or its .tfw in the inbox): 1..63 printable ASCII bytes, none of / \ : , "
// and not ending in '.' or ' ' (as usb_service's pack names, xyf_mods_io pack_save).
static inline bool name_ok(const char* s, uint32_t n) {
    if (!n || n >= name_bytes || s[n - 1] == '.' || s[n - 1] == ' ') return false;
    for (uint32_t i = 0; i != n; ++i)
        if (s[i] < 0x20 || s[i] > 0x7e || s[i] == '/' || s[i] == '\\' || s[i] == ':' || s[i] == ',' || s[i] == '"')
            return false;
    return true;
}
// The saved pack inputs as config.set version 2 sends them (n bytes, the record's text view lines): `packs:<base>=`
// lines, each base once (1..31 bytes of a-z 0-9 _ -, a library id), then at most one `deleted=` line; each line ends
// in LF and lists names (name_ok) comma-separated, none twice; a list may be empty.
static inline bool inputs_ok(const char* t, uint32_t n) {
    bool marks = false;
    for (uint32_t at = 0; at < n;) {
        uint32_t end = at;
        while (end < n && t[end] != '\n') ++end;
        if (end == n || marks) return false;                   // a line without its LF; a line after deleted=
        uint32_t eq = at;
        while (eq < end && t[eq] != '=') ++eq;
        if (eq == end) return false;
        if (eq - at == 7 && t[at] == 'd' && t[at + 1] == 'e' && t[at + 2] == 'l' && t[at + 3] == 'e' &&
            t[at + 4] == 't' && t[at + 5] == 'e' && t[at + 6] == 'd')
            marks = true;
        else {
            const uint32_t b = at + 6;
            if (eq - at < 7 || eq - b > 31 || t[at] != 'p' || t[at + 1] != 'a' || t[at + 2] != 'c' ||
                t[at + 3] != 'k' || t[at + 4] != 's' || t[at + 5] != ':')
                return false;
            for (uint32_t i = b; i != eq; ++i)
                if (!((t[i] >= 'a' && t[i] <= 'z') || (t[i] >= '0' && t[i] <= '9') || t[i] == '_' || t[i] == '-'))
                    return false;
            for (uint32_t prev = 0; prev < at;) {                  // each base once
                uint32_t e = prev, q = prev;
                while (t[e] != '\n') ++e;
                while (t[q] != '=') ++q;
                uint32_t k = 0;
                while (q - prev == eq - at && k != eq - at && t[prev + k] == t[at + k]) ++k;
                if (q - prev == eq - at && k == eq - at) return false;
                prev = e + 1;
            }
        }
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
}}
#endif
