#ifndef XYF_SETTINGS_HPP
#define XYF_SETTINGS_HPP
#include <stdint.h>
#include "../native/json.hpp"
// Device settings (the Settings page) and the "Ask before USB control" question (#65: usb_service_trust.ipp asks it).
// Freestanding, header only, pure.
// A sibling of config.json (xyf_config.hpp), not part of it: config.json is the pending/saved mod selection
// written only by Save, while a setting changes on its own page.
//
// The record, /yaffs2/xy-forever/settings.json (schema xy-forever.settings, version 1; unknown fields ignored, a missing
// or invalid field its default):
//   "confirm": true|false  Ask before USB control (#65): the first serial command of a connection makes the device ask
//                          whether to trust the computer (usb_service_trust.ipp)
//   "power_on": "play"|"always"   Menu at power-on (#21): with PLAY held (default) or always
//   "usb": "mtp_serial"|"mtp_only"|"serial"   USB mode in the menu (#21, #191): the menu always starts MTP + serial as
//                          one composite device and never changes it within a boot; the mode turns each on or off in our
//                          own code, live: both (default), MTP (every serial request but hello answers serial_off: no
//                          host tool, no web app) or Serial (MTP operations answer Access_Denied): usb_service_settings.ipp.
//   "saver": "1"|"2"|"5"|"10"|"off"   Screen saver (#315): minutes without a key, knob or USB activity before the menu
//                          gives way to the bouncing mark (xyf_saver.hpp), or off; default 1.
//   "workspaces": true|false   Per-firmware workspace swapping (#508): keep workspace.{xy,oxy} per library entry;
//                          default true.
// A higher schema_version is a newer XY Forever's record: it reads as the defaults with newer set (the page says so and
// changes nothing); anything else unreadable: the defaults.
// Replaced as config.json is: settings.json.part, settings.json -> settings.json.old, .part -> settings.json, old removed.
// No record (absent or unreadable): the defaults, confirm on (#56); the simulator and tests seed confirm off.
// Readers: B's menu (usb_service settings_load, through A) and A at each check of the default (file_boot a_power_on:
// settings.json, else settings.json.old; bounded, read-only), whose answer tells B to open the menu without PLAY.
// #516: settings.set changes any of them over USB (usb_service_settings_cmd.ipp) as a value's knob does, confirm
// included (it lifts #65's rule that only the OP-XY's own keys change it: while confirm is on, the computer must be
// allowed first). Only the question itself never takes a host's answer (gate_key). File transfers (MTP, the serial
// file commands) stay open too, but a file written over settings.json is never read back this boot and the next save
// replaces it: settings.set is the way.
namespace xyf { namespace settings {
static const char path[] = "/yaffs2/xy-forever/settings.json";
static const char old_path[] = "/yaffs2/xy-forever/settings.json.old";
static const char part_path[] = "/yaffs2/xy-forever/settings.json.part";
static const uint32_t max_text = 256;
enum PowerOn : uint32_t { power_play = 0, power_always = 1 };
enum Usb : uint32_t { usb_mtp_serial = 0, usb_mtp_only = 1, usb_serial = 2, usb_modes };
// #315: the screen saver's start, an option index (saver_options; saver_values the record's words, saver_ms the time).
enum Saver : uint32_t { saver_1 = 0, saver_2, saver_5, saver_10, saver_off, saver_modes };
struct Record {
    uint32_t confirm, power_on, usb, newer, saver, workspaces;
};
static inline void defaults(Record& r) {
    r.confirm = 1;
    r.power_on = power_play;
    r.usb = usb_mtp_serial;
    r.newer = 0;
    r.saver = saver_1;
    r.workspaces = 1;
}
static const char* const saver_values[saver_modes] = {"1", "2", "5", "10", "off"};
static const char* const usb_values[usb_modes] = {"mtp_serial", "mtp_only", "serial"};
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
        r.newer = json::schema_version(d) > 1 ? 1u : 0u;
        return;
    }
    bool confirm = true;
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

// The Settings pages (#187): section . setting . value (xyf_menu Screen::settings; knob n turns column n), a
// section's own page (setting . value) and a setting's own page (every value, and one line on what the selected one
// does). A value's knob sets it at once: #191, B's copy, saved on its own at a quiet moment, quiet_ms after the last
// change (quick changes: one write), or at once when the pages are left (usb_service settings_view: the config job, so
// settings.json or its .old always holds a whole record). A power cut before that loses only that change.
// Mod memory is part of the saved configuration (config.json memory, xyf_config.hpp), not of this record: saved as the
// Mods page's toggles (#197, xyf_mods_io memory_flip) and built at the next boot, so it carries the orange dot until
// then. #516: settings.set (usb_service_settings_cmd.ipp) takes the same path as a knob (usb_service settings_set).
// The offline stage-2 modes (XYF_SMALL_CRC: no settings.json, no USB service) keep the old page: Mod memory and the
// rest as rows, then About (xyf_menu.cpp).
enum Memory : uint32_t { memory_reading = 0, memory_unavailable, memory_standard, memory_expanded };
#if !defined(XYF_SMALL_CRC)
// A setting (its value: setting_value in xyf_menu State), then About's facts (read-only), then About's last row,
// Uninstall (#318): no value; its own page (xyf_menu Screen::uninstall) confirms with a held m4.
enum Row : uint32_t {
    row_memory = 0,
    row_power_on,
    row_usb,
    row_confirm,
    row_saver,
    row_workspaces,
    rows,
    info_version = rows,
    info_image,
    info_bootloader,
    info_firmware,
    row_uninstall,
    infos
};
enum Section : uint32_t { section_startup = 0, section_usb, section_screen, section_mods, section_about, sections };
static const char* const section_names[sections] = {"start-up", "USB", "screen", "mods", "about"};
// Each section's rows in page order: order[section_first[s]] up to order[section_first[s + 1]].
static const uint8_t order[infos] = {row_power_on,    row_workspaces, row_usb,      row_confirm,
                                     row_saver,       row_memory,     info_version, info_image,
                                     info_bootloader, info_firmware,  row_uninstall};
static const uint8_t section_first[sections + 1] = {0, 2, 4, 5, 6, infos};
static const char* const row_names[infos] = {"mod memory",   "menu at power-on", "USB mode",   "ask before control",
                                             "screen saver", "workspaces",       "XY Forever", "image",
                                             "bootloader",   "firmware",         "uninstall"};
// A setting's values in value order (Memory - memory_standard; PowerOn; Usb; confirm 0 off, 1 on; Saver; workspaces
// 0 off, 1 on), and the line on what each does. Mod memory: the base's reserved region, 2 MiB (reserved_bytes
// 0x200000, mod_known_bases.inc), or its 4 MiB layout.
static const char* const memory_options[] = {"2 MiB", "4 MiB"};
static const char* const power_on_options[] = {"play held", "always"};
static const char* const usb_options[usb_modes] = {"MTP + serial", "MTP", "serial"};
static const char* const confirm_options[] = {"off", "on"};
static const char* const saver_options[saver_modes] = {"1 min", "2 min", "5 min", "10 min", "off"};
static const char* const workspaces_options[] = {"off", "on"};
static const char* const* const options[rows] = {memory_options,  power_on_options, usb_options,
                                                 confirm_options, saver_options,    workspaces_options};
static const uint8_t option_counts[rows] = {2, 2, usb_modes, 2, saver_modes, 2};
static const char* const effects[rows][saver_modes] = {
    {"mods get 2 MiB, from the next boot.", "mods get 4 MiB (experimental), from the next boot."},
    {"the OS starts; hold PLAY at power-on for this menu.", "this menu opens at every power-on."},
    {"files and control over USB.", "files only: no web app or host tools.", "control only: no file transfers."},
    {"a computer takes control without asking.", "the OP-XY asks before a computer takes control."},
    {"the saver starts after 1 minute idle.", "the saver starts after 2 minutes idle.",
     "the saver starts after 5 minutes idle.", "the saver starts after 10 minutes idle.",
     "no screen saver: the screen stays on."},
    {"all firmwares share one workspace.", "each firmware keeps its own workspace."}};
// #516: settings.set's setting (0 power_on, 1 usb, 2 confirm, 3 saver, 4 workspaces: Row from row_power_on) as its
// Row, or rows when there is none or value is not one of its values.
static const uint32_t usb_settings = rows - row_power_on;
static inline uint32_t usb_row(uint32_t setting, uint32_t value) {
    const uint32_t row = setting < usb_settings ? row_power_on + setting : uint32_t(rows);
    return row < rows && value < option_counts[row] ? row : uint32_t(rows);
}
static inline uint32_t section_rows(uint32_t s) { return s < sections ? section_first[s + 1] - section_first[s] : 0; }
// Row i of section s (a Row or an info_ value).
static inline uint32_t section_row(uint32_t s, uint32_t i) { return order[section_first[s] + i]; }
static inline const char* option_text(uint32_t row, uint32_t value) {
    return row < rows && value < option_counts[row] ? options[row][value] : "";
}
static inline const char* effect(uint32_t row, uint32_t value) {
    return row < rows && value < option_counts[row] ? effects[row][value] : "";
}
static inline const char* power_on_text(uint32_t p) { return power_on_options[p == power_always ? 1 : 0]; }
#else
enum Row : uint32_t { row_memory = 0, row_power_on, row_usb, row_about, rows };
#endif
// Mod memory as the old page and the simulator's log say it (pending: ": applied when you boot").
static inline const char* memory_text(uint32_t memory, bool pending) {
    if (memory == memory_reading) return "Checking...";
    if (memory == memory_unavailable) return "Not available";
    if (memory == memory_expanded)
        return pending ? "4 MiB (experimental): applied when you boot" : "4 MiB (experimental)";
    return pending ? "2 MiB: applied when you boot" : "2 MiB";
}
// The pages' notes, and the lines about a save (#191: quiet_ms after the last change, as xyf_mods_io.hpp quiet_ms).
static const uint32_t quiet_ms = 1000;
static const char note_newer[] = "settings.json is from a newer XY Forever: kept unchanged.";
static const char note_loading[] = "Settings are still being read.";
static const char note_saved[] = "Settings saved."; // #413: the save's end, never shown (the menu log's line)
static const char note_failed[] = "Settings not saved: change the value again, or leave Settings, to try again.";
static const char note_link[] = "Settings not saved: storage link lost.";

// The question (#65, usb_service_trust.ipp): "Allow this computer to control your OP-XY?"; #187: its band, m4 = yes,
// m1 = no, with no time limit. Only a real key event answers: an injected one (the host's diag.key) is ignored, so the
// host can never answer for the user.
static const uint32_t key_m1 = 6, key_m4 = 9;           // xyf_menu.hpp Key (key_track1, key_track1 + 3)
// #418: the question band's texts: only what the answer needs (Settings > USB turns the question off)
static const char ask_title[] = "allow this computer?", ask_line[] = "it can control your OP-XY until you unplug it",
                  ask_no[] = "don't allow", ask_yes[] = "allow";
enum Answer : uint32_t { pending = 0, yes = 1, no = 2, idle = 4 };
struct Gate {
    uint32_t state;
};
static inline void gate_clear(Gate& g) { g.state = idle; }
static inline void gate_open(Gate& g) { g.state = pending; }
static inline void gate_key(Gate& g, uint32_t key, uint32_t pressed, bool injected) {
    if (g.state != pending || injected || !pressed) return;
    if (key == key_m4) g.state = yes;
    else if (key == key_m1) g.state = no;
}
}}
#endif
