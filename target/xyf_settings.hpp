#ifndef XYF_SETTINGS_HPP
#define XYF_SETTINGS_HPP
#include <stdint.h>
// Device settings (the Settings page) and the "Ask before USB control" question (#65: usb_service_trust.ipp asks it).
// Freestanding, header only, pure.
// A sibling of config.txt (xyf_config.hpp), not part of it: config.txt is the pending/saved mod selection
// written only by Save (its mods= line last), while a setting changes on its own page.
//
// The record, /yaffs2/xy-forever/settings.txt (key=value lines, LF; unknown keys ignored, a missing key its default):
//   format=1
//   confirm=0|1            Ask before USB control (#65; the key keeps its first name): the first serial command of a
//                          connection makes the device ask whether to trust the computer (usb_service_trust.ipp)
//   power_on=play|always   Menu at power-on (#21): with PLAY held (default) or always
//   usb=mtp_serial|mtp_only|serial   USB mode in the menu (#21, #191): the menu always starts MTP + serial as one
//                          composite device and never changes it within a boot; the mode turns each on or off in our own
//                          code, live: both (default), MTP (every serial request but hello answers serial_off: no host
//                          tool, no web app) or Serial (MTP operations answer Access_Denied): usb_service_settings.ipp.
//                          usb=mtp (written before MTP alone existed) reads as mtp_serial; anything else: the default.
//   saver=1|2|5|10|off     Screen saver (#315): minutes without a key, knob or USB activity before the menu gives way
//                          to the bouncing mark (xyf_saver.hpp), or off; default 1. Anything else: the default.
// (The demo "knob=normal|reversed" left; a record that still has it reads as before, the key ignored.)
// format: 1 (or none: a record before the key) reads; a higher number is a newer XY Forever's record: it reads as
// the defaults with newer set (the page says so and changes nothing); anything else: the defaults.
// Replaced as config.txt is: settings.txt.part, settings.txt -> settings.old, .part -> settings.txt, old removed.
// No record (absent or unreadable): the defaults, confirm=1 (#56: on); the simulator and tests seed confirm=0.
// Readers: B's menu (usb_service settings_load, through A) and A at each check of the default (file_boot a_power_on:
// settings.txt, else settings.old; bounded, read-only), whose answer tells B to open the menu without PLAY.
// No USB command changes the confirm setting, only the Settings row with the OP-XY's own keys (injected keys may not:
// usb_service settings_set). File transfers (MTP, the serial file commands) stay open: they may replace or delete
// settings.txt like any file (the question covers serial commands, not files).
namespace xyf { namespace settings {
static const char path[] = "/yaffs2/xy-forever/settings.txt";
static const char old_path[] = "/yaffs2/xy-forever/settings.old";
static const char part_path[] = "/yaffs2/xy-forever/settings.txt.part";
static const uint32_t max_text = 256, version = 1;
enum PowerOn : uint32_t { power_play = 0, power_always = 1 };
enum Usb : uint32_t { usb_mtp_serial = 0, usb_mtp_only = 1, usb_serial = 2, usb_modes };
// #315: the screen saver's start, an option index (saver_options; saver_values the record's words, saver_ms the time).
enum Saver : uint32_t { saver_1 = 0, saver_2, saver_5, saver_10, saver_off, saver_modes };
struct Record {
    uint32_t confirm, power_on, usb, newer, saver;
};
static inline void defaults(Record& r) {
    r.confirm = 1;
    r.power_on = power_play;
    r.usb = usb_mtp_serial;
    r.newer = 0;
    r.saver = saver_1;
}
static const char* const saver_values[saver_modes] = {"1", "2", "5", "10", "off"};
// The idle time before the screen saver starts, 0: never (off).
static inline uint32_t saver_ms(uint32_t s) {
    return s == saver_2 ? 120000u : s == saver_5 ? 300000u : s == saver_10 ? 600000u : s == saver_off ? 0u : 60000u;
}
static inline bool equal(const char* v, uint32_t n, const char* s) {
    uint32_t i = 0;
    for (; i != n && s[i] && v[i] == s[i]; ++i) {}
    return i == n && !s[i];
}
// The value of key on its own line (key=value), or 0; length in n.
static inline const char* value(const char* t, uint32_t length, const char* key, uint32_t& n) {
    for (uint32_t at = 0; at < length;) {
        uint32_t k = 0;
        while (key[k] && at + k < length && t[at + k] == key[k]) ++k;
        uint32_t end = at;
        while (end < length && t[end] != '\n') ++end;
        if (!key[k] && at + k < length && t[at + k] == '=') {
            n = end - at - k - 1;
            return t + at + k + 1;
        }
        at = end + 1;
    }
    n = 0;
    return 0;
}
// A format value above version (decimal digits, at most 9: no overflow).
static inline bool newer_format(const char* v, uint32_t n) {
    if (!n || n > 9) return false;
    uint32_t number = 0;
    for (uint32_t i = 0; i != n; ++i) {
        if (v[i] < '0' || v[i] > '9') return false;
        number = number * 10 + uint32_t(v[i] - '0');
    }
    return number > version;
}
// A record's text over the defaults: only exact values count (confirm=0 turns it off; anything else keeps it on;
// an unknown power_on or usb value keeps its default).
static inline void parse(const char* t, uint32_t length, Record& r) {
    defaults(r);
    uint32_t n = 0;
    const char* v = value(t, length, "format", n);
    if (v && !equal(v, n, "1")) {
        r.newer = newer_format(v, n) ? 1u : 0u;
        return;
    }
    v = value(t, length, "confirm", n);
    if (v && equal(v, n, "0")) r.confirm = 0;
    v = value(t, length, "power_on", n);
    if (v && equal(v, n, "always")) r.power_on = power_always;
    v = value(t, length, "usb", n);
    if (v && equal(v, n, "serial")) r.usb = usb_serial;
    else if (v && equal(v, n, "mtp_only")) r.usb = usb_mtp_only;
    v = value(t, length, "saver", n);
    for (uint32_t s = 0; v && s != saver_modes; ++s)
        if (equal(v, n, saver_values[s])) r.saver = s;
}
static inline const char* usb_value(uint32_t u) {
    return u == usb_serial ? "serial" : u == usb_mtp_only ? "mtp_only" : "mtp_serial";
}
// The whole record; bytes, 0 when it does not fit.
static inline uint32_t format(char* out, uint32_t capacity, const Record& r) {
    const char* parts[] = {"format=1\nconfirm=",
                           r.confirm ? "1" : "0",
                           "\npower_on=",
                           r.power_on == power_always ? "always" : "play",
                           "\nusb=",
                           usb_value(r.usb),
                           "\nsaver=",
                           saver_values[r.saver < saver_modes ? r.saver : saver_1],
                           "\n"};
    uint32_t n = 0;
    for (uint32_t p = 0; p != sizeof(parts) / sizeof(parts[0]); ++p)
        for (const char* s = parts[p]; *s; ++s) {
            if (n == capacity) return 0;
            out[n++] = *s;
        }
    return n;
}

// The Settings pages (#187): section . setting . value (xyf_menu Screen::settings; knob n turns column n), a
// section's own page (setting . value) and a setting's own page (every value, and one line on what the selected one
// does). A value's knob sets it at once: #191, B's copy, saved on its own at a quiet moment, quiet_ms after the last
// change (quick changes: one write), or at once when the pages are left (usb_service settings_view: the config job, so
// settings.txt or settings.old always holds a whole record). A power cut before that loses only that change.
// Mod memory is part of the saved configuration (config.txt memory=, xyf_config.hpp), not of this record: saved as the
// Mods page's toggles (#197, xyf_mods_io memory_flip) and built at the next boot, so it carries the orange dot until
// then. #65: Ask before USB control changes only with the OP-XY's own keys (usb_service settings_set).
// The offline stage-2 modes (XYF_SMALL_CRC: no settings.txt, no USB service) keep the old page: Mod memory and the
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
    rows,
    info_version = rows,
    info_image,
    info_bootloader,
    info_firmware,
    row_uninstall,
    infos
};
enum Section : uint32_t { section_startup = 0, section_usb, section_screen, section_mods, section_about, sections };
static const char* const section_names[sections] = {"start-up", "usb", "screen", "mods", "about"};
// Each section's rows in page order: order[section_first[s]] up to order[section_first[s + 1]].
static const uint8_t order[infos] = {row_power_on, row_usb,    row_confirm,     row_saver,     row_memory,
                                     info_version, info_image, info_bootloader, info_firmware, row_uninstall};
static const uint8_t section_first[sections + 1] = {0, 1, 3, 4, 5, infos};
static const char* const row_names[infos] = {"mod memory",   "menu at power-on", "usb mode", "ask before control",
                                             "screen saver", "xy forever",       "image",    "bootloader",
                                             "firmware",     "uninstall"};
// A setting's values in value order (Memory - memory_standard; PowerOn; Usb; confirm 0 off, 1 on; Saver), and the
// line on what each does. Mod memory: the base's reserved region, 2 MiB (reserved_bytes 0x200000,
// mod_known_bases.inc), or its 4 MiB layout.
static const char* const memory_options[] = {"2 MiB", "4 MiB"};
static const char* const power_on_options[] = {"play held", "always"};
static const char* const usb_options[usb_modes] = {"mtp + serial", "mtp", "serial"};
static const char* const confirm_options[] = {"off", "on"};
static const char* const saver_options[saver_modes] = {"1 min", "2 min", "5 min", "10 min", "off"};
static const char* const* const options[rows] = {memory_options, power_on_options, usb_options, confirm_options,
                                                 saver_options};
static const uint8_t option_counts[rows] = {2, 2, usb_modes, 2, saver_modes};
static const char* const effects[rows][saver_modes] = {
    {"mods get 2 MiB, from the next boot.", "mods get 4 MiB (experimental), from the next boot."},
    {"the os starts. hold play at power-on for this menu.", "this menu opens at every power-on."},
    {"files and control over usb.", "files only: no web app or host tools.", "control only: no file transfers."},
    {"a computer takes control without asking.", "the op-xy asks before a computer takes control."},
    {"the saver starts after 1 minute idle.", "the saver starts after 2 minutes idle.",
     "the saver starts after 5 minutes idle.", "the saver starts after 10 minutes idle.",
     "no screen saver: the screen stays on."}};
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
static const char note_newer[] = "settings.txt is from a newer XY Forever: kept unchanged.";
static const char note_loading[] = "Settings are still being read.";
static const char note_saved[] = "Settings saved.";
static const char note_failed[] = "Settings not saved: change the value again, or leave Settings, to try again.";
static const char note_link[] = "Settings not saved: storage link lost.";

// The question (#65, usb_service_trust.ipp): "Allow this computer to control your OP-XY?"; #187: its band, m4 = yes,
// m1 = no, with no time limit. Only a real key event answers: an injected one (the host's diag.key) is ignored, so the
// host can never answer for the user.
static const uint32_t key_m1 = 6, key_m4 = 9;           // xyf_menu.hpp Key (key_track1, key_track1 + 3)
static const char note_on_device[] = "Ask before control changes only with the OP-XY's own keys.";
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
