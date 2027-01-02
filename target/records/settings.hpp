#ifndef XYF_SETTINGS_HPP
#define XYF_SETTINGS_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "../../native/json.hpp"
// Device settings (the Settings page) and the "Ask before USB control" question (usb_menu_entry.cpp asks it).
// Freestanding, header only, pure.
// A sibling of config.json (config.hpp), not part of it: config.json is the pending/saved mod selection
// written only by Save, while a setting changes on its own page.
//
// The record, /yaffs2/xy-forever/settings.json (schema xy-forever.settings, version 1; unknown fields ignored, a missing
// or invalid field its default):
//   "confirm": true|false  Ask before USB control: the first serial command of a connection makes the device ask
//                          whether to trust the computer (usb_menu_entry.cpp); default false. A file that is there
//                          and cannot be read or parsed (a newer one too) reads as true (unreadable).
//   "power_on": "play"|"always"   Menu at power-on: with PLAY held (default) or always
//   "usb": "mtp_serial"|"mtp_only"|"serial"   USB mode in the menu: the menu always starts MTP + serial as
//                          one composite device and never changes it within a boot; the mode turns each on or off in our
//                          own code, live: both (default), MTP (every serial request but hello answers serial_off: no
//                          host tool, no web app) or Serial (MTP operations answer Access_Denied):
// usb_menu_settings.cpp.
//   "saver": "1"|"2"|"5"|"10"|"off"   Screen saver: minutes without a key, knob or USB activity before the menu
//                          gives way to the bouncing mark (saver.hpp), or off; default 1.
//   "workspaces": true|false   Per-firmware workspace swapping: keep workspace.{xy,oxy} per library entry;
//                          default true.
// A higher schema_version is a newer XY Forever's record: it reads as unreadable with newer set (the page says so and
// changes nothing); anything else unreadable: the defaults, but Ask before USB control on. No file: the defaults.
// Replaced as config.json is.
// No record (absent or unreadable): the defaults, confirm on; the simulator and tests seed confirm off.
// Readers: B's menu (usb_menu settings_load, through A) and A at each check of the default (file_boot a_power_on:
// settings.json, else settings.json.old; bounded, read-only), whose answer tells B to open the menu without PLAY.
// settings.set changes any of them over USB (usb_menu_settings.cpp) as a value's knob does, confirm
// included (it lifts the old rule that only the OP-XY's own keys change it: while confirm is on, the computer must be
// allowed first). Only the question itself never takes a host's answer (gate_key). File transfers (MTP, the serial
// file commands) stay open too, but a file written over settings.json is never read back this boot and the next save
// replaces it: settings.set is the way.
namespace xyf { namespace settings {
XYF_SHARED_CONST const char* path = "/yaffs2/xy-forever/settings.json";
XYF_SHARED_CONST const char* old_path = "/yaffs2/xy-forever/settings.json.old";
static const uint32_t max_text = 256;
enum PowerOn : uint32_t { power_play = 0, power_always = 1 };
enum Usb : uint32_t { usb_mtp_serial = 0, usb_mtp_only = 1, usb_serial = 2, usb_modes };
// the screen saver's start, an option index (saver_options; saver_values the record's words, saver_ms the time).
enum Saver : uint32_t { saver_1 = 0, saver_2, saver_5, saver_10, saver_off, saver_modes };
struct Record {
    uint32_t confirm, power_on, usb, newer, saver, workspaces;
};
static inline void defaults(Record& r) {
    r.confirm = 0;
    r.power_on = power_play;
    r.usb = usb_mtp_serial;
    r.newer = 0;
    r.saver = saver_1;
    r.workspaces = 1;
}
// A settings.json that is there and says nothing this build can read: the defaults, but it may have asked to be
// asked, so Ask before USB control stays on.
static inline void unreadable(Record& r) {
    defaults(r);
    r.confirm = 1;
}
XYF_SHARED_CONST const char* saver_values[saver_modes] = {"1", "2", "5", "10", "off"};
XYF_SHARED_CONST const char* usb_values[usb_modes] = {"mtp_serial", "mtp_only", "serial"};
// The idle time before the screen saver starts, 0: never (off).
static inline uint32_t saver_ms(uint32_t s) {
    return s == saver_2 ? 120000u : s == saver_5 ? 300000u : s == saver_10 ? 600000u : s == saver_off ? 0u : 60000u;
}
// The index of value among count words, or fallback.
static inline uint32_t word(const char* value, const char* const* words, uint32_t count, uint32_t fallback) {
    for (uint32_t i = 0; value && i != count; ++i)
        if (xyf_core::json::same(value, words[i])) return i;
    return fallback;
}
// A record over the defaults: only exact values count (an unknown value keeps its default). text: length bytes and one
// more writable byte; the parse writes into it.
static inline void parse(char* text, uint32_t length, Record& r) {
    namespace json = xyf_core::json;
    defaults(r);
    json_t pool[json::small_count];
    const json::Document d = json::parse_in_place(text, length, pool, json::small_count, json::settings_schema);
    if (d.status != json::ok) {
        unreadable(r);
        r.newer = json::schema_version(d) > 1 ? 1u : 0u;
        return;
    }
    bool confirm = false;
    if (json::bool_value(json::get(d.root, "confirm"), confirm)) r.confirm = confirm ? 1u : 0u;
    static const char* const power_values[] = {"play", "always"};
    r.power_on = word(json::text_field(d.root, "power_on"), power_values, 2, power_play);
    r.usb = word(json::text_field(d.root, "usb"), usb_values, usb_modes, usb_mtp_serial);
    r.saver = word(json::text_field(d.root, "saver"), saver_values, saver_modes, saver_1);
    bool workspaces = true;
    if (json::bool_value(json::get(d.root, "workspaces"), workspaces)) r.workspaces = workspaces ? 1u : 0u;
}
// The whole record; bytes, 0 when it does not fit.
static inline uint32_t format(char* out, uint32_t capacity, const Record& r) {
    xyf_core::json::Writer w;
    w.begin(out, capacity, xyf_core::json::settings_schema);
    w.boolean("confirm", r.confirm != 0);
    w.text("power_on", r.power_on == power_always ? "always" : "play");
    w.text("usb", usb_values[r.usb < usb_modes ? r.usb : usb_mtp_serial]);
    w.text("saver", saver_values[r.saver < saver_modes ? r.saver : saver_1]);
    w.boolean("workspaces", r.workspaces != 0);
    return w.end();
}

// The Settings page: one list, knob 1 the row, knob 2 its value; the text beside it says what the value does. A value is
// set at once: B's copy, saved on its own at a quiet moment, quiet_ms after the last change (quick changes: one write),
// or at once when the page is left (usb_menu settings_view: the config job, so settings.json always holds a whole
// record). A power cut before that loses only that change.
// settings.set (usb_menu_settings.cpp) takes the same path as a knob (usb_menu settings_set).
// The page's rows are the settings (their value: setting_value in menu State). After them in the same tables, the rows of the
// Device page, which has the look and the keys of this one: what each opens.
enum Row : uint32_t {
    row_power_on = 0,
    row_usb,
    row_confirm,
    row_saver,
    row_workspaces,
    rows,
    row_bluetooth = rows,
    row_tutorial,
    row_about,
    row_uninstall,
    page_rows
};
XYF_SHARED_CONST const char* row_names[page_rows] = {"menu at power-on", "USB mode",   "ask before control",
                                                     "screen saver",     "workspaces", "bluetooth",
                                                     "tutorial",         "about",      "uninstall"};
// A setting's values in value order (PowerOn; Usb; confirm 0 off, 1 on; Saver; workspaces 0 off, 1 on), and what
// each does (effects); page_effects: what the Device page's rows open.
XYF_SHARED_CONST const char* power_on_options[] = {"play held", "always"};
XYF_SHARED_CONST const char* usb_options[usb_modes] = {"MTP + serial", "MTP", "serial"};
XYF_SHARED_CONST const char* confirm_options[] = {"off", "on"};
XYF_SHARED_CONST const char* saver_options[saver_modes] = {"1 min", "2 min", "5 min", "10 min", "off"};
XYF_SHARED_CONST const char* workspaces_options[] = {"off", "on"};
XYF_SHARED_CONST const char* const* options[rows] = {power_on_options, usb_options, confirm_options, saver_options,
                                                     workspaces_options};
XYF_SHARED_CONST uint8_t option_counts[rows] = {2, usb_modes, 2, saver_modes, 2};
XYF_SHARED_CONST const char* effects[rows][saver_modes] = {
    {"Hold PLAY at power-on to open XY Forever.", "XY Forever opens at every power-on."},
    {"A computer can copy files and take control.", "A computer can only copy files.",
     "A computer can only take control."},
    {"A computer takes control without asking.", "A computer takes control only if you allow it."},
    {"Starts after 1 minute.", "Starts after 2 minutes.", "Starts after 5 minutes.", "Starts after 10 minutes.",
     "The screen stays on."},
    {"Every firmware shares one workspace.", "Each firmware keeps its own workspace."}};
XYF_SHARED_CONST const char* page_effects[page_rows - rows] = {
    "Change the Bluetooth version. Each OP-XY version you add includes one.", "Practice the controls on examples.",
    "The version of XY Forever.", "Removes XY Forever from your OP-XY."};
// Whether it is a switch: two values, off and on.
static inline bool is_switch(uint32_t row) { return row == row_confirm || row == row_workspaces; }
// settings.set's setting (0 power_on, 1 usb, 2 confirm, 3 saver, 4 workspaces: Row from row_power_on) as its
// Row, or rows when there is none or value is not one of its values.
static const uint32_t usb_settings = rows - row_power_on;
static inline uint32_t usb_row(uint32_t setting, uint32_t value) {
    const uint32_t row = setting < usb_settings ? row_power_on + setting : uint32_t(rows);
    return row < rows && value < option_counts[row] ? row : uint32_t(rows);
}
static inline const char* option_text(uint32_t row, uint32_t value) {
    return row < rows && value < option_counts[row] ? options[row][value] : "";
}
static inline const char* effect(uint32_t row, uint32_t value) {
    if (row >= rows) return row < page_rows ? page_effects[row - rows] : "";
    return value < option_counts[row] ? effects[row][value] : "";
}
static inline const char* power_on_text(uint32_t p) { return power_on_options[p == power_always ? 1 : 0]; }
// The pages' notes, and the lines about a save (quiet_ms after the last change, as mods_io.hpp quiet_ms).
static const uint32_t quiet_ms = 1000;
XYF_SHARED_CONST const char* note_newer = "The settings are from a newer XY Forever.";
XYF_SHARED_CONST const char* note_loading = "Settings are still being read.";
XYF_SHARED_CONST const char* note_saved = "Settings saved."; // the save's end, never shown (the menu log's line)
XYF_SHARED_CONST const char* note_failed = "Settings not saved: change the value again.";
XYF_SHARED_CONST const char* note_link = "Settings not saved: storage doesn't answer.";

// The question (usb_menu_entry.cpp): "Let this computer control your OP-XY?"; m4 = yes,
// m1 = no, with no time limit. No key counts until the question has been on the display for gate_ms: one that comes before was
// meant for the page it covered. Only a real key event answers: an injected one (the host's diag.key) is ignored, so the
// host can never answer for the user.
static const uint32_t key_m1 = 6, key_m4 = 9;           // menu.hpp Key (key_track1, key_track1 + 3)
// the question's texts: only what the answer needs (Settings turns the question off)
XYF_SHARED_CONST const char* ask_title = "Let this computer control your OP-XY?";
XYF_SHARED_CONST const char* ask_line = "It can change everything in XY Forever until you unplug it.";
XYF_SHARED_CONST const char* ask_no = "refuse";
XYF_SHARED_CONST const char* ask_yes = "allow";
// A key event carries no time: the poll that brings a press only says that it was made since the poll before. So a press
// answers only when the poll before it already came gate_ms after the question's picture was whole on the display. The
// ones before are dropped. (Home after the tutorial has a Gate of its own: key_ui_keys.ipp home_gate.)
// unseen: no picture of it was sent; sending: the first is on its way; settling: it is on the display, since when.
enum Answer : uint32_t { pending = 0, yes = 1, no = 2, idle = 4, unseen = 5, sending = 6, settling = 7 };
static const uint32_t gate_ms = 400;
struct Gate {
    uint32_t state, since;
};
static inline void gate_clear(Gate& g) { g.state = idle; }
static inline void gate_open(Gate& g) { g.state = unseen; }
// A picture of the question is on its way now: the first, or a later one, which starts only once the first has ended.
static inline void gate_sent(Gate& g, uint32_t now) {
    if (g.state == sending) {
        g.state = settling;
        g.since = now;
    }
    if (g.state == unseen) g.state = sending;
}
// Right before a key poll (runs: a picture is still on its way): whether the keys of the polls after this one count.
static inline bool gate_settled(Gate& g, bool runs, uint32_t now) {
    if (g.state == sending && !runs) {
        g.state = settling;
        g.since = now;
    }
    return g.state == settling && now - g.since >= gate_ms;
}
// Right after that poll.
static inline void gate_ask(Gate& g) {
    if (g.state == settling) g.state = pending;
}
static inline void gate_key(Gate& g, uint32_t key, uint32_t pressed, bool injected) {
    if (g.state != pending || injected || !pressed) return;
    if (key == key_m4) g.state = yes;
    else if (key == key_m1) g.state = no;
}
}}
#endif
