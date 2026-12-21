// Part of xyf_mods_save.ipp (in xyf_mods_io.cpp's anonymous namespace): #293's changes list (xyf_changes.hpp).
namespace xch = xyf::changes;
xch::List changes_list XYF_DATA = {};
xpk::Plan ch_plan XYF_DATA = {};
char undo_line[64] XYF_DATA = {};
uint32_t ch_due XYF_DATA = 1, ch_units XYF_DATA = 0; // the list: compute it now; when it was
const char* change_titles[xch::max_rows] XYF_DATA = {}; // the menu's rows (menu_state)
const char* change_values[xch::max_rows] XYF_DATA = {};
const char* change_keeps[xch::max_rows] XYF_DATA = {};
// The pack steps the saved pack inputs plan against the packs on the device (as the boot plan's pack_scan_step, without
// its renames: a name saved by its .tfw still finds the pack it was imported to).
void saved_pack_plan(const xpk::Actual& a, xpk::Plan& plan) {
    plan.count = 0;
    if (a.overflow) return;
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
    xpk::plan(on, on_n, marks, marks_n, a, plan, off, off_n);
}
// The base the last boot started (#407: the Firmware page's "running"; the Changes row's undo picks it again): the
// library default when it is a base. 0: not known.
const char* base_applied() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && is_base(c->default_index) ? c->items[c->default_index].id : 0;
}
// Why library entry i can't be deleted (the Firmware page's m4: its delete mark; the boot plan deletes only the others),
// 0: it can. Every firmware the page lists is one XY Forever added; OP-XY 1.2.1 stays (uninstall needs it), and
// so do the firmware that runs now, the one the next boot starts and the default.
const char* base_kept(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || i >= c->count || (c->items[i].flags & xyf::catalog::flag_invalid_record)) return "Can't be deleted.";
    const char* id = c->items[i].id;
    const char* was = base_applied();
    const char* next = config_base();
    if (xg::same(id, adopt_id)) return "OP-XY 1.2.1 stays: uninstall needs it.";
    if (was && xg::same(id, was)) return "Running now: it can't be deleted.";
    if (next && xg::same(id, next)) return "Boots next: it can't be deleted.";
    if (i == c->default_index) return "The default: it can't be deleted.";
    return 0;
}
// Library entry i is marked for deletion and the next boot deletes it.
bool base_doomed(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count && pack_marked(c->items[i].id) && !base_kept(i);
}
// The plan the list counts: a base picked and not written yet (base_next) as written. Against the record as read, the
// record's base alone differed, so undoing a firmware row (its base picked again) showed "other changes" until the
// write was read back, though the next boot changes nothing.
uint32_t pick_planned(const xc::Inputs& in, const xc::Actual& act, bool read, uint32_t ops) {
    if (!read || rec.state != xg::present || !base_next[0] || xg::same(rec.base, base_next)) return ops;
    xg::Record r; // field by field (a struct copy is a memcpy call on Blackfin): what the plan reads
    xg::clear(r, xg::present);
    copy(r.base, base_next, sizeof(r.base));
    const xc::Actual picked = {&r, act.default_id, act.base_installed, act.default_installed, 0};
    return xc::plan(in, picked).ops;
}
// The list, from the saved inputs against what boots now and the packs. ops: the plan of the saved inputs
// (xyf_converge.hpp; a firmware pick not written yet counted as written: pick_planned), what the other changes' row
// stands for.
void changes_compute(const char* base, uint32_t ops) {
    xch::List& l = changes_list;
    xch::clear(l);
    const char* const* names = 0;
    const xpk::Actual* a = usb_service::content_packs(names);
    if (a) saved_pack_plan(*a, ch_plan);
    else ch_plan.count = 0;
    uint32_t marks_n = 0;
    const char* marks = pack_value("deleted", marks_n);
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t b = base ? index_of(base) : ~0u;
    const char* was = base_applied();
    const bool switched = was && base && !xg::same(was, base); // #413: the firmware row, whether or not known
    if (!switched && ops) xch::add(l, xch::k_setup, true, 0, "");
    if (switched) {
        char name[xch::name_bytes]; // as home's firmware row ("Open-XY 0.0.8")
        xg::Out o = {name, name + sizeof(name) - 1, true};
        if (c && b < c->count) {
            xg::put(o, c->items[b].name);
            if (c->items[b].version[0]) xg::put(o, " "), xg::put(o, c->items[b].version);
        } else xg::put(o, base);
        *o.at = 0;
        xch::add(l, xch::k_base, true, 0, name);
    }
    for (uint32_t i = 0; c && i != c->count;
         ++i) // the firmwares marked for deletion, as home's firmware row names them
        if (base_doomed(i)) {
            char name[xch::name_bytes];
            xg::Out o = {name, name + sizeof(name) - 1, true};
            xg::put(o, c->items[i].name);
            if (c->items[i].version[0]) xg::put(o, " "), xg::put(o, c->items[i].version);
            *o.at = 0;
            xch::add(l, xch::k_base_delete, false, i, name);
        }
    if (a) xch::add_packs(l, ch_plan, *a, marks, marks_n, names, true);
    if (a) xch::add_packs(l, ch_plan, *a, marks, marks_n, names, false);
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
