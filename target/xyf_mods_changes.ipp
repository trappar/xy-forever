// Part of xyf_mods_save.ipp (in xyf_mods_io.cpp's anonymous namespace): #293's changes list (xyf_changes.hpp) and the
// record it compares against. The applied record (xyf_converge.hpp applied_path) is the saved record as the last
// finished boot plan applied it (config.json's schema, its packs left out; kept here as its text view): written before
// the fingerprint, when it differs (mark_step); safe mode
// applies only its safe=1 (the mods and Mod memory as they were wait for Restore Open-XY). With none on
// the device (an install from before #293) the record read first this boot stands in for it (provisional), kept and
// written once the plan of the saved inputs is empty; else what differs is not known (unknown: one "apply" row).
namespace xch = xyf::changes;
enum AppliedState : uint32_t { ap_unread = 0, ap_present, ap_provisional, ap_unknown };
struct Applied {
    uint32_t state, bytes, write, job; // write: 1 a provisional record to write; 2 its job runs (job)
};
Applied ap XYF_DATA = {};
char applied_text[xg::max_text] XYF_DATA = {};
xg::Record applied_rec XYF_DATA = {};
xch::List changes_list XYF_DATA = {};
xpk::Plan ch_plan XYF_DATA = {};
char undo_line[64] XYF_DATA = {};
uint32_t ch_due XYF_DATA = 1, ch_units XYF_DATA = 0; // the list: compute it now; when it was
const char* change_titles[xch::max_rows] XYF_DATA = {}; // the menu's rows (menu_state)
const char* change_values[xch::max_rows] XYF_DATA = {};
const char* change_keeps[xch::max_rows] XYF_DATA = {};
void applied_take(const char* text, uint32_t n, uint32_t state) {
    if (text != applied_text)
        for (uint32_t i = 0; i != n; ++i) applied_text[i] = text[i];
    ap.bytes = n;
    ap.state = state;
    if (n) xg::parse(applied_text, n, applied_rec);
    else xg::clear(applied_rec, xg::none);
}
// After the record's read (bytes of its text view in io.buffer): the applied record, once per boot. Unreadable as a
// configuration record: none (the record read stands in for it).
void applied_read(uint32_t bytes) {
    if (ap.state != ap_unread) return;
    uint32_t got = 0;
    auto& work = *static_cast<MetadataWork*>(usb_service::mods_metadata_work());
    uint32_t code =
        fc::read_file(xc::applied_path, 0, false, work.raw, sizeof(work.raw), got, usb_service::page_mount());
    if (code == xyf::usbp::s_not_found)
        code = fc::read_file(xc::applied_old, 0, false, work.raw, sizeof(work.raw), got, usb_service::page_mount());
    if (code == xyf::usbp::s_busy || code == xyf::usbp::s_link) return; // the next read
    const json::Document doc =
        json::parse(reinterpret_cast<const char*>(work.raw), got, work.parse.json, json::config_schema);
    uint32_t n = 0;
    if (code == s_ok && json::config_text(doc, applied_text, sizeof(applied_text), n) == json::ok)
        applied_take(applied_text, n, ap_present);
    else applied_take(reinterpret_cast<const char*>(io.buffer), bytes, ap_provisional);
}
// The applied record's text view as a configuration record (json::config_document; its packs left out) into the Mods
// metadata work, then its write (usb_service::applied_store). Not a record: refused.
uint32_t applied_store(const char* view, uint32_t n) {
    xg::Record r;
    xg::parse(view, n, r);
    auto& work = *static_cast<MetadataWork*>(usb_service::mods_metadata_work());
    uint32_t len = 0;
    const char* list = xg::value(view, n, "mods", len);
    if (len >= sizeof(work.text)) len = 0;
    for (uint32_t i = 0; i != len; ++i) work.text[i] = list[i];
    work.text[len] = 0;
    json::ConfigBuild build;
    const bool built = config_build(r, build);
    const json::Config fields = {r.base,
                                 r.profile,
                                 r.generation,
                                 r.expanded != 0,
                                 r.unverified != 0,
                                 r.safe != 0,
                                 work.text,
                                 built ? &build : nullptr,
                                 nullptr,
                                 nullptr,
                                 nullptr};
    char* const raw = reinterpret_cast<char*>(work.raw);
    uint32_t bytes = 0;
    if (r.state != xg::present || json::config_document(fields, raw, sizeof(work.raw), bytes) != json::ok)
        return xyf::usbp::s_refused;
    return usb_service::applied_store(raw, bytes);
}
// mark_step: the record as applied, before the fingerprint. 0: the same (or unreadable: nothing written); 1: its write
// started (sv.job); 2: busy (again).
uint32_t applied_note() {
    if (!xyf::mods_on()) return 0; // #393: mods off applies none of the record's mods: the applied record stays
    uint32_t bytes = 0;
    const uint32_t code = read_record(false, bytes);
    if (code == xyf::usbp::s_busy) return 2;
    if (code != s_ok) return 0;
    const char* view = reinterpret_cast<const char*>(io.buffer);
    xg::Record now;
    xg::parse(view, bytes, now);
    if (now.state == xg::present && now.safe && ap.state == ap_present && applied_rec.state == xg::present &&
        applied_rec.slot[0]) { // B10: safe mode applies the base alone; the mods (and Mod memory) wait for Restore
        if (applied_rec.safe) return 0;
        uint32_t n = 0;
        for (uint32_t at = 0; at < ap.bytes;) { // the record as it was, its safe= line replaced
            uint32_t end = at;
            while (end < ap.bytes && applied_text[end] != '\n') ++end;
            const bool safe = end - at >= 5 && xg::same_n(applied_text + at, "safe=", 5);
            for (uint32_t i = at; !safe && i <= end && i < ap.bytes; ++i) applied_text[n++] = applied_text[i];
            at = end + 1;
        }
        if (n && applied_text[n - 1] != '\n' && n < sizeof(applied_text)) applied_text[n++] = '\n';
        for (const char* t = "safe=1\n"; *t && n < sizeof(applied_text); ++t) applied_text[n++] = *t;
        applied_take(applied_text, n, ap_present);
        ap.write = 0;
        if (applied_store(applied_text, n) != s_ok) return 0;
        usb_service::JobView v;
        usb_service::job_view(v);
        sv.job = v.id;
        return 1;
    }
    bool same = ap.state == ap_present && bytes == ap.bytes;
    for (uint32_t i = 0; same && i != bytes; ++i) same = view[i] == applied_text[i];
    if (same) return 0;
    applied_take(view, bytes, ap_present);
    ap.write = 0;
    if (!bytes || applied_store(applied_text, bytes) != s_ok) return 0;
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    return 1;
}
// A provisional record kept (menu_state: the plan of the saved inputs is empty) is written at a quiet moment.
void applied_pump() {
    if (ap.write == 2) {
        usb_service::JobView v;
        usb_service::job_view(v);
        if (!(v.state == 1 && v.id == ap.job)) ap.write = 0;
        return;
    }
    if (ap.write != 1 || sv.stage != sv_idle || pick.stage || pick.flipped || usb_service::page_claim() ||
        usb_service::page_serving() != s_ok)
        return;
    if (applied_store(applied_text, ap.bytes) != s_ok) return;
    usb_service::JobView v;
    usb_service::job_view(v);
    ap.job = v.id;
    ap.write = 2;
}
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
// applied record's with mods on. With mods off (#393) that record is kept for later and can name an older base.
// Use the library default when it is a base, else the record read first this boot. 0: not known.
const char* base_applied() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (xyf::mods_on() && ap.state == ap_present && applied_rec.state == xg::present && applied_rec.base[0])
        return applied_rec.base;
    if (c && is_base(c->default_index)) return c->items[c->default_index].id;
    return ap.bytes && applied_rec.state == xg::present && applied_rec.base[0] ? applied_rec.base : 0;
}
// Why library entry i can't be deleted (the Firmware page's m4: its delete mark; the boot plan deletes only the others),
// 0: it can. Every firmware the page lists is one XY Forever added; OP-XY 1.2.1 stays (uninstall and mods need it), and
// so do the firmware that runs now, the one the next boot starts and the default.
const char* base_kept(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || i >= c->count || (c->items[i].flags & (xyf::catalog::flag_mod_set | xyf::catalog::flag_invalid_record)))
        return "Can't be deleted.";
    const char* id = c->items[i].id;
    const char* was = base_applied();
    const char* next = config_base();
    if (xg::same(id, adopt_id)) return "OP-XY 1.2.1 stays: uninstall and mods need it.";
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
    copy(r.built, rec.built, sizeof(r.built));
    copy(r.slot, rec.slot, sizeof(r.slot));
    copy(r.stamp, rec.stamp, sizeof(r.stamp));
    r.count = rec.count;
    r.expanded = rec.expanded;
    r.safe = rec.safe;
    const xc::Actual picked = {
        &r, act.stamp, act.default_id, act.base_installed, act.slot_installed, act.default_installed};
    return xc::plan(in, picked).ops;
}
// Safe mode as saved (a config.set's not written yet included).
bool safe_saved() { return pick.safe ? pick.safe == 2 : rec.state == xg::present && rec.safe; }
// The list, from the saved inputs (the page's toggles: a flip shows at once) against the applied record and the packs.
// ops, unsaved: the plan of the saved inputs (xyf_converge.hpp) and a flip not written yet (the unknown case's row).
void changes_compute(const char* base, uint32_t ops, bool unsaved) {
    xch::List& l = changes_list;
    xch::clear(l);
    const m::Page& p = the_page;
    const bool listed = io.step == s_done && p.view == m::View::list;
    const char* const* names = 0;
    const xpk::Actual* a = usb_service::content_packs(names);
    if (a) saved_pack_plan(*a, ch_plan);
    else ch_plan.count = 0;
    uint32_t marks_n = 0;
    const char* marks = pack_value("deleted", marks_n);
    const bool known = ap.state == ap_present;
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t b = base ? index_of(base) : ~0u;
    const char* was = base_applied();
    const bool switched = was && base && !xg::same(was, base); // #413: the firmware row, whether or not known
    if (!known && !switched && (ops || unsaved)) xch::add(l, xch::k_setup, true, 0, "");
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
    const bool mods = xyf::mods_on(); // #393: off, no mod, Mod memory or safe mode rows
    for (uint32_t i = 0; mods && known && listed && i != p.shown; ++i) {
        const m::Package& k = p.packages[p.sorted[i]];
        const bool on = (k.flags & m::flag_on) != 0;
        const bool was =
            ap.bytes && applied_rec.state == xg::present &&
            xg::listed(applied_text, ap.bytes, k.kind == m::kind_extension ? "ext-" : "", m::text_at(p, k.id));
        if (on != was) xch::add(l, xch::k_mod, on, p.sorted[i], m::text_at(p, k.name));
    }
    if (a) xch::add_packs(l, ch_plan, *a, marks, marks_n, names, false);
    if (!known || !mods) return;
    const bool was_expanded = applied_rec.state == xg::present && applied_rec.expanded;
    if (p.expanded != was_expanded) xch::add(l, xch::k_memory, p.expanded, 0, "");
    const bool was_safe = applied_rec.state == xg::present && applied_rec.safe;
    if (safe_saved() != was_safe) xch::add(l, xch::k_safe, safe_saved(), 0, "");
}
// The marks: a package of the Mods page the list names.
void changes_marks() {
    m::Page& p = the_page;
    for (uint32_t i = 0; i != p.shown; ++i) {
        m::Package& k = p.packages[p.rows[i]];
        const bool marked = xch::find(changes_list, xch::k_mod, p.rows[i]) != 0;
        if (marked != ((k.flags & m::flag_changes) != 0)) io.dirty = 1; // #187: the page's dots drawn again
        k.flags = uint8_t((k.flags & ~m::flag_changes) | (marked ? m::flag_changes : 0));
    }
}
// An undo's line: the row's title and what stays, as a sentence ("Mod memory stays 2 MiB.").
const char* undo_say(const xch::Row& r) {
    xg::Out o = {undo_line, undo_line + sizeof(undo_line) - 1, true};
    xg::put(o, xch::title(r));
    xg::put(o, xch::keep(r));
    *o.at = 0;
    if (undo_line[0] >= 'a' && undo_line[0] <= 'z') undo_line[0] = char(undo_line[0] - 32);
    return undo_line;
}
