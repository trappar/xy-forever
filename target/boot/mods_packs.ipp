// Part of mods_save.ipp (in mods_io.cpp's anonymous namespace): the saved pack inputs. pack_view holds the
// record's pack lists as lines (packs=a,b, the same for every base, then deleted=a,b; a base's
// own packs:<base>= line of before is dropped); every config.json write (encode_config) carries them. A change (pack_save, or the boot plan's own: an import's .tfw name replaced by
// its folder, the delete marks cleared once the packs are deleted) sets pack_dirty: the record's next read keeps
// pack_view until a write with it is done. packs_pick writes a pack_save at a quiet moment (as pick_step a flip).
namespace xpk = xyf::packs;
static const uint32_t pack_view_bytes = 1024;
char pack_view[pack_view_bytes] XYF_DATA = {};
char pack_next[pack_view_bytes] XYF_DATA = {}; // pack_edit's rewrite (not on B's stack)
char pack_marks[pack_view_bytes] XYF_DATA = {}; // each_name's copy of the list
uint32_t pack_dirty XYF_DATA = 0; // pack_view differs from config.json
uint32_t ch_due XYF_DATA = 1, ch_units XYF_DATA = 0; // the changes list: compute it now; when it was
struct PackPick {
    uint32_t flips, written, since, stage, job; // flips: pack_save's count; written: the count the write running has
    uint32_t failed, failed_flips; // the writes of change failed_flips that failed in a row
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
char switches_view[xyf::open_xy::switches_bytes] XYF_DATA = {}; // desired.mod_switches as text (mods_io.hpp)
bool switches_known XYF_DATA = false; // the record was read (only this menu writes it: not read again)
void switches_capture(const json::ConfigRecord* saved) {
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
// The record's pack lists (saved: 0 without a record) into pack_view, unless a change is not written yet: packs=a,b
// when the record has the list, then deleted= and off= when they name any.
void pack_capture(const json::ConfigRecord* saved) {
    if (pack_dirty) return;
    xg::Out o = {pack_view, pack_view + pack_view_bytes - 1, true};
    const json_t* const lists[3] = {saved ? saved->packs : nullptr, saved ? saved->deleted : nullptr,
                                    saved ? saved->off : nullptr};
    const char* const keys[3] = {"packs=", "deleted=", "off="};
    for (uint32_t i = 0; i != 3; ++i) {
        if (!lists[i]) continue;
        xg::put(o, keys[i]);
        for (const json_t* p = lists[i]->u.c.child; p; p = p->sibling) {
            if (p != lists[i]->u.c.child) xg::put(o, ",");
            xg::put(o, p->u.value);
        }
        xg::put(o, "\n");
    }
    *o.at = 0;
    if (!o.ok) pack_view[0] = 0;
}
// The value of key (packs, deleted) in pack_view; n its bytes.
const char* pack_value(const char* key, uint32_t& n) {
    const char* v = xg::value(pack_view, xyf_core::text::length(pack_view), key, n);
    return v ? v : "";
}
// name(each name of key's list): of a copy, as name may edit pack_view; never one each_name inside another.
template<class F> void each_name(const char* key, F name) {
    uint32_t n = 0;
    const char* const names = pack_value(key, n);
    char* const list = pack_marks;
    for (uint32_t i = 0; i != n; ++i) list[i] = names[i];
    list[n] = 0;
    for (uint32_t at = 0; at < n;) {
        uint32_t e = at;
        while (e < n && list[e] != ',') ++e;
        list[e] = 0;
        if (list[at]) name(list + at);
        at = e + 1;
    }
}
const char* pack_deleted() {
    uint32_t n = 0;
    return pack_value("deleted", n);
}
// the packs without our records turned off (their folders), "a,b"; the plan takes them over, then turns them off.
const char* pack_off_list() {
    uint32_t n = 0;
    return pack_value("off", n);
}
// The packs turned on (n bytes), or null when none was ever saved (the enabled packs stay on).
const char* pack_on_list(uint32_t& n) { return xg::value(pack_view, xyf_core::text::length(pack_view), "packs", n); }
// pack_view rewritten: on and off, name removed from the packs line, then (on) added to it (and on removed from
// off=); mark, name added to deleted (the packs line kept, so the mark's undo, unmark_only, puts the pack back as
// it was; the plan skips a marked pack); unmark: name removed from every line (a deleted pack, at the plan's end);
// rename, every old name replaced by name; unmark_only: name removed from deleted alone; off_found (a pack
// without our records turned off): name removed from the packs line and added to off=; forget (a name that
// names no pack): name removed from the packs line and off=. False: it does not fit.
enum PackEdit : uint32_t { pe_on, pe_off, pe_mark, pe_unmark, pe_rename, pe_unmark_only, pe_off_found, pe_forget };
bool pack_edit(uint32_t edit, const char* name, const char* old = "") {
    char* const next = pack_next;
    const char key[] = "packs";
    xg::Out o = {next, next + pack_view_bytes - 1, true};
    bool had_marks = false, had_off = false;
    const uint32_t length = xyf_core::text::length(pack_view);
    const uint32_t key_n = xyf_core::text::length(key);
    uint32_t on_n = 0;
    if (edit == pe_on && !pack_on_list(on_n)) { // the first: its line before deleted=
        xg::put(o, key);
        xg::put(o, "=");
        xg::put(o, name);
        xg::put(o, "\n");
    }
    for (uint32_t at = 0; at < length;) {
        uint32_t end = at, eq = at;
        while (end < length && pack_view[end] != '\n') ++end;
        while (eq < end && pack_view[eq] != '=') ++eq;
        const bool marks = eq - at == 7 && xg::same_n(pack_view + at, "deleted", 7);
        const bool offs = eq - at == 3 && xg::same_n(pack_view + at, "off", 3);
        const bool mine = eq - at == key_n && xg::same_n(pack_view + at, key, key_n);
        had_marks = had_marks || marks;
        had_off = had_off || offs;
        // the line's head, then its names
        for (uint32_t i = at; i <= eq && i < end; ++i)
            if (o.at == o.end) o.ok = false;
            else *o.at++ = pack_view[i];
        bool first = true;
        for (uint32_t s = eq + 1; s < end;) {
            uint32_t e = s;
            while (e < end && pack_view[e] != ',') ++e;
            char item[xpk::name_bytes];
            uint32_t k = 0;
            for (; s + k < e && k + 1 < sizeof(item); ++k) item[k] = pack_view[s + k];
            item[k] = 0;
            s = e + 1;
            const char* keep = item;
            if (edit == pe_rename && xg::same(item, old)) keep = name;
            else if (xg::same(item, name)) {
                const bool drop = edit == pe_mark                    ? false :
                                  edit == pe_unmark                  ? true :
                                  edit == pe_unmark_only             ? marks :
                                  edit == pe_on || edit == pe_forget ? mine || offs :
                                                                       mine || edit == pe_rename;
                if (drop) continue;
            }
            if (!first) xg::put(o, ",");
            xg::put(o, keep);
            first = false;
        }
        if ((edit == pe_on && mine) || (edit == pe_mark && marks) || (edit == pe_off_found && offs)) {
            uint32_t n = 0;
            const char* v = xg::value(next, uint32_t(o.at - next), mine ? key : marks ? "deleted" : "off", n);
            if (!v || !xpk::listed(v, n, name)) {
                if (!first) xg::put(o, ",");
                xg::put(o, name);
            }
        }
        xg::put(o, "\n");
        at = end + 1;
    }
    if ((edit == pe_mark && !had_marks) || (edit == pe_off_found && !had_off)) {
        xg::put(o, edit == pe_mark ? "deleted=" : "off=");
        xg::put(o, name);
        xg::put(o, "\n");
    }
    if (!o.ok) return false;
    *o.at = 0;
    for (uint32_t i = 0; i <= uint32_t(o.at - next); ++i) pack_view[i] = next[i];
    pack_dirty = 1;
    return true;
}
// pack_view without its line key= (line: "key=", n its bytes; empty: only when that line lists nothing).
void pack_drop_line(const char* line, uint32_t n, bool empty) {
    char* const next = pack_next;
    xg::Out o = {next, next + pack_view_bytes - 1, true};
    const uint32_t length = xyf_core::text::length(pack_view);
    for (uint32_t at = 0; at < length;) {
        uint32_t end = at;
        while (end < length && pack_view[end] != '\n') ++end;
        if (!(end - at >= n && (!empty || end - at == n) && xg::same_n(pack_view + at, line, n)))
            for (uint32_t i = at; i <= end && i < length; ++i) *o.at++ = pack_view[i];
        at = end + 1;
    }
    *o.at = 0;
    for (uint32_t i = 0; i <= uint32_t(o.at - next); ++i) pack_view[i] = next[i];
    pack_dirty = 1;
}
// the boot plan's end: the packs turned off are ours now (taken over, then off as any pack): off= dropped.
void pack_clear_off() {
    uint32_t n = 0;
    if (xg::value(pack_view, xyf_core::text::length(pack_view), "off", n)) pack_drop_line("off=", 4, false);
}
// The boot plan's end: every marked name removed from every list, then the marks themselves.
void pack_clear_marks() {
    each_name("deleted", [](const char* name) { pack_edit(pe_unmark, name); });
    pack_drop_line("deleted=", 8, true); // empty now
}
