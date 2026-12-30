#include "ui/menu_view.hpp"
#include "content/pack_plan.hpp"
#include "platform/hw.hpp"
#include "ui/frame.hpp"
#include "ui/pages.hpp"
#include "records/settings.hpp"
#include "records/store.hpp"
namespace xyf { namespace menu {
namespace {
const char* const copy_tfw = "copy a .tfw to xy-forever/inbox/ over USB"; // one wording (firmware or a pack)
// n as decimal, then tail ("3 on"), into out (no divide).
const char* count_text(char* out, uint32_t n, const char* tail) {
    char rev[10];
    uint32_t len = 0;
    do {
        uint32_t q = 0;
        while (n >= 10) {
            n -= 10;
            ++q;
        }
        rev[len++] = char('0' + n);
        n = q;
    } while (n && len != sizeof(rev));
    uint32_t at = 0;
    while (len) out[at++] = rev[--len];
    while (*tail) out[at++] = *tail++;
    out[at] = 0;
    return out;
}
const char* storage_detail(uint32_t storage) {
    switch (storage) {
    case storage_starting: return "storage is starting";
    case storage_checking: return "checking storage, one moment"; // beside the logo: nothing longer fits
    case storage_repairing: return "repairing storage";
    case storage_retrying: return "can't open storage, trying again";
    case storage_unavailable: return "storage unavailable";
    default: return 0;
    }
}
// A page of two columns into f and c: a list (names) and its values, count rows, selected; its title, what an empty list
// says, m1 back and no other label, no line (the caller's fields after this). SHIFT held: only the labels of what it
// does, white (every page).
__attribute__((noinline)) void page_of(ui::Frame& f, ui::Column* c, const ui::Cell* names, const ui::Cell* values,
                                       uint32_t count, uint32_t selected, const char* title, const char* empty,
                                       const State& s, const ui::Chrome* chrome) {
    for (uint32_t i = 0; i != 2; ++i) {
        c[i].cells = i ? values : names;
        c[i].count = count;
        c[i].selected = selected;
        c[i].list = !i;
    }
    ui::blank_frame(f, title, chrome);
    f.shift = s.shift_held;
    f.columns = c;
    f.column_count = 2;
    f.empty = empty;
    f.labels[0] = s.shift_held ? "" : "back";
    f.lit = s.shift_held ? 15u : 8u; // an action's label white, back grey
}
// home in the redesigned frame. Its rows and their read-only values, the orange dots of what the next boot
// changes, the changes count; m4 boots, SHIFT + m4 applies the changes.
void draw_home(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    char packs_text[16], mods_text[24], firmware[64];
    ui::Cell names[main_items], values[main_items]; // (on the stack: assigned one by one, no memset)
    uint32_t rows[main_items];
    const uint32_t n = home_rows(s, rows);
    const bool down = s.storage != storage_unknown && s.storage != storage_ready;
    for (uint32_t i = 0; i != n; ++i) {
        const uint32_t row = rows[i];
        names[i].text = main_label(s, row);
        names[i].flags = (s.home_marks >> row & 1u ? ui::cell_dot : 0u) |
                         (down && s.storage != storage_waiting && needs_storage(s, row) ? ui::cell_dim : 0u);
        names[i].count = 0;
        values[i].text = "";
        values[i].flags = 0;
        values[i].count = 0;
        if (down) continue;
        switch (row) {
        case item_firmware:
            if (const catalog::Item* f = next_startup(s))
                values[i].text = firmware_name(firmware, sizeof(firmware), *f);
            else if (s.unchosen) values[i].text = boot_label(s);
            break;
        case item_content:
            if (s.pack_failed) values[i].text = "can't read";
            else if (s.pack_ready && s.pack_flags) {
                uint32_t on = 0;
                for (uint32_t p = 0; p != s.pack_count; ++p) on += s.pack_flags[p] & pf_on ? 1u : 0u;
                values[i].text = count_text(packs_text, on, " on");
            }
            break;
        case item_mods:
            if (s.mods && !open_xy::fixed(*s.mods))
                values[i].text = count_text(mods_text, open_xy::count_on(*s.mods),
                                            s.mods->held && open_xy::count_on(*s.mods) ? " on, kept off" : " on");
            break;
        case item_changes:
            values[i].flags = ui::cell_count;
            values[i].count = s.changes_count;
            break;
        default: break;
        }
    }
    ui::Column columns[2];
    ui::Frame f;
    page_of(f, columns, names, values, n, home_index(s, rows, n), 0, 0, s, chrome); // (title 0: the logo)
    f.detail = storage_detail(s.packs_wait ? uint32_t(storage_checking) : s.storage);
    f.detail_bad = s.storage == storage_unavailable;
    const bool waits = s.packs_wait || storage_waits(s.storage);
    f.no_marks = waits; // its text alone, at the right edge
    const int said = f.detail ? ui::font::width(f.detail, ui::font::small) : 0;
    if (said && ui::detail_right(f) - said < 236) f.shift = false; // no room beside the logo (it ends at 228)
    const char* note = main_note(s);
    f.line = s.note ? s.note : status && *status ? status : note;
    f.labels[0] = "";
    if (s.shift_held) f.labels[3] = !down && applies(s) ? "apply" : "";
    else f.labels[3] = down ? "" : s.undo_offer ? "undo" : "boot";
    ui::draw_frame(fb, f);
    if (waits) // it blinks one dot (the Dots design's) 8 px left of the header's text
        ui::dot(fb, ui::detail_right(f) - said - 8 - ui::dot_px, 20,
                s.wait_phase & 1u ? ui::tone::dim_accent : ui::tone::accent);
}
// the Settings pages: Settings (section . setting . value), a section's own (setting . value) and a setting's
// own (every value; the line under them says what the selected one does). About's facts are read-only values.
void draw_settings(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    ui::Cell sections[settings::sections], names[settings::saver_modes], values[settings::saver_modes]; // (the stack)
    static_assert(settings::infos - settings::info_version <= settings::saver_modes, "About's rows fit names");
    const uint32_t section = s.settings_section, row = settings_row(s);
    char firmware[64];
    ui::Column columns[3];
    uint32_t c = 0;
    ui::Frame f;
    ui::blank_frame(f, 0, chrome);
    if (s.screen == Screen::setting) { // the setting's values, the one in effect selected
        const uint32_t now = setting_value(s, row), count = settings::option_counts[row];
        for (uint32_t i = 0; i != count; ++i) {
            names[i].text = settings::option_text(row, i);
            names[i].flags = 0;
            names[i].count = 0;
        }
        columns[0].cells = names;
        columns[0].count = now < count ? count : 0; // not known yet: "checking"
        columns[0].selected = now;
        columns[0].list = true;
        c = 1;
        f.title = settings::row_names[row];
        f.foot = settings::effect(row, now);
    } else {
        if (s.screen == Screen::settings) {
            for (uint32_t i = 0; i != settings::sections; ++i) {
                sections[i].text = settings::section_names[i];
                sections[i].flags = sections[i].count = 0;
            }
            columns[0].selected = section;
            columns[0].cells = sections;
            columns[0].count = settings::sections;
            columns[0].list = true;
            c = 1;
        }
        const uint32_t n = settings::section_rows(section);
        for (uint32_t i = 0; i != n; ++i) {
            const uint32_t r = settings::section_row(section, i);
            names[i].text = settings::row_names[r];
            names[i].flags = names[i].count = values[i].count = 0;
            values[i].flags = r < settings::rows ? ui::cell_turnable : 0u;
            const char* v = r < settings::rows ? settings::option_text(r, setting_value(s, r)) : "";
            if (r == settings::info_version) v = chrome && chrome->version ? chrome->version : "";
            else if (r == settings::info_image) {
                v = chrome && chrome->image ? chrome->image : "";
                if (v[0] == 'i' && v[5] == ' ') v += 6; // "image f458e3cc": the hash
            } else if (r == settings::info_firmware) {
                const catalog::Item* fw = next_startup(s);
                v = fw ? firmware_name(firmware, sizeof(firmware), *fw) : "none";
            }
            values[i].text = v;
        }
        columns[c].cells = names;
        columns[c].count = n;
        columns[c].selected = s.settings_rows[section];
        columns[c].list = true;
        columns[c + 1].cells = values;
        columns[c + 1].count = n;
        columns[c + 1].selected = columns[c].selected;
        columns[c + 1].list = false;
        c += 2;
        f.title = s.screen == Screen::settings ? "settings" : settings::section_names[section];
    }
    f.shift = s.shift_held;
    f.columns = columns;
    f.column_count = c;
    f.empty = "checking";
    f.line = s.settings_note;
    f.labels[0] = s.shift_held ? "" : "back";
    ui::draw_frame(fb, f);
}
// Holding m4 (hold): the band over the page drawn, its title and "keep holding" under it (what it does is on the
// page already), m4's label.
void band(uint16_t* fb, const State& s, const char* title, const char* label) {
    ui::draw_hold(fb, title, "keep holding", label, s.hold_fill, hold_steps);
}
// Content (pack . on/off, the disk free after the next boot in the header) and a pack's own page (its facts as one
// list, only on/off turnable). A pack that can't be turned on is grey and shows "-", why on its page; an orange dot where the next boot
// changes it; one marked for deletion shows "delete" in accent, m4 then undoes it.
int content_list_w XYF_DATA = 0; // the Content list's width kept (ui::Frame list_keep)
void draw_content(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    ui::Cell names[max_packs], values[max_packs]; // (on the stack: assigned one by one, no memset)
    static const char* const facts[pack_facts_count + 1] = {"on/off", "size", "version", "by"};
    const bool page = s.screen == Screen::pack && s.pack_ready && s.pack_selected < s.pack_count;
    const uint32_t count = page                                     ? pack_facts_count + 1 :
                           s.pack_ready && s.pack_count < max_packs ? s.pack_count :
                           s.pack_ready                             ? max_packs :
                                                                      0;
    ui::Frame f;
    const char* why = 0;   // a pack's page: why it can't be turned on
    bool all = count != 0; // every pack that can be on is: SHIFT + m3 turns them off
    for (uint32_t i = 0; i != count; ++i) {
        const uint8_t pf = s.pack_flags[page ? s.pack_selected : i];
        const bool on = (pf & pf_on) != 0, here = on || !(pf & pf_unavailable), marked = (pf & pf_marked) != 0;
        if (!on && here && !marked) all = false;
        names[i].text = page ? facts[i] : s.pack_names[i];
        names[i].flags = (pf & pf_changes) && (!page || !i) ? ui::cell_dot : 0u;
        if (!page && !here) names[i].flags |= ui::cell_dim;
        names[i].count = values[i].count = 0;
        values[i].text = page && i ? (s.pack_facts ? s.pack_facts[i - 1] : "") :
                         marked    ? "delete" :
                         on        ? "on" :
                         here      ? "off" :
                                     "-";
        values[i].flags = page && i ? 0u : marked ? ui::cell_accent : here ? ui::cell_turnable : ui::cell_dim;
        if (page && !i && !here && !marked) why = pack_unusable;
    }
    ui::Column columns[2];
    page_of(f, columns, names, values, count, page ? s.pack_fact : s.pack_selected,
            page ? s.pack_names[s.pack_selected] : "content",
            s.pack_failed ? "" :
            s.pack_ready  ? "no content packs yet" :
                            "reading",
            s, chrome);
    f.detail = page ? 0 : s.disk_text;
    f.detail_bad = s.disk_short;
    // the list keeps its widest width until read again: no jump as file names give way to the packs' names
    if (!s.pack_ready) content_list_w = 0;
    f.list_keep = page ? 0 : &content_list_w;
    f.line = s.pack_result ? s.pack_result : s.pack_note ? s.pack_note : why ? why : s.refusal_disk;
    f.foot = s.pack_ready && !s.pack_failed && !count ? copy_tfw : 0;
    const bool list = !page && count;
    f.labels[2] = s.shift_held && list ? (all ? "all off" : "all on") : "";
    f.labels[3] = !s.shift_held && list && pack_deletable(s) ?
                      (s.pack_flags[s.pack_selected] & pf_marked ? "undo" : "delete") :
                      "";
    ui::draw_frame(fb, f);
}
// Mods (kind . name . on/off), a kind's own page (name . on/off) and a mod's (its facts as one list, only on/off
// turnable). A mod that did not load at Open-XY's last start, or whose file is bad, says so in accent in a last column,
// there only while a mod listed has something to say, and why on its page. A kind has a dot while a mod it lists has one.
void draw_mods(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    const open_xy::Table* const t = s.mods;
    const open_xy::Row* const mod = s.screen == Screen::mod ? selected_mod(s) : 0;
    static const char* const facts[mod_facts] = {"on/off", "kind", "size", "version"};
    char text[open_xy::problem_bytes], size[16];
    ui::Cell own[2 * mod_facts], kinds[open_xy::filters];
    const uint32_t count = mod ? mod_rows(s) : t && s.mods_cells ? t->shown : 0;
    ui::Cell *const names = mod ? own : static_cast<ui::Cell*>(s.mods_cells), *const values = names + count,
                    *const wrong = values + count;
    const bool same = t && open_xy::unchanged(*t), fixed = t && open_xy::fixed(*t);
    const char* why = 0;
    bool any_wrong = false;
    for (uint32_t i = 0; i != count; ++i) {
        const uint32_t row = t->list[mod ? s.mods_selected : i];
        const open_xy::Row& r = t->rows[row];
        const bool on = open_xy::on(r), here = on || !r.problem;
        const char* const bad = mod && i ? 0 : open_xy::problem(*t, row, same, text);
        if (mod && !i) why = bad;
        names[i].text = mod ? facts[i] : r.name;
        names[i].flags = (!mod || !i) && mod_changes(s, r) ? ui::cell_dot : 0u;
        if (!mod && !here) names[i].flags |= ui::cell_dim;
        if (mod && i == 2) packs::size_text(size, packs::kib(r.size)); // the file's, from the folder's listing
        values[i].text = mod && i ? (i == 1 ? (r.kind[0] ? r.kind : "-") :
                                     i == 2 ? size :
                                              r.version) :
                         on       ? "on" :
                         here     ? "off" :
                                    "-";
        values[i].flags = mod && i ? 0u : !here ? ui::cell_dim : fixed ? 0u : ui::cell_turnable;
        names[i].count = values[i].count = 0;
        if (mod) continue;
        wrong[i].text = !bad ? "" : r.problem != open_xy::p_none ? "bad file" : t->held ? "kept off" : "didn't load";
        wrong[i].flags = ui::cell_accent;
        wrong[i].count = 0;
        any_wrong = any_wrong || bad;
    }
    ui::Column columns[1 + mods_columns];
    ui::Frame f;
    uint32_t c = 0;
    if (s.screen == Screen::mods && t && t->files) {
        for (uint32_t i = 0; i != open_xy::filters; ++i) {
            kinds[i].text = open_xy::filter_names[i];
            kinds[i].flags = kinds[i].count = 0;
        }
        for (uint32_t i = 0; i != t->files; ++i) {
            const open_xy::Row& r = t->rows[t->order[i]];
            if (!mod_changes(s, r)) continue;
            for (uint32_t k = 0; k != open_xy::filters; ++k)
                if (open_xy::lists(r, k)) kinds[k].flags = ui::cell_dot;
        }
        columns[0].cells = kinds;
        columns[0].count = open_xy::filters;
        columns[0].selected = t->filter;
        columns[0].list = true;
        c = 1;
    }
    page_of(f, columns + c, names, values, count, mod ? s.mod_fact : s.mods_selected,
            mod                               ? mod->name :
            s.screen == Screen::mod_kind && t ? open_xy::filter_names[t->filter] :
                                                "mods",
            !t                              ? "reading" :
            !t->files                       ? "no mods yet" :
            t->filter == open_xy::filter_on ? "no mods are on" :
                                              "no mods of this kind",
            s, chrome);
    f.columns = columns;
    f.column_count = c + 2;
    if (!mod && any_wrong) {
        ui::Column& last = columns[f.column_count++];
        last.cells = wrong;
        last.count = count;
        last.selected = s.mods_selected;
        last.list = false;
    }
    if (s.shift_held) {
        const AllMods all = mod ? AllMods::none : all_mods(s);
        f.labels[2] = all == AllMods::on ? "all on" : all == AllMods::off ? "all off" : "";
    }
    f.detail = !mod && t && t->more ? "some files not shown" : 0;
    f.line = s.mods_line                       ? s.mods_line :
             s.mods_note                       ? s.mods_note :
             why                               ? why :
             !t || mod                         ? 0 :
             t->held && t->files               ? open_xy::held_line :
             t->settings == open_xy::s_newer   ? "Open-XY's settings are from a newer version." :
             t->settings == open_xy::s_unread  ? "Open-XY's settings can't be read." :
             t->settings == open_xy::s_damaged ? "Open-XY's settings are damaged: every mod is off." :
                                                 0;
    f.foot = t && !t->files ? "copy .xymod files to open-xy/modules/ over USB" : 0;
    ui::draw_frame(fb, f);
}
// Changes (change . its new value, in accent; m4 undoes the selected one).
void draw_changes(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    const uint32_t most = 40; // changes.hpp max_rows
    ui::Cell names[most], values[most]; // (on the stack: assigned one by one, no memset)
    const uint32_t count = s.changes_shown < most ? s.changes_shown : most, at = s.changes_selected;
    for (uint32_t i = 0; i != count; ++i) {
        names[i].text = s.change_titles[i];
        values[i].text = s.change_values[i];
        names[i].flags = names[i].count = values[i].count = 0;
        values[i].flags = ui::cell_accent;
    }
    const bool undo = at < count && s.change_keeps && s.change_keeps[at];
    ui::Column columns[2];
    ui::Frame f;
    page_of(f, columns, names, values, count, at, "changes", "nothing to change", s, chrome);
    f.line = s.changes_note;
    f.foot = !count ? "boot starts the OP-XY at once." : 0;
    f.labels[3] = undo && !s.shift_held ? "undo" : "";
    ui::draw_frame(fb, f);
}
static bool same_id(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
// the OS the uninstall restores, as its own check found it (State::uninstall_os); not known: as the library's
// entries say, OS 1.2.1 when the library has it (or no previous entry either: upgrade/'s copy may still be there), else
// the previous entry ("Open-XY 0.0.8").
const char* restores_text(char* out, uint32_t bytes, const State& s) {
    if (s.uninstall_os == 1) return "...";
    if (s.uninstall_os == 2 || s.uninstall_os == 6) return "OP-XY 1.2.1";
    const catalog::Item *previous = 0, *upgrade = 0;
    bool stock = false;
    for (uint32_t i = 0; s.catalog && i != s.catalog->count; ++i) {
        const catalog::Item& item = s.catalog->items[i];
        stock = stock || (item.kind == store::kind_official && store::is_121(item.version));
        if (same_id(item.id, "previous")) previous = &item;
        if (same_id(item.id, "upgrade")) upgrade = &item;
    }
    if (s.uninstall_os == 5) return upgrade ? firmware_name(out, bytes, *upgrade) : "the OS in the upgrade folder";
    if (s.uninstall_os == 3) return previous ? firmware_name(out, bytes, *previous) : "the OS before XY Forever";
    return previous && !stock ? firmware_name(out, bytes, *previous) : "OP-XY 1.2.1";
}
// the Uninstall page (About's last row): what it does, as facts (what it restores once); holding m4 the
// band, "uninstall XY Forever?". The line: why it did not start. Until the OS is known, the
// facts are a full restore's, the usual one. When it can't uninstall: only what is wrong and what to do.
void draw_uninstall(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    char os[48];
    const char* lines[2];
    const char* restores = restores_text(os, sizeof(os), s);
    const uint32_t at = s.uninstall_os;
    const bool full = at <= 2, other = at == 3 || at == 5;
    const bool stuck = at == 4 || at == 7 || at == 8, failed = at == 7;
    const char* const facts[6][2] = {{"restores", restores},
                                     {"", at == 6 ? "some factory files may not be original" :
                                          other   ? "OP-XY 1.2.1 files missing or damaged" :
                                                    nullptr},
                                     {"keeps", "projects, active packs"},
                                     {"removes", "XY Forever, other firmware"},
                                     {"", full || at == 6 ? "Open-XY mods, OS logs" : "parked workspaces"},
                                     {"", full ? "dev menu, disabled packs" : "disabled packs"}};
    ui::Cell names[6], values[6];
    uint32_t count = 0;
    if (stuck) {
        const char* const why = at == 8         ? "OP-XY 1.2.1's factory files are missing." :
                                at == 4         ? "There is no OS to restore." :
                                s.uninstall_why ? s.uninstall_why :
                                                  "Can't check the files to restore.";
        const char* const next = !failed         ? "Add OP-XY 1.2.1's .tfw on the website." :
                                 s.uninstall_why ? s.uninstall_next :
                                                   "Open this page again to check again.";
        lines[0] = why;
        lines[1] = next; // (0: nothing)
    }
    for (const auto& fact : facts) {
        if (stuck || !fact[1]) continue;
        names[count].text = fact[0];
        values[count].text = fact[1];
        names[count].flags = values[count].flags = names[count].count = values[count].count = 0;
        ++count;
    }
    ui::Column columns[2];
    ui::Frame f;
    page_of(f, columns, names, values, count, count, "uninstall", "", s, chrome); // (no row selected)
    f.line = s.settings_note;
    if (stuck) {
        f.column_count = 0;
        f.lines = lines;
        f.line_count = 2;
    }
    f.foot = failed            ? 0 :
             stuck             ? "website: device, uninstall, choose firmware file" :
             s.can_uninstall() ? (s.shift_held ? 0 : "hold m4 to uninstall") :
                                 "checking files...";
    if (s.can_uninstall() && !s.shift_held) f.labels[3] = "uninstall";
    ui::draw_frame(fb, f);
    if (s.hold) band(fb, s, "uninstall XY Forever?", "uninstall");
}
// Firmware: each base by name, its status beside it: a check mark on the one the OP-XY starts (the website's radio),
// "delete" on a row marked for deletion, "install" on one waiting for its import (both accent), "can't boot" on one that
// can't (dimmed); an orange dot where the next boot changes it, a startup firmware picked since the last boot too. The
// line: why m4 or a pick did nothing. The header: the selected one's image size, when it is known.
char firmware_texts[max_bases][40] XYF_DATA = {}; // the rows' names (a whole library's: kept off the stack)
void draw_firmware(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    ui::Cell names[max_bases], values[max_bases];
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows);
    const catalog::Item *next = next_startup(s), *was = 0; // was: what the last boot started, when it is listed
    for (uint32_t i = 0; i != n; ++i)
        if (rows[i] == s.catalog->default_index) was = &s.catalog->items[rows[i]];
    for (uint32_t i = 0; i != n; ++i) {
        const catalog::Item& b = s.catalog->items[rows[i]];
        // ready as mods_io's base_entry(): an official image whose content a mod set replaced boots too
        const bool ready = b.flags & (catalog::flag_usable | catalog::flag_content_missing),
                   marked = s.base_marks >> rows[i] & 1u, // the next boot deletes it
            install = (b.flags & catalog::flag_pending) != 0, picked = &b == next && was && was != next;
        names[i].count = values[i].count = 0;
        names[i].text = firmware_name(firmware_texts[i], sizeof(firmware_texts[i]), b);
        names[i].flags = (ready ? 0u : ui::cell_dim) | (marked || install || picked ? ui::cell_dot : 0u);
        values[i].text = marked     ? "delete" :
                         !ready     ? "can't boot" :
                         &b == next ? ui::check_mark :
                         install    ? "install" :
                                      "";
        values[i].flags = marked                ? ui::cell_accent :
                          !ready                ? ui::cell_dim :
                          install && &b != next ? ui::cell_accent :
                                                  0u;
    }
    char size[16];
    ui::Column columns[2];
    ui::Frame f;
    page_of(f, columns, names, values, n, s.base_selected, "firmware", "no firmware yet", s, chrome);
    f.line = s.base_note;
    if (!n) f.foot = copy_tfw;
    const uint32_t at = s.base_selected < n ? rows[s.base_selected] : 32u;
    if (at != 32u && s.catalog->items[at].image_kib) {
        packs::size_text(size, s.catalog->items[at].image_kib);
        f.detail = size;
    }
    f.labels[3] = at == 32u || s.shift_held   ? "" :
                  s.base_marks >> at & 1u     ? "undo" :
                  s.base_deletable >> at & 1u ? "delete" :
                                                "";
    ui::draw_frame(fb, f);
}
}

const char* uninstall_restores(char* out, uint32_t bytes, const State& s) { return restores_text(out, bytes, s); }
void draw(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    switch (s.screen) {
    case Screen::main: draw_home(fb, s, status, chrome); return;
    case Screen::settings:
    case Screen::section:
    case Screen::setting: draw_settings(fb, s, chrome); return;
    case Screen::uninstall: draw_uninstall(fb, s, chrome); return;
    case Screen::pack:
    case Screen::content: draw_content(fb, s, chrome); return;
    case Screen::mods:
    case Screen::mod_kind:
    case Screen::mod: draw_mods(fb, s, chrome); return;
    case Screen::changes: draw_changes(fb, s, chrome); return;
    case Screen::firmware: draw_firmware(fb, s, chrome); return;
    }
}
}}
