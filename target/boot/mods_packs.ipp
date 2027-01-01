// Part of mods_save.ipp (in mods_io.cpp's anonymous namespace): the saved pack inputs. buffers().choice holds the
// record's pack lists (pack_plan.hpp Choice); every config.json write (encode_config) carries them. A change (pack_save,
// or the boot plan's own: an import's .tfw name replaced by its folder, the delete marks cleared once the packs are
// deleted) sets pack_dirty: the record's next read keeps choice until a write with it is done. packs_pick writes a
// pack_save at a quiet moment (as pick_step a flip).
namespace xpk = xyf::packs;
uint32_t pack_dirty XYF_DATA = 0; // choice differs from config.json
uint32_t ch_due XYF_DATA = 1, ch_units XYF_DATA = 0; // the changes list: compute it now; when it was
struct PackPick {
    uint32_t flips, written, since, stage, job; // flips: pack_save's count; written: the count the write running has
    uint32_t failed, failed_flips; // the writes of change failed_flips that failed in a row
    uint32_t mods_lost; // flips + 1 when the mods' own write (usb_menu mods_writing) failed: until the next change
};
PackPick ppick XYF_DATA = {};
// A write that failed is tried again at the next quiet moment, pack_tries writes in all; then the change stays unsaved,
// reported failed (config.get saving 2), until the next change or a boot's plan (packs_pick now) writes it.
static const uint32_t pack_tries = 3;
// packs_pick's 2: the write failed; the change is unsaved again, tried again a quiet moment from now.
uint32_t pack_write_failed() {
    if (ppick.failed_flips != ppick.flips) ppick.failed = 0;
    ppick.failed_flips = ppick.flips;
    ++ppick.failed;
    ppick.written = ppick.flips - 1u;
    ppick.since = cycles_div1024();
    return 2;
}
// The saved lists changed: written a quiet moment from now, home's changes computed at once.
void pack_changed() {
    ++ppick.flips;
    ppick.since = cycles_div1024();
    ch_due = 1;
}
bool pack_gave_up() { return ppick.stage != 1 && ppick.failed_flips == ppick.flips && ppick.failed >= pack_tries; }
char startup_next[32] XYF_DATA = {}; // the base picked in the menu, written with the next pack write, read back
bool switches_known XYF_DATA = false; // the record was read (only this menu writes it: not read again)
void switches_capture(const json::ConfigRecord* saved) {
    auto& switches_view = buffers().switches_view;
    if (switches_known) return;
    switches_known = true;
    xg::Out o = {switches_view, switches_view + sizeof(switches_view) - 1, true};
    for (const json_t* p = saved && saved->mod_switches ? saved->mod_switches->u.c.child : 0; p; p = p->sibling) {
        if (p->type != JSON_TEXT) continue;
        if (o.at != switches_view) xg::put(o, ",");
        xg::put(o, p->u.value);
    }
    *o.at = 0;
}
// The record's pack lists (saved: 0 without a record) into choice, unless a change is not written yet.
void pack_capture(const json::ConfigRecord* saved) {
    xpk::Choice& c = buffers().choice;
    if (pack_dirty) return;
    xpk::clear(c);
    if (!saved) return;
    c.list.saved = saved->packs != nullptr;
    const json_t* const lists[3] = {saved->packs, saved->deleted, saved->off};
    for (uint32_t i = 0; i != 3; ++i)
        for (const json_t* p = lists[i] ? lists[i]->u.c.child : 0; p; p = p->sibling)
            xpk::edit(c, p->u.value, 1u << i, 0);
}
// name(each name in list, an xpk::in_ bit); name may take names out of lists, never put one in.
template<class F> void each_name(uint32_t list, F name) {
    const xpk::Choice& c = buffers().choice;
    for (uint32_t i = 0; i != c.list.count; ++i)
        if (c.rows[i].lists & list) name(c.rows[i].name);
}
uint32_t pack_lists(const char* name) { return xpk::lists_of(buffers().choice, name); }
bool pack_any(uint32_t lists) { return xpk::any(buffers().choice, lists); }
// A name's lists changed: on and off, name put in the packs turned on, or taken out (on: out of off too); mark, put
// among the deleted (the packs turned on kept, so the mark's undo, unmark_only, puts the pack back as it was; the plan
// skips a marked pack); off_found (a pack without our records turned off): out of the packs turned on, into off; forget
// (a name that names no pack): out of both. False: it does not fit.
enum PackEdit : uint32_t { pe_on, pe_off, pe_mark, pe_unmark_only, pe_off_found, pe_forget };
bool pack_edit(PackEdit edit, const char* name) {
    static const uint8_t add[] = {xpk::in_packs, 0, xpk::in_deleted, 0, xpk::in_off, 0};
    static const uint8_t drop[] = {xpk::in_off,     xpk::in_packs, 0,
                                   xpk::in_deleted, xpk::in_packs, xpk::in_packs | xpk::in_off};
    xpk::Choice& c = buffers().choice;
    if (!xpk::edit(c, name, add[edit], drop[edit])) return false;
    if (edit == pe_on) c.list.saved = true;
    pack_dirty = 1;
    return true;
}
// name has old's lists from now on (its own before go), old none.
void pack_rename(const char* name, const char* old) {
    xpk::Choice& c = buffers().choice;
    const uint32_t all = xpk::in_packs | xpk::in_deleted | xpk::in_off, lists = xpk::lists_of(c, old);
    xpk::edit(c, old, 0, all);
    xpk::edit(c, name, lists, all & ~lists);
    pack_dirty = 1;
}
// the boot plan's end: the packs turned off are ours now (taken over, then off as any pack): out of off; every marked
// name is gone: out of every list.
void pack_clear(uint32_t list) {
    xpk::Choice& c = buffers().choice;
    each_name(list, [&c, list](const char* name) {
        xpk::edit(c, name, 0,
                  list == xpk::in_off ? uint32_t(xpk::in_off) : xpk::in_packs | xpk::in_deleted | xpk::in_off);
        pack_dirty = 1;
    });
}
