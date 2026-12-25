// Part of mods_save.ipp (in mods_io.cpp's anonymous namespace): the changes list (changes.hpp).
namespace xch = xyf::changes;
xch::List changes_list XYF_DATA = {};
xpk::Plan ch_plan XYF_DATA = {};
char undo_line[64] XYF_DATA = {};
uint32_t planned_changes XYF_DATA = 0; // the rows before the mods': what a boot plan does
const char* change_titles[xch::max_rows] XYF_DATA = {}; // the menu's rows (menu_state)
const char* change_values[xch::max_rows] XYF_DATA = {};
const char* change_keeps[xch::max_rows] XYF_DATA = {};
// The Changes list and the boot plan use the same saved packs. The boot plan also passes the firmware
// deletions and resumes interrupted deletes. True if the record has marks or an off list to clear afterwards.
bool saved_pack_plan(const xpk::Actual& a, xpk::Plan& plan, uint32_t firmware = 0, bool resume = false) {
    plan.count = 0;
    if (a.overflow) return false;
    uint32_t on_n = 0, marks_n = 0;
    const char* on = pack_on_list(on_n);
    if (!on) { // nothing saved yet: the packs stay as they are
        xg::Out o = {pack_next, pack_next + pack_view_bytes - 1, true};
        for (uint32_t k = 0; k != a.count; ++k)
            if (a.packs[k].kind == xpk::k_enabled) {
                if (o.at != pack_next) xg::put(o, ",");
                xg::put(o, a.packs[k].id);
            }
        *o.at = 0;
        on = pack_next;
        on_n = o.ok ? uint32_t(o.at - pack_next) : 0u;
    }
    const char* marks = pack_value("deleted", marks_n);
    uint32_t off_n = 0;
    const char* off = pack_value("off", off_n);
    xpk::plan(on, on_n, marks, marks_n, a, plan, off, off_n, firmware, marks_n && resume);
    return marks_n || off_n;
}
// The base the last boot started (the Firmware page's "running"; the Changes row's undo picks it again): the
// library default when it is a base. 0: not known.
const char* last_startup() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && is_base(c->default_index) ? c->items[c->default_index].id : 0;
}
// The installed stock entry is retained for recovery. Deleting another selected
// startup without choosing a replacement leaves the OP-XY in the menu.
const char* base_kept(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (c && i < c->count && xg::same(c->items[i].id, adopt_id) && !(c->items[i].flags & xyf::catalog::flag_pending))
        return "OP-XY 1.2.1 is kept for recovery.";
    return !c || i >= c->count || !xyf::store::valid_id(c->items[i].id) ? "Can't be deleted." : 0;
}
// Library entry i is marked for deletion and the next boot deletes it.
bool base_doomed(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count && pack_marked(c->items[i].id) && !base_kept(i);
}
// Library entry i is an official OP-XY firmware: it loads no mods, so their changes wait for Open-XY's next start.
bool no_mods(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count && c->items[i].kind == xyf::store::kind_official;
}
// The plan the list counts: a base picked and not written yet (startup_next) as written. Against the record as read,
// the
// record's base alone differed, so undoing a firmware row (its base picked again) showed "other changes" until the
// write was read back, though the next boot changes nothing.
uint32_t pick_planned(const xc::Inputs& in, const xc::Actual& act, bool read, uint32_t ops) {
    if (!read || rec.state != xg::present || !startup_next[0] || xg::same(rec.base, startup_next)) return ops;
    xg::Record r; // field by field (a struct copy is a memcpy call on Blackfin): what the plan reads
    xg::clear(r, xg::present);
    copy(r.base, startup_next, sizeof(r.base));
    const xc::Actual picked = {&r, act.default_id, act.startup_installed, act.default_installed, 0};
    return xc::plan(in, picked).ops;
}
// The list, from the saved inputs against what boots now and the packs. ops: the plan of the saved inputs
// (converge.hpp; a firmware pick not written yet counted as written: pick_planned), what the other changes' row
// stands for.
void changes_compute(const char* base, uint32_t ops) {
    xch::List& l = changes_list;
    xch::clear(l);
    const char* const* names = 0;
    const xpk::Actual* a = usb_menu::content_packs(names);
    if (a) saved_pack_plan(*a, ch_plan);
    else ch_plan.count = 0;
    uint32_t marks_n = 0;
    const char* marks = pack_value("deleted", marks_n);
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t b = base ? index_of(base) : ~0u;
    const char* was = last_startup();
    const bool switched = was && base && !xg::same(was, base); // the firmware row, whether or not known
    if (!switched && ops) xch::add(l, xch::k_setup, true, 0, "");
    if (switched) {
        char name[xch::name_bytes]; // as home's firmware row ("Open-XY 0.0.8"; one added from a host: its name)
        if (c && b < c->count) xyf::menu::firmware_name(name, sizeof(name), c->items[b]);
        else {
            xg::Out o = {name, name + sizeof(name) - 1, true};
            xg::put(o, base);
            *o.at = 0;
        }
        xch::add(l, xch::k_startup, true, 0, name);
    }
    for (uint32_t i = 0; c && i != c->count;
         ++i) // the firmwares marked for deletion, as home's firmware row names them
        if (base_doomed(i)) {
            char name[xch::name_bytes];
            xch::add(l, xch::k_base_delete, false, i, xyf::menu::firmware_name(name, sizeof(name), c->items[i]));
        } else if (c->items[i].flags & xyf::catalog::flag_pending) {
            char name[xch::name_bytes];
            xch::add(l, xch::k_base_import, true, i, xyf::menu::firmware_name(name, sizeof(name), c->items[i]));
        }
    if (a) xch::add_packs(l, ch_plan, *a, marks, marks_n, names, true);
    if (a) xch::add_packs(l, ch_plan, *a, marks, marks_n, names, false);
    planned_changes = xch::total(l);
    const xyf::open_xy::Table* const mods = usb_menu::open_xy_mods();
    if (!mods || xyf::open_xy::fixed(*mods) || no_mods(b)) return;
    for (uint32_t i = 0; i != mods->files; ++i) {
        const xyf::open_xy::Row& r = mods->rows[mods->order[i]];
        if (xyf::open_xy::on(r) != xyf::open_xy::was(r))
            xch::add(l, xch::k_mod, xyf::open_xy::on(r), mods->order[i], r.name);
    }
}
// An undo's line: the row's title and what stays, as a sentence ("Acid Rain stays off.").
const char* undo_say(const xch::Row& r) {
    xg::Out o = {undo_line, undo_line + sizeof(undo_line) - 1, true};
    xg::put(o, xch::title(r));
    xg::put(o, xch::keep(r));
    *o.at = 0;
    if (undo_line[0] >= 'a' && undo_line[0] <= 'z') undo_line[0] = char(undo_line[0] - 32);
    return undo_line;
}
