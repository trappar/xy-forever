#include "xyf_menu_view.hpp"
#include "ui_frame.hpp"
#include "ui_pages.hpp"
#include "ui_screens.hpp"
#include "xyf_settings.hpp"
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
    list.large = true;
    ui::draw_list(fb, list);
}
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
// The firmware as the prototype names it: its name, then its version ("OP-XY 1.2.1"); home's and About's.
char firmware_buf[96] XYF_DATA = "";
const char* firmware_text(char (&out)[96], const catalog::Item& f) {
    uint32_t at = 0;
    for (uint32_t i = 0; i != sizeof(f.name) && f.name[i]; ++i) out[at++] = f.name[i];
    if (f.version[0]) out[at++] = ' ';
    for (uint32_t i = 0; i != sizeof(f.version) && f.version[i]; ++i) out[at++] = f.version[i];
    out[at] = 0;
    return out;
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
// #187: home in the redesigned frame. Its rows and their read-only values, the orange dots of what the next boot
// changes, the changes count; m4 boots, SHIFT + m4 the safe boot (or Restore, in safe mode).
void draw_home(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    static char packs_text[16] XYF_DATA = "", mods_text[16] XYF_DATA = "";
    static ui::Cell names[main_items] XYF_DATA = {}, values[main_items] XYF_DATA = {};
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
                const catalog::Item* f = s.firmware;
                if (!f && s.catalog && s.catalog->default_index < s.catalog->count)
                    f = &s.catalog->items[s.catalog->default_index];
                if (f) values[i].text = firmware_text(firmware_buf, *f);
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
    columns[0].cells = names;
    columns[0].count = n;
    columns[0].selected = home_index(s, rows, n);
    columns[0].list = true;
    columns[1].cells = values;
    columns[1].count = n;
    columns[1].selected = columns[0].selected;
    columns[1].list = false;
    ui::Frame f;                                       // field by field: no memset in the cold build
    f.title = 0;
    f.detail = s.no_firmware ? "no firmware to boot" : storage_detail(s.storage);
    f.detail_bad = s.no_firmware || s.storage == storage_unavailable;
    f.meter_used = f.meter_total = 0;
    f.shift = s.shift_held;
    f.columns = columns;
    f.column_count = 2;
    f.empty = 0;
    const char* note = main_note(s);
    f.line = s.note ? s.note : status && *status ? status : note;
    f.foot = s.no_firmware                    ? "copy an official op-xy .tfw to xy-forever/inbox/ over usb." :
             s.storage == storage_unavailable ? hint_unavailable :
                                                0;
    const bool can = !s.no_firmware && !down;
    f.labels[0] = f.labels[1] = f.labels[2] = "";
    if (s.shift_held) f.labels[3] = can && s.safe_label ? (s.safe_restore ? "restore mods" : "safe boot") : "";
    else f.labels[3] = !can ? "" : s.undo_offer ? "undo" : s.safe_restore ? "boot safe" : "boot";
    f.lit = s.shift_held ? 15u : 8u;
    f.chrome = chrome;
    ui::draw_frame(fb, f);
}
// #187: the Settings pages: Settings (section . setting . value), a section's own (setting . value) and a setting's
// own (every value; the line under them says what the selected one does). Mod memory's dot while the next boot builds
// it: on its section, its row and its value. About's facts are read-only values.
void draw_settings(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    static ui::Cell sections[settings::sections] XYF_DATA = {}, names[settings::saver_modes] XYF_DATA = {},
                                                 values[settings::saver_modes] XYF_DATA = {};
    const uint32_t section = s.settings_section, row = settings_row(s);
    const bool memory_dot = s.memory_pending;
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
            for (uint32_t i = 0; i != settings::sections; ++i) {
                sections[i].text = settings::section_names[i];
                sections[i].flags = i == settings::section_mods && memory_dot ? ui::cell_dot : 0u;
                sections[i].count = 0;
            }
            columns[0].cells = sections;
            columns[0].count = settings::sections;
            columns[0].selected = section;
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
                const catalog::Item* fw = s.firmware;
                if (!fw && s.catalog && s.catalog->default_index < s.catalog->count)
                    fw = &s.catalog->items[s.catalog->default_index];
                v = fw ? firmware_text(firmware_buf, *fw) : "none";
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
    f.labels[3] = s.setup ? "done" : "";
    f.lit = s.setup ? 8u : 0u;
    f.chrome = chrome;
    ui::draw_frame(fb, f);
}
// #187: Content (pack . on/off, the disk free after the next boot in the header) and a pack's own page (its facts as one
// list, only on/off turnable). A pack not made for this firmware is grey and shows "-"; an orange dot where the next boot
// changes it. Holding m4 on the list shows the hold band over the page.
char* put(char* at, const char* end, const char* s) {
    while (s && *s && at < end) *at++ = *s++;
    return at;
}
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
        const bool on = (pf & pf_on) != 0, here = on || !(pf & pf_unavailable);
        if (!on && here) all = false;
        names[i].text = page ? facts[i] : s.pack_names[i];
        names[i].flags = (pf & pf_changes) && (!page || !i) ? ui::cell_dot : 0u;
        if (!page && !here) names[i].flags |= ui::cell_dim;
        names[i].count = values[i].count = 0;
        values[i].text = page && i ? (s.pack_facts ? s.pack_facts[i - 1] : "") : on ? "on" : here ? "off" : "-";
        values[i].flags = page && i ? (i == 2 && !here ? ui::cell_accent : 0u) :
                          here      ? ui::cell_turnable :
                                      ui::cell_dim;
    }
    ui::Column columns[2];
    columns[0].cells = names;
    columns[0].count = count;
    columns[0].selected = page ? s.pack_fact : s.pack_selected;
    columns[0].list = true;
    columns[1].cells = values;
    columns[1].count = count;
    columns[1].selected = columns[0].selected;
    columns[1].list = false;
    ui::Frame f; // field by field: no memset in the cold build
    f.title = page ? s.pack_names[s.pack_selected] : "content";
    f.detail = page ? 0 : s.disk_text;
    f.detail_bad = s.disk_short;
    f.meter_used = f.meter_total = 0;
    f.shift = s.shift_held;
    f.columns = columns;
    f.column_count = 2;
    f.empty = s.pack_ready ? "no content packs yet" : "reading";
    f.line = s.pack_result ? s.pack_result : s.pack_note ? s.pack_note : s.refusal_disk;
    f.foot = s.pack_ready && !count ? "copy a pack's .tfw to xy-forever/inbox/ over usb, or use the web app." : 0;
    const bool list = !page && count;
    f.labels[0] = s.shift_held ? "" : "back";
    f.labels[1] = "";
    f.labels[2] = s.shift_held && list ? (all ? "all off" : "all on") : "";
    f.labels[3] = !s.shift_held && list && pack_deletable(s) ? "delete" : "";
    f.lit = s.shift_held ? 15u : 0u;
    f.chrome = chrome;
    ui::draw_frame(fb, f);
    if (!s.pack_hold || !list || s.pack_selected >= s.pack_count) return; // (a rescan: no rows yet)
    char title[48], sub[64];
    char* at = put(title, title + sizeof(title) - 2, "DELETE ");
    for (const char* n = s.pack_names[s.pack_selected]; *n && at < title + sizeof(title) - 2; ++n)
        *at++ = *n >= 'a' && *n <= 'z' ? char(*n - 32) : *n;
    *at++ = '?';
    *at = 0;
    at = put(sub, sub + sizeof(sub) - 1, s.pack_frees ? "frees " : "its space is freed");
    at = put(at, sub + sizeof(sub) - 1, s.pack_frees);
    *put(at, sub + sizeof(sub) - 1, " at the next boot. keep holding.") = 0;
    ui::draw_hold(fb, title, sub, "delete", s.hold_fill, hold_steps);
}
#endif
}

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
    case Screen::setting: return; // never opened here
#endif
    case Screen::pack:
    case Screen::content:
#if defined(XYF_SETTING_OPTIONS)
        draw_content(fb, s, chrome); // #187
#endif
        return;
    case Screen::changes: {                              // #293: a row per change, its new value; PLAY undoes it
#if defined(XYF_SETTING_OPTIONS)
        static ui::ListRow rows[40] XYF_DATA = {};       // xyf_changes.hpp max_rows
        const uint32_t count = s.changes_shown < 40 ? s.changes_shown : 40;
        for (uint32_t i = 0; i != count; ++i) {
            rows[i].title = s.change_titles[i];
            rows[i].detail = s.change_values[i];
            rows[i].marked = true;
        }
        const char* hint = s.changes_note ? s.changes_note :
                           !count         ? "Nothing to change: the next boot starts as it is.   STOP back" :
                           s.safe_restore ? "PLAY undo   STOP back   Mod changes wait for Restore." :
                                            "PLAY undo   STOP back";
        draw_rows(fb, "Changes", rows, count, s.changes_selected, hint, chrome);
#endif
        return;
    }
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
