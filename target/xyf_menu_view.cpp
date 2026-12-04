#include "xyf_menu_view.hpp"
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
const char* const hint_main = "- / +  choose      PLAY  select";
const char* const hint_unavailable = "Turn the OP-XY off and on. If it stays, hold COM at power-on.";   // 193
// A large list drawn: its fields assigned one by one (an aggregate of ui::List's size is zeroed with memset first,
// which the cold build has not).
void draw_rows(uint16_t* fb, const char* heading, const ui::ListRow* rows, uint32_t count, uint32_t selected,
               const char* hint, const ui::Chrome* chrome, const char* subtitle) {
    ui::List list;
    list.heading = heading;
    list.rows = rows;
    list.count = count;
    list.selected = selected;
    list.hint = hint;
    list.chrome = chrome;
    list.large = true;
    list.subtitle = subtitle;
    ui::draw_list(fb, list);
}
}

void draw(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    switch (s.screen) {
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
    case Screen::settings: {                             // the compact title bar
#if defined(XYF_SETTING_OPTIONS)
        static ui::ListRow rows[settings::rows] XYF_DATA = {
            // xyf_settings.hpp Row, labels
            {"Mod memory", 0, false},   {"Menu at power-on", 0, false},
            {"USB mode", 0, false},     {"Ask before USB control", 0, false},
            {"Screen saver", 0, false}, {"About", 0, false}};
        rows[settings::row_memory].detail = settings::memory_text(s.memory, false);   // pending: marked
        rows[settings::row_power_on].detail = s.power_on_text;     // #21: 0 (blank) without settings.txt
        rows[settings::row_usb].detail = s.usb_text;               // (About: none; its page has the version)
        rows[settings::row_confirm].detail = s.confirm_text;       // #65
        rows[settings::row_saver].detail = s.saver_text;           // #315
        const uint32_t marked = s.settings_marked | (s.memory_pending ? 1u << settings::row_memory : 0u);
        for (uint32_t i = 0; i != settings::rows; ++i) rows[i].marked = marked >> i & 1u;
        // The line: a note, else what a marked value (accent) means: #191, a pick not written yet (saved on its own).
        const char* hint = s.settings_marked ? "Saving...   STOP  back" : "PLAY  change   STOP  back";   // #293: Mod
                                                                    // memory's mark is the changes list's
#else
        static ui::ListRow rows[settings::rows] XYF_DATA = {       // xyf_settings.hpp Row, labels
                                                            {"Mod memory", 0, false},
                                                            {"Menu at power-on", 0, false},
                                                            {"USB mode", 0, false},
                                                            {"About", 0, false}};
        rows[settings::row_memory].detail = settings::memory_text(s.memory, s.memory_pending);
        const char* const hint = "PLAY  change   STOP  back";
#endif
        draw_rows(fb, "Settings", rows, settings::rows, s.settings_selected, s.settings_note ? s.settings_note : hint,
                  chrome, 0);
        return;
    }
    case Screen::pack:                                   // #292: a pack's facts, the on/off row selected
    case Screen::content: {                              // #292: pack . on/off, the free disk after the next boot
#if defined(XYF_SETTING_OPTIONS)
        if (s.screen == Screen::pack && s.pack_selected < s.pack_count && s.pack_flags) {   // (else: being read)
            const uint8_t f = s.pack_flags[s.pack_selected];
            const char* const* facts = s.pack_facts;
            static ui::ListRow rows[5] XYF_DATA = {{"On", "", false},
                                                   {"Size", "", false},
                                                   {"Runs on", "", false},
                                                   {"Version", "", false},
                                                   {"By", "", false}};   // (no memset)
            rows[0].detail = (f & pf_on) ? "on" : (f & pf_unavailable) ? "unavailable" : "off";
            for (uint32_t i = 0; i != pack_facts_count; ++i) rows[i + 1].detail = facts ? facts[i] : "";
            const char* hint = s.pack_result ? s.pack_result :
                               (f & pf_unavailable) && !(f & pf_on) ?
                                               "Not made for this firmware.   - / + next   STOP back" :
                                               "PLAY on/off   - / + next   STOP back";
            draw_rows(fb, s.pack_names[s.pack_selected], rows, 5, 0, hint, chrome, 0);
            return;
        }
        if (s.pack_confirm && s.pack_selected < s.pack_count) {
            ui::Confirm dialog;                       // assign fields to keep the cold build free of memset
            dialog.heading = "Delete sound pack?";
            dialog.lines[0] = s.pack_names[s.pack_selected];
            dialog.lines[1] = "Its space is freed at the next boot.";   // #290
            dialog.lines[2] = dialog.lines[3] = "";
            dialog.count = 2;
            dialog.cancel = "Cancel";
            dialog.accept = "Delete";
            dialog.accept_selected = s.confirm_accept;
            dialog.chrome = chrome;
            ui::draw_confirm(fb, dialog);
            return;
        }
        static ui::ListRow rows[max_packs] XYF_DATA = {};
        const uint32_t count = s.pack_count < max_packs ? s.pack_count : max_packs;
        for (uint32_t i = 0; i != count; ++i) {
            const uint8_t f = s.pack_flags[i];
            rows[i].title = s.pack_names[i];
            rows[i].detail = (f & pf_on) ? "on" : (f & pf_unavailable) ? "unavailable" : "off";
            rows[i].marked = (f & pf_changes) != 0;   // the next boot changes it
        }
        const char* hint = s.pack_result     ? s.pack_result :
                           s.pack_note       ? s.pack_note :
                           !count            ? "Copy a pack's .tfw to xy-forever/inbox/ over USB.   STOP back" :
                           pack_deletable(s) ? "K1 open  PLAY on/off  SHIFT+PLAY all  SHIFT+M4 delete  STOP back" :
                                               "K1 open  PLAY on/off  SHIFT+PLAY all  STOP back";
        draw_rows(fb, "Content", rows, count, s.pack_selected, hint, chrome, s.disk_text);
#endif
        return;
    }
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
        draw_rows(fb, "Changes", rows, count, s.changes_selected, hint, chrome, 0);
#endif
        return;
    }
    case Screen::options: {                              // #21: a setting's options, the one in effect marked
#if defined(XYF_SETTING_OPTIONS)
        static ui::ListRow rows[max_options] XYF_DATA = {};
        for (uint32_t i = 0; i != s.option_count; ++i) {
            rows[i].title = s.options[i];
            rows[i].detail = i == s.option_current ? "current" : 0;
            rows[i].marked = false;
        }
        draw_rows(fb, settings::label(s.settings_selected), rows, s.option_count, s.option_selected,
                  "- / +  choose   PLAY  pick   STOP  back", chrome, 0);
#endif
        return;
    }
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
    }
}
}}
