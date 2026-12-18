#ifndef XYF_CHANGES_HPP
#define XYF_CHANGES_HPP
#include <stdint.h>
#include "xyf_pack_plan.hpp"
// The changes list (#293, B6): what the next boot changes, one row per input that differs from what is applied, each
// with its new value. Every input counts, the base included (#188: a base change and the add-ons it turns off fit the
// same rows): the base, firmware deletes (k_base_delete), pack deletes, mods on or off, packs on or off, Mod memory, safe mode, in that order. The saved
// inputs are config.json (xyf_config.hpp), the Mods page's toggles and the pack inputs (xyf_pack_plan.hpp); what is
// applied is the record of the last finished boot plan (xyf_converge.hpp applied_path) and, for packs, the packs on
// the device (the boot plan's own steps: a step done is no longer a change, so a plan stopped part-way (#291) lists
// only what is left). setup: the saved setup differs from what boots in a way the rows cannot say (no applied record
// yet): one row, "other changes" "apply"; a firmware change is its own row then too (#413). Home's count, the marks on the Mods, Content and Settings rows and the undo of one row all
// read this list (xyf_mods_io changes()). Pure and header-only: static functions (an inline, weak function is a
// register call on Blackfin).
namespace xyf { namespace changes {
enum Kind : uint8_t { k_base = 1, k_delete, k_mod, k_pack, k_memory, k_safe, k_setup, k_base_delete };
static const uint32_t max_rows = 40, name_bytes = 32; // (a firmware row: name and version)
struct Row {
    uint8_t kind, on;  // on: the new value (a mod, a pack, safe mode: on; Mod memory: the 4 MiB layout)
    uint16_t ref;      // a mod: its package index (the Mods page); a pack or a delete: its index in the pack scan;
                       // a firmware delete: its catalog index
    char name[name_bytes];
};
struct List {
    uint32_t count, more;  // more: rows past max_rows (counted, not listed)
    Row rows[max_rows];
};
static inline void clear(List& l) { l.count = l.more = 0; }
static inline uint32_t total(const List& l) { return l.count + l.more; }
static inline void add(List& l, uint8_t kind, bool on, uint32_t ref, const char* name) {
    if (l.count == max_rows) {
        ++l.more;
        return;
    }
    Row& r = l.rows[l.count++];
    r.kind = kind;
    r.on = on ? 1 : 0;
    r.ref = uint16_t(ref);
    uint32_t n = 0;
    for (; name && name[n] && n + 1 < name_bytes; ++n) r.name[n] = name[n];
    r.name[n] = 0;
}
// The row of kind and ref (0: none). A mod's or a pack's row: its mark (the next boot changes it).
static inline const Row* find(const List& l, uint8_t kind, uint32_t ref) {
    for (uint32_t i = 0; i != l.count; ++i)
        if (l.rows[i].kind == kind && (kind == k_memory || kind == k_safe || l.rows[i].ref == ref)) return &l.rows[i];
    return 0;
}
// The row's title and its new value as the row shows them (a base row: "firmware", the new base's name).
static inline const char* title(const Row& r) {
    switch (r.kind) {
    case k_base: return "firmware";
    case k_memory: return "mod memory";
    case k_safe: return "safe mode";
    case k_setup: return "other changes"; // #413: what the rows cannot name ("saved setup" named a mechanism)
    default: return r.name;
    }
}
// What stays when the row is undone, after its title ("Acid Rain stays off."; the menu log's line); 0: not undone on
// the device (the saved setup: the next boot applies it).
static inline const char* keep(const Row& r) {
    switch (r.kind) {
    case k_base: return " goes back.";
    case k_delete:
    case k_base_delete: return " is kept.";
    case k_memory: return r.on ? " stays 2 MiB." : " stays 4 MiB.";
    case k_mod:
    case k_pack:
    case k_safe: return r.on ? " stays off." : " stays on.";
    default: return 0;
    }
}
static inline const char* value(const Row& r) {
    switch (r.kind) {
    case k_base: return r.name;
    case k_delete:
    case k_base_delete: return "delete";
    case k_memory: return r.on ? "4 MiB" : "2 MiB";
    case k_setup: return "apply";
    default: return r.on ? "on" : "off";
    }
}
// The pack rows of the boot plan's pack steps (xyf_pack_plan.hpp plan()): deletes (deletes true: a pack marked for
// deletion; a .tfw already imported is tidied, not a change) or on and off (false: a link or an import on, an unlink
// off). names[i]: pack i's name as the Content page shows it (0 or "": its id).
static inline void add_packs(List& l, const packs::Plan& p, const packs::Actual& a, const char* deleted,
                             uint32_t deleted_n, const char* const* names, bool deletes) {
    for (uint32_t s = 0; s != p.count; ++s) {
        const packs::Step& step = p.steps[s];
        if (step.op == packs::op_collect || step.op == packs::op_take) continue; // #424: its unlink is the row
        const packs::Pack& k = a.packs[step.pack];
        const char* name = names && names[step.pack] && names[step.pack][0] ? names[step.pack] : k.id;
        if (step.op == packs::op_delete) {
            if (deletes && packs::named(deleted, deleted_n, k)) add(l, k_delete, false, step.pack, name);
        } else if (!deletes) add(l, k_pack, step.op != packs::op_unlink, step.pack, name);
    }
}
}}
#endif
