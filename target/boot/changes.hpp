#ifndef XYF_CHANGES_HPP
#define XYF_CHANGES_HPP
#include <stdint.h>
#include "content/pack_plan.hpp"
// The changes list: what the next boot changes, one row per input that differs from what is applied, each
// with its new value. Every input counts, the base included (a base change and the add-ons it turns off fit the
// same rows): the base, firmware deletes (k_base_delete), pack deletes, packs on or off, Open-XY's mods on, off or deleted, in that
// order. The saved
// inputs are config.json (config.hpp), the pack inputs (pack_plan.hpp) and the mods' switches; what is applied is the
// firmware the default boots, Open-XY's settings.json for its mods (listed only while an Open-XY that loads them starts
// next: the plan leaves them until then) and, for packs, the packs on the device (the boot plan's own steps: a step done is no longer a change,
// so a plan stopped part-way lists only what is left). setup: the saved setup differs from what boots in a way
// the rows cannot say: one row, "other changes" "apply"; a firmware change is its own row then too. Home's
// count, the marks on the Firmware and Content rows and the undo of one row all read this list (mods_io
// changes()). Pure and header-only: static functions (an inline, weak function is a
// register call on Blackfin).
namespace xyf { namespace changes {
enum Kind : uint8_t { k_startup = 1, k_delete, k_pack, k_setup, k_base_delete, k_base_import, k_mod, k_mod_delete };
static const uint32_t max_rows = 40, name_bytes = 32; // (a firmware row: name and version)
struct Row {
    uint8_t kind, on;  // on: the new value (a pack: on)
    // ref: a mod's row (open_xy::Table); a pack or a delete: its index in the pack scan; a firmware delete: its catalog
    // index
    uint16_t ref;
    char name[name_bytes];
};
struct List {
    uint32_t count, more; // more: rows past max_rows (counted, not listed)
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
// The list as one word (FNV-1a): whether it changed.
static inline uint32_t sum(const List& l) {
    uint32_t h = 2166136261u ^ l.more;
    for (uint32_t i = 0; i != l.count; ++i) {
        const Row& r = l.rows[i];
        h = (h ^ (uint32_t(r.kind) << 24 | uint32_t(r.on) << 16 | r.ref)) * 16777619u;
        for (uint32_t k = 0; r.name[k]; ++k) h = (h ^ uint8_t(r.name[k])) * 16777619u;
    }
    return (h ^ l.count) * 16777619u;
}
// The row of kind and ref (0: none). A pack's row: its mark (the next boot changes it).
static inline const Row* find(const List& l, uint8_t kind, uint32_t ref) {
    for (uint32_t i = 0; i != l.count; ++i)
        if (l.rows[i].kind == kind && l.rows[i].ref == ref) return &l.rows[i];
    return 0;
}
// The row at in l, kept while l is made anew (its kind 0: none), and where the same change is then (~0: gone): by kind and
// name, for a pack's index changes with each reading (of two with one name, the one with its ref).
static inline void hold(Row& out, const List& l, uint32_t at) {
    out.kind = 0;
    if (at >= l.count) return;
    const Row& r = l.rows[at];
    out.kind = r.kind;
    out.ref = r.ref;
    for (uint32_t k = 0; k != name_bytes; ++k) out.name[k] = r.name[k];
}
static inline uint32_t where(const List& l, const Row& was) {
    uint32_t to = ~0u;
    for (uint32_t i = 0; was.kind && i != l.count; ++i) {
        const Row& r = l.rows[i];
        if (r.kind != was.kind) continue;
        uint32_t k = 0;
        while (was.name[k] && r.name[k] == was.name[k]) ++k;
        if (r.name[k] != was.name[k] && r.kind != k_startup) continue;
        if (r.ref == was.ref) return i;
        if (to == ~0u) to = i;
    }
    return to;
}
// The row's title and its new value as the row shows them (a base row: "firmware", the new base's name).
static inline const char* title(const Row& r) {
    switch (r.kind) {
    case k_startup: return "firmware";
    case k_setup: return "other changes"; // what the rows cannot name ("saved setup" named a mechanism)
    default: return r.name;
    }
}
// What stays when the row is undone, after its title ("Acid Rain stays off."; the menu log's line); 0: not undone on
// the device (the saved setup: the next boot applies it).
static inline const char* keep(const Row& r) {
    switch (r.kind) {
    case k_startup: return " goes back.";
    case k_delete:
    case k_mod_delete:
    case k_base_delete: return " is kept.";
    case k_mod:
    case k_pack: return r.on ? " stays off." : " stays on.";
    default: return 0;
    }
}
static inline const char* value(const Row& r) {
    switch (r.kind) {
    case k_startup: return r.name;
    case k_delete:
    case k_mod_delete:
    case k_base_delete: return "delete";
    case k_setup: return "apply";
    case k_base_import: return "install";
    default: return r.on ? "on" : "off";
    }
}
// The pack rows of the boot plan's pack steps (pack_plan.hpp plan()): deletes (deletes true: a pack marked for
// deletion; a .tfw already imported is tidied, not a change) or on and off (false: a link or an import on, an unlink
// off). names[i]: pack i's name as the Sound packs page shows it (0 or "": its id).
static inline void add_packs(List& l, const packs::Plan& p, const packs::Actual& a, const char* deleted,
                             uint32_t deleted_n, const char* const* names, bool deletes) {
    for (uint32_t s = 0; s != p.count; ++s) {
        const packs::Step& step = p.steps[s];
        if (step.op == packs::op_collect || step.op == packs::op_take) continue; // its unlink is the row
        const packs::Pack& k = a.packs[step.pack];
        const char* name = names && names[step.pack] && names[step.pack][0] ? names[step.pack] : k.id;
        if (step.op == packs::op_delete) {
            if (deletes && packs::named(deleted, deleted_n, k)) add(l, k_delete, false, step.pack, name);
        } else if (!deletes) add(l, k_pack, step.op != packs::op_unlink, step.pack, name);
    }
}
}}
#endif
