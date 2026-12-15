#include "xyf_menu_view.hpp"
#include "ui_frame.hpp"
#include "ui_pages.hpp"
#include "ui_screens.hpp"
#include "xyf_settings.hpp"
#include "xyf_store.hpp"
// Device: initialized data, not BSS (the cold link has no zero-initialization).
#if defined(__bfin__)
#define XYF_DATA __attribute__((section(".data")))
#else
#define XYF_DATA
#endif
namespace xyf { namespace menu {
namespace {
#if !defined(XYF_SETTING_OPTIONS)
const char* const hint_main = "- / +  choose      PLAY  select";
#endif
const char* const hint_unavailable = "Turn the OP-XY off and on. If it stays, hold COM at power-on.";   // 193
#if !defined(XYF_SETTING_OPTIONS)
// A large list drawn: its fields assigned one by one (an aggregate of ui::List's size is zeroed with memset first,
// which the cold build has not).
void draw_rows(uint16_t* fb, const char* heading, const ui::ListRow* rows, uint32_t count, uint32_t selected,
               const char* hint, const ui::Chrome* chrome) {
    ui::List list;
    list.heading = heading;
    list.rows = rows;
    list.count = count;
    list.selected = selected;
    list.hint = hint;
    list.chrome = chrome;
    ui::draw_list(fb, list);
}
#endif
#if defined(XYF_SETTING_OPTIONS)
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
// The firmware as the prototype names it: its name, then its version ("OP-XY 1.2.1"), cut to fit out (bytes); home's,
// About's and the Firmware pages'.
const char* firmware_text(char* out, uint32_t bytes, const catalog::Item& f) {
    uint32_t at = 0;
    for (uint32_t i = 0; i != sizeof(f.name) && f.name[i] && at + 1 < bytes; ++i) out[at++] = f.name[i];
    if (f.version[0] && at + 1 < bytes) out[at++] = ' ';
    for (uint32_t i = 0; i != sizeof(f.version) && f.version[i] && at + 1 < bytes; ++i) out[at++] = f.version[i];
    out[at] = 0;
    return out;
}
const catalog::Item* next_base(const State& s) { // the base the next boot starts
    if (s.firmware) return s.firmware;
    return s.catalog && s.catalog->default_index < s.catalog->count ? &s.catalog->items[s.catalog->default_index] : 0;
}
const char* storage_detail(uint32_t storage) {
    switch (storage) {
    case storage_starting: return "storage is starting";
    case storage_checking: return "checking storage";
    case storage_repairing: return "repairing storage";
    case storage_unavailable: return "storage unavailable";
    default: return 0;
    }
}
// A page of two columns into f and c: a list (names) and its values, count rows, selected; its title, what an empty list
// says, m1 back and no other label, no line (the caller's fields after this).
__attribute__((noinline)) void page_of(ui::Frame& f, ui::Column* c, const ui::Cell* names, const ui::Cell* values,
                                       uint32_t count, uint32_t selected, const char* title, const char* empty,
                                       const State& s, const ui::Chrome* chrome) {
    for (uint32_t i = 0; i != 2; ++i) {
        c[i].cells = i ? values : names;
        c[i].count = count;
        c[i].selected = selected;
        c[i].list = !i;
    }
    f.title = title;
    f.detail = 0;
    f.detail_bad = false;
    f.meter_used = f.meter_total = 0;
    f.shift = s.shift_held;
    f.columns = c;
    f.column_count = 2;
    f.empty = empty;
    f.line = f.foot = 0;
    f.labels[0] = "back";
    f.labels[1] = f.labels[2] = f.labels[3] = "";
    f.lit = 0;
    f.chrome = chrome;
    f.list_keep = 0;
}
// #187: home in the redesigned frame. Its rows and their read-only values, the orange dots of what the next boot
// changes, the changes count; m4 boots, SHIFT + m4 the safe boot (or Restore, in safe mode).
void draw_home(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    char packs_text[16], mods_text[16], firmware[64];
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
            if (s.no_firmware) {
                values[i].text = "none";
                values[i].flags = ui::cell_accent;
            } else {
                if (const catalog::Item* f = next_base(s))
                    values[i].text = firmware_text(firmware, sizeof(firmware), *f);
            }
            break;
        case item_content:
            if (s.pack_ready && s.pack_flags) {
                uint32_t on = 0;
                for (uint32_t p = 0; p != s.pack_count; ++p) on += s.pack_flags[p] & pf_on ? 1u : 0u;
                values[i].text = count_text(packs_text, on, " on");
            }
            break;
        case item_mods:
            if (s.safe_restore) {
                values[i].text = "safe mode";
                values[i].flags = ui::cell_accent;
            } else if (s.mods_known) values[i].text = count_text(mods_text, s.mods_on, " on");
            break;
        case item_changes:
            values[i].flags = ui::cell_count;
            values[i].count = s.changes_count;
            break;
        default: break;
        }
    }
    ui::Column columns[2];
    ui::Frame f; // field by field: no memset in the cold build
    page_of(f, columns, names, values, n, home_index(s, rows, n), 0, 0, s, chrome); // (title 0: the logo)
    f.detail = s.no_firmware ? "no firmware to boot" : storage_detail(s.storage);
    f.detail_bad = s.no_firmware || s.storage == storage_unavailable;
    const char* note = main_note(s);
    f.line = s.note ? s.note : status && *status ? status : note;
    f.foot = s.no_firmware                    ? "copy an official op-xy .tfw to xy-forever/inbox/ over usb." :
             s.storage == storage_unavailable ? hint_unavailable :
                                                0;
    const bool can = !s.no_firmware && !down;
    f.labels[0] = "";
    if (s.shift_held) f.labels[3] = can && s.safe_label ? (s.safe_restore ? "restore mods" : "safe boot") : "";
    else f.labels[3] = !can ? "" : s.undo_offer ? "undo" : s.safe_restore ? "boot safe" : "boot";
    f.lit = s.shift_held ? 15u : 8u;
    ui::draw_frame(fb, f);
    if (s.storage == storage_starting || s.storage == storage_checking || s.storage == storage_repairing)
        ui::stripes(fb, 8, 156, 464, 6, 0, s.wait_phase * 3u); // #187: a wait always moves
}
// #187: the Settings pages: Settings (section . setting . value), a section's own (setting . value) and a setting's
// own (every value; the line under them says what the selected one does). Mod memory's dot while the next boot builds
// it: on its section, its row and its value. About's facts are read-only values.
void draw_settings(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    ui::Cell sections[settings::sections], names[settings::saver_modes], values[settings::saver_modes]; // (the stack)
    static_assert(settings::infos - settings::info_version <= settings::saver_modes, "About's rows fit names");
    const uint32_t section = s.settings_section, row = settings_row(s);
    const bool memory_dot = s.memory_pending;
    char firmware[64];
    ui::Column columns[3];
    uint32_t c = 0;
    ui::Frame f; // field by field: no memset in the cold build
    f.foot = 0;
    if (s.screen == Screen::setting) { // the setting's values, the one in effect selected
        const uint32_t now = setting_value(s, row), count = settings::option_counts[row];
        for (uint32_t i = 0; i != count; ++i) {
            names[i].text = settings::option_text(row, i);
            names[i].flags = row == settings::row_memory && memory_dot && i == now ? ui::cell_dot : 0u;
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
            uint32_t list[settings::sections];
            const uint32_t shown = settings_sections(s, list); // #393: mods off, no mods section
            columns[0].selected = 0;
            for (uint32_t i = 0; i != shown; ++i) {
                sections[i].text = settings::section_names[list[i]];
                sections[i].flags = list[i] == settings::section_mods && memory_dot ? ui::cell_dot : 0u;
                sections[i].count = 0;
                if (list[i] == section) columns[0].selected = i;
            }
            columns[0].cells = sections;
            columns[0].count = shown;
            columns[0].list = true;
            c = 1;
        }
        const uint32_t n = settings::section_rows(section);
        for (uint32_t i = 0; i != n; ++i) {
            const uint32_t r = settings::section_row(section, i);
            names[i].text = settings::row_names[r];
            names[i].flags = r == settings::row_memory && memory_dot ? ui::cell_dot : 0u;
            names[i].count = values[i].count = 0;
            values[i].flags = r < settings::rows ? ui::cell_turnable : 0u;
            const char* v = r < settings::rows ? settings::option_text(r, setting_value(s, r)) : "";
            if (r == settings::row_memory && s.memory == settings::memory_reading) v = "checking";
            else if (r == settings::row_memory && s.memory == settings::memory_unavailable) {
                v = "not available";
                values[i].flags = ui::cell_dim;
            } else if (r == settings::info_version) v = chrome && chrome->version ? chrome->version : "";
            else if (r == settings::info_image) {
                v = chrome && chrome->image ? chrome->image : "";
                if (v[0] == 'i' && v[5] == ' ') v += 6; // "image f458e3cc": the hash
            } else if (r == settings::info_bootloader) v = "1.2.1";
            else if (r == settings::info_firmware) {
                const catalog::Item* fw = next_base(s);
                v = fw ? firmware_text(firmware, sizeof(firmware), *fw) : "none";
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
    f.detail = 0;
    f.detail_bad = false;
    f.meter_used = f.meter_total = 0;
    f.shift = s.shift_held;
    f.columns = columns;
    f.column_count = c;
    f.empty = "checking";
    f.line = s.settings_note;
    f.labels[0] = "back";
    f.labels[1] = f.labels[2] = "";
    f.labels[3] = "";
    f.lit = 0;
    f.chrome = chrome;
    f.list_keep = 0;
    ui::draw_frame(fb, f);
}
// #187: Content (pack . on/off, the disk free after the next boot in the header) and a pack's own page (its facts as one
// list, only on/off turnable). A pack not made for this firmware is grey and shows "-"; an orange dot where the next boot
// changes it; one marked for deletion shows "delete" in accent (#413), m4 then undoes it.
char* put(char* at, const char* end, const char* s) {
    while (s && *s && at < end) *at++ = *s++;
    return at;
}
// Holding m4 (hold): the band over the page drawn, "<verb><NAME>?", the line under it (a, b, c, then "keep holding.")
// and m4's label.
void band(uint16_t* fb, const State& s, const char* verb, const char* name, const char* a, const char* b, const char* c,
          const char* label) {
    char title[48], sub[96];
    char* at = put(title, title + sizeof(title) - 2, verb);
    for (; name && *name && at < title + sizeof(title) - 2; ++name)
        *at++ = *name >= 'a' && *name <= 'z' ? char(*name - 32) : *name;
    *at++ = '?';
    *at = 0;
    const char* const end = sub + sizeof(sub) - 1;
    *put(put(put(put(sub, end, a), end, b), end, c), end, " keep holding.") = 0;
    ui::draw_hold(fb, title, sub, label, s.hold_fill, hold_steps);
}
int content_list_w XYF_DATA = 0; // the Content list's width kept (ui::Frame list_keep)
void draw_content(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    ui::Cell names[max_packs], values[max_packs]; // (on the stack: assigned one by one, no memset)
    static const char* const facts[pack_facts_count + 1] = {"on/off", "size", "runs on", "version", "by"};
    const bool page = s.screen == Screen::pack && s.pack_ready && s.pack_selected < s.pack_count;
    const uint32_t count = page                                     ? pack_facts_count + 1 :
                           s.pack_ready && s.pack_count < max_packs ? s.pack_count :
                           s.pack_ready                             ? max_packs :
                                                                      0;
    bool all = count != 0; // every pack that runs here is on: SHIFT + m3 turns them off
    for (uint32_t i = 0; i != count; ++i) {
        const uint8_t pf = s.pack_flags[page ? s.pack_selected : i];
        const bool on = (pf & pf_on) != 0, here = on || !(pf & pf_unavailable), marked = (pf & pf_marked) != 0;
        if (!on && here && !marked) all = false;
        names[i].text = page ? facts[i] : s.pack_names[i];
        names[i].flags = (pf & pf_changes) && (!page || !i) ? ui::cell_dot : 0u;
        if (!page && !here) names[i].flags |= ui::cell_dim;
        names[i].count = values[i].count = 0;
        const bool ours = (pf & pf_ours) != 0; // #425: else installed without our records: always on
        values[i].text = page && i ? (s.pack_facts ? s.pack_facts[i - 1] : "") :
                         !ours     ? "installed" :
                         marked    ? "delete" :
                         on        ? "on" :
                         here      ? "off" :
                                     "-";
        values[i].flags = page && i ? (i == 2 && !here ? ui::cell_accent : 0u) :
                          !ours     ? 0u :
                          marked    ? ui::cell_accent :
                          here      ? ui::cell_turnable :
                                      ui::cell_dim;
    }
    ui::Column columns[2];
    ui::Frame f; // field by field: no memset in the cold build
    page_of(f, columns, names, values, count, page ? s.pack_fact : s.pack_selected,
            page ? s.pack_names[s.pack_selected] : "content", s.pack_ready ? "no content packs yet" : "reading", s,
            chrome);
    f.detail = page ? 0 : s.disk_text;
    f.detail_bad = s.disk_short;
    // #416: the list keeps its widest width until read again: no jump as file names give way to the packs' names
    if (!s.pack_ready) content_list_w = 0;
    f.list_keep = page ? 0 : &content_list_w;
    f.line = s.pack_result ? s.pack_result : s.pack_note ? s.pack_note : s.refusal_disk;
    f.foot = s.pack_ready && !count ? "copy a pack's .tfw to xy-forever/inbox/ over usb, or use the web app." : 0;
    const bool list = !page && count;
    if (s.shift_held) f.labels[0] = "";
    f.labels[2] = s.shift_held && list ? (all ? "all off" : "all on") : "";
    f.labels[3] = !s.shift_held && list && pack_deletable(s) ?
                      (s.pack_flags[s.pack_selected] & pf_marked ? "undo" : "delete") :
                      "";
    f.lit = s.shift_held ? 15u : 0u;
    ui::draw_frame(fb, f);
}
// #187: Changes (change . its new value, in accent; m4 undoes the selected one). Firmware (base .
// running / boots next; the line: what the next base turns off) and a base's own page (boots next, version, status).
void draw_changes(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    const uint32_t most = 40; // xyf_changes.hpp max_rows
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
    ui::Frame f; // field by field: no memset in the cold build
    page_of(f, columns, names, values, count, at, "changes", "nothing to change", s, chrome);
    f.line = s.changes_note;
    f.foot = !count ? "boot starts the op-xy at once." : s.safe_restore ? "mod changes wait for restore mods." : 0;
    f.labels[3] = undo ? "undo" : "";
    ui::draw_frame(fb, f);
}
static bool same_id(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
// #417: a, b and c in out (cut at its end).
const char* joined(char* out, uint32_t bytes, const char* a, const char* b, const char* c) {
    const char* const parts[3] = {a, b, c};
    uint32_t at = 0;
    for (uint32_t i = 0; i != 3; ++i)
        for (const char* t = parts[i]; *t && at + 1 < bytes; ++t) out[at++] = *t;
    out[at] = 0;
    return out;
}
// #417: the OS the uninstall restores, as its own check found it (State::uninstall_os); not known: as the library's
// entries say, OS 1.2.1 when the library has it (or no previous entry either: upgrade/'s copy may still be there), else
// the previous entry ("Open-XY 0.0.8").
const char* restores_text(char* out, uint32_t bytes, const State& s) {
    if (s.uninstall_os == 1) return "...";
    if (s.uninstall_os == 2) return "os 1.2.1";
    if (s.uninstall_os == 4) return "no os found";
    const catalog::Item *previous = 0, *upgrade = 0;
    bool stock = false;
    for (uint32_t i = 0; s.catalog && i != s.catalog->count; ++i) {
        const catalog::Item& item = s.catalog->items[i];
        stock = stock || (item.kind == store::kind_official && item.version[0] == '1' && item.version[1] == '.' &&
                          item.version[2] == '2' && item.version[3] == '.' && item.version[4] == '1' &&
                          (!item.version[5] || item.version[5] == '+'));
        if (same_id(item.id, "previous")) previous = &item;
        if (same_id(item.id, "upgrade")) upgrade = &item;
    }
    if (s.uninstall_os == 5) return upgrade ? firmware_text(out, bytes, *upgrade) : "official firmware";
    if (s.uninstall_os == 3) return previous ? firmware_text(out, bytes, *previous) : "previous os";
    return previous && !stock ? firmware_text(out, bytes, *previous) : "os 1.2.1";
}
// #318: the Uninstall page (About's last row): what it does, as facts; holding m4 the band, "UNINSTALL XY FOREVER?". The
// line: why it did not start.
void draw_uninstall(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    char os[48], foot[80], says[80];
    const char* restores = restores_text(os, sizeof(os), s);
    const char* const facts[3][2] = {
        {"restores", restores}, {"removes", "xy forever"}, {"keeps", "projects, sound packs"}};
    ui::Cell names[3], values[3];
    for (uint32_t i = 0; i != 3; ++i) {
        names[i].text = facts[i][0];
        values[i].text = facts[i][1];
        names[i].flags = values[i].flags = names[i].count = values[i].count = 0;
    }
    ui::Column columns[2];
    ui::Frame f; // field by field: no memset in the cold build
    page_of(f, columns, names, values, 3, 3, "uninstall", "", s, chrome); // (no row selected)
    f.line = s.settings_note;
    f.foot = joined(foot, sizeof(foot), "hold m4: the op-xy restarts into ", restores, ".");
    f.labels[3] = "uninstall";
    ui::draw_frame(fb, f);
    if (s.hold)
        band(fb, s, "UNINSTALL ", "xy forever", joined(says, sizeof(says), "restores ", restores, " and restarts."), 0,
             0, "uninstall");
}
void draw_firmware(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    static const char* const facts[base_facts] = {"boots next", "version", "status", "content"};
    ui::Cell names[max_bases], values[max_bases];
    char texts[max_bases][40], line[40];
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows);
    const catalog::Item* next = next_base(s);
    const catalog::Item* running = s.running ? s.running : next;
    const bool own = s.screen == Screen::base && s.base_selected < n; // the base's page: its facts
    const uint32_t count = own ? base_facts : n;
    for (uint32_t i = 0; i != count; ++i) {
        const catalog::Item& b = s.catalog->items[rows[own ? s.base_selected : i]];
        // ready as mods_io's base_entry(): an official image whose content a mod set replaced boots too
        const bool here = &b == running, boots = &b == next,
                   ready = b.flags & (catalog::flag_usable | catalog::flag_content_missing);
        names[i].count = values[i].count = 0;
        names[i].text = own ? facts[i] : firmware_text(texts[i], sizeof(texts[i]), b);
        names[i].flags = own ? 0u : (boots && !here ? ui::cell_dot : 0u) | (ready ? 0u : ui::cell_dim);
        values[i].text = !own   ? (here  ? "running" :
                                   boots ? "boots next" :
                                           "-") :
                         i == 0 ? (boots ? "yes" : "no") :
                         i == 1 ? (b.version[0] ? b.version : "-") :
                         i == 3 ? (same_id(b.id, "previous") ? "as found" : // #407: what the first start found
                                       !same_id(b.id, "opxy-121") || s.differ > 1 ? "-" :
                                   s.differ                                       ? "differs from official" :
                                                                                    "official") :
                         ready  ? "ready" :
                                  "can't boot";
        values[i].flags = own ? (i == 2 && !ready ? ui::cell_accent : 0u) : here || boots ? 0u : ui::cell_dim;
    }
    ui::Column columns[2];
    ui::Frame f; // field by field: no memset in the cold build
    page_of(f, columns, names, values, count, own ? s.base_fact : s.base_selected,
            own ? firmware_text(line, sizeof(line), s.catalog->items[rows[s.base_selected]]) : "firmware",
            "no firmware yet", s, chrome);
    if (!own && next != running && s.base_off)
        f.line = count_text(line, s.base_off, s.base_off == 1 ? " add-on turns off" : " add-ons turn off");
    if (!n) f.foot = "copy an official op-xy .tfw to xy-forever/inbox/ over usb.";
    ui::draw_frame(fb, f);
}
#endif
}

#if defined(XYF_SETTING_OPTIONS)
const char* uninstall_restores(char* out, uint32_t bytes, const State& s) { return restores_text(out, bytes, s); }
#endif
void draw(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    switch (s.screen) {
#if defined(XYF_SETTING_OPTIONS)
    case Screen::main:
    case Screen::home_empty: draw_home(fb, s, status, chrome); return;
#else
    case Screen::main: {
        ui::Menu m;                                   // field by field: no memset in the cold build
        for (uint32_t i = 0; i != ui::max_items; ++i) m.items[i] = i < main_items ? main_label(s, i) : "";
        m.count = main_items;
        m.selected = s.main_selected;
        // 193: rows that need storage dimmed while it starts (not in its first 400 ms: no flicker on a normal
        // boot) or is unavailable; a refused row's line in place of the status; the way out when unavailable.
        // The safe-mode row dimmed too while no setup with mods is saved.
        m.dimmed = s.safe_label ? 0u : 1u << item_safe;
        for (uint32_t i = 0; i != main_items; ++i)
            if (s.storage != storage_waiting && needs_storage(s, i)) m.dimmed |= 1u << i;
        const char* note = main_note(s);
        m.status = note ? note : status;
        m.hint = s.storage == storage_unavailable ? hint_unavailable : hint_main;
        m.chrome = chrome;
        ui::draw_menu(fb, m);
        return;
    }
#endif
#if defined(XYF_SETTING_OPTIONS)
    case Screen::settings:
    case Screen::section:
    case Screen::setting: draw_settings(fb, s, chrome); return;
    case Screen::uninstall: draw_uninstall(fb, s, chrome); return;
#else
    case Screen::settings: {                             // the compact title bar
        static ui::ListRow rows[settings::rows] XYF_DATA = {       // xyf_settings.hpp Row, labels
                                                            {"Mod memory", 0, false},
                                                            {"Menu at power-on", 0, false},
                                                            {"USB mode", 0, false},
                                                            {"About", 0, false}};
        rows[settings::row_memory].detail = settings::memory_text(s.memory, s.memory_pending);
        draw_rows(fb, "Settings", rows, settings::rows, s.settings_selected,
                  s.settings_note ? s.settings_note : "PLAY  change   STOP  back", chrome);
        return;
    }
    case Screen::section:
    case Screen::setting:
    case Screen::uninstall: return; // never opened here
#endif
    case Screen::pack:
    case Screen::content:
#if defined(XYF_SETTING_OPTIONS)
        draw_content(fb, s, chrome); // #187
#endif
        return;
    case Screen::changes:
    case Screen::firmware:
    case Screen::base:
#if defined(XYF_SETTING_OPTIONS)
        if (s.screen == Screen::changes) draw_changes(fb, s, chrome); // #187
        else draw_firmware(fb, s, chrome);
#endif
        return;
#if !defined(XYF_SETTING_OPTIONS)
    case Screen::info: {
        // Every slot explicit: a zero-filled tail would compile to memset.
        // The release version as the home page shows it (v0.1.0) and the running image (hello image=).
        const char* version = chrome && chrome->version ? chrome->version : "";
        const char* image = chrome && chrome->image ? chrome->image : "";
        const ui::Message info = {"About",
                                  {"XY Forever", version, image, "Real bootloader: 1.2.1 (never updated)",
                                   "Hold PLAY at power-on to open this menu.", "", "", ""},
                                  5,
                                  "PLAY / STOP  back",
                                  chrome};
        ui::draw_message(fb, info);
        return;
    }
    case Screen::home_empty: ui::draw_home_empty(fb, chrome); return;
#else
    case Screen::info: return; // the offline modes' About
#endif
    }
}
}}
