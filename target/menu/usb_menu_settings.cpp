// XY Forever USB service (usb_menu.hpp): CONFIG_GET, CONFIG_SET; settings.json, the Settings page; SETTINGS_GET, SETTINGS_SET.
#include "menu/usb_menu_settings.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_list_save.hpp"
#include "menu/usb_menu_open_xy.hpp"
namespace usb_service {
// the saved inputs over USB (mods_io config_view, config_set); a build without the menu's state: unsupported.
// Version 1 has no mods: CONFIG_GET reports none, and CONFIG_SET takes an empty selection only. CONFIG_GET: u32
// version. Reply: u32 status, version, record, count, flags, saving, base NUL, generation NUL, the mods= line. CONFIG_SET: u32 version, u32 flags, mods NUL, SHA-256 of every byte before it.
// Reply: u32 status, u32 version, the reason (refused). Version 2: CONFIG_GET's mods line ends
// in NUL (Open-XY's mods to switch at the next boot: mods_io mod_switches) and the pack inputs follow (the record's
// packs= and deleted= lines; none when they are too long for it); CONFIG_SET has base NUL before mods and packs NUL after it (config_set_packs), or mods alone, packs empty (config_set_mods).
// Version 3 has the packs alone: CONFIG_GET u32 from: a piece of their text (config_packs); CONFIG_SET packs NUL: changes
// to them (config_edit_packs).
static const U32 packs_piece = 4000;
static void config_get_packs(uint8_t seq, U32 from) {
    uint8_t* const p = files;
    xy_forever::mods_io::PacksView v;
    const U32 code = xy_forever::mods_io::config_packs(from, reinterpret_cast<char*>(p) + 24, packs_piece, v);
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_config_get, seq, code);
        return;
    }
    const U32 words[6] = {code, 3, v.saving, v.edition, xpk::max_packs, v.total};
    for (U32 i = 0; i != 6; ++i) P::put32(p + 4 * i, words[i]);
    send(P::t_config_get, seq, p, 24 + v.bytes);
}
void config_get(uint8_t seq, const uint8_t* payload, U32 length) {
    if (length == 8 && P::get32(payload) == 3) return config_get_packs(seq, P::get32(payload + 4));
    const U32 version = length == 4 ? P::get32(payload) : 0;
    U32 code = length != 4 ? P::s_bad_request : version != 1 && version != 2 ? P::s_unsupported : P::s_ok;
    xy_forever::mods_io::ConfigView v;
    if (code == P::s_ok) code = xy_forever::mods_io::config_view(v);
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_config_get, seq, code);
        return;
    }
    uint8_t* const p = files;
    const U32 saving = version == 2 && !v.saving ? v.packs_saving : v.saving; // 2: a pack change too
    const U32 words[6] = {code, version, v.record, v.count, v.flags, saving};
    for (U32 i = 0; i != 6; ++i) P::put32(p + 4 * i, words[i]);
    U32 at = 24;
    const char* const texts[2] = {v.base, v.generation};
    for (U32 k = 0; k != 2; ++k) {
        for (U32 i = 0; texts[k][i] && i != 31; ++i) p[at++] = uint8_t(texts[k][i]);
        p[at++] = 0;
    }
    if (version == 2) { // (version 1 had the mods XY Forever built)
        at += xyf::open_xy::wire(v.mods, v.mods_bytes, reinterpret_cast<char*>(p) + at);
        p[at++] = 0;
        xy_forever::mods_io::PacksView packs;
        const U32 room = xy_forever::mods_io::view2_bytes;
        if (!xy_forever::mods_io::config_packs(0, reinterpret_cast<char*>(p) + at, room, packs) && packs.total <= room)
            at += packs.bytes;
    }
    send(P::t_config_get, seq, p, at);
}
// The end (its NUL) of the ASCII text at payload + at, at most max bytes and before the request's SHA-256; length when
// there is none.
static U32 config_text_end(const uint8_t* payload, U32 at, U32 length, U32 max) {
    const U32 start = at;
    while (at + 32 < length && payload[at] && payload[at] < 0x80 && at - start < max) ++at;
    return at + 32 < length && !payload[at] ? at : length;
}
void config_set(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 version = length >= 4 ? P::get32(payload) : 0;
    U32 code = length < (version == 3 ? 37u : 41u) || length > 3144             ? P::s_bad_request :
               version == 3                                                     ? P::s_ok :
               version != 1 && version != 2                                     ? P::s_unsupported :
               (version == 1 && length > 2088) || (version == 2 && length < 43) ? P::s_bad_request :
               P::get32(payload + 4) > 7                                        ? P::s_bad_request :
                                                                                  P::s_ok;
    // version 1: mods NUL; version 2: base NUL, mods NUL, packs NUL; then the SHA-256 of every byte before it
    U32 base = 8, mods = 8, packs = 8, end = length;
    if (code == P::s_ok && version == 3) end = config_text_end(payload, 4, length, 2999);
    if (code == P::s_ok && version == 1) end = config_text_end(payload, mods, length, 2047);
    if (code == P::s_ok && version == 2) {
        const U32 b = config_text_end(payload, base, length, 31);
        mods = b + 1;
        const U32 m = b < length ? config_text_end(payload, mods, length, 2047) : length;
        packs = m + 1;
        end = m < length ? config_text_end(payload, packs, length, 1023) : length;
    }
    if (code == P::s_ok && end + 1 + 32 != length) code = P::s_bad_request;
    if (code == P::s_ok && !sha_is(payload, end + 1, payload + end + 1)) code = P::s_sha;
    const char* reason = "";
    const char* const text = reinterpret_cast<const char*>(payload);
    if (code == P::s_ok && version == 1)
        code = xy_forever::mods_io::config_set(P::get32(payload + 4), text + mods, reason);
    else if (code == P::s_ok && version == 3) code = xy_forever::mods_io::config_edit_packs(text + 4, reason);
    else if (code == P::s_ok && text[mods]) // Open-XY's mods switched: the packs stay as saved
        code = text[packs] ? U32(P::s_bad_request) :
                             xy_forever::mods_io::config_set_mods(P::get32(payload + 4), text + mods, reason);
    else if (code == P::s_ok)
        code = xy_forever::mods_io::config_set_packs(P::get32(payload + 4), text + base, text + mods, text + packs,
                                                     reason);
    result.last_status = code;
    if (code == P::s_busy) {
        status_only(P::t_config_set, seq, code);
        return;
    } // as any command's busy
    uint8_t* const p = files;
    P::put32(p, code);
    P::put32(p + 4, version == 2 || version == 3 ? version : 1u);
    U32 at = 8;
    for (U32 i = 0; reason[i] && i != 80; ++i) p[at++] = uint8_t(reason[i]);
    send(P::t_config_set, seq, p, at);
}
// CONFIG_STARTUP: version, prepare, library entry id NUL. The Firmware page's m3 over USB
// (mods_io::startup): the startup firmware, saved at a quiet moment; the next boot does the rest. With prepare, that
// rest now, still at the menu (prepare_now: its content, then the default). Reply: u32 status, version (ok only).

void startup(uint8_t seq, const uint8_t* payload, U32 length) {
    const char* frame = reinterpret_cast<const char*>(payload + 8);
    const U32 prepare = length >= 8 ? P::get32(payload + 4) : 0;
    U32 code = length < 10 || length > 40 || payload[length - 1] ? P::s_bad_request :
               P::get32(payload) != 1                            ? P::s_unsupported :
               prepare > 1 || !xyf::store::valid_id(frame)       ? P::s_bad_request :
                                                                   P::s_ok;
    char id[xyf::store::max_id + 1] = {};
    if (code == P::s_ok) frame_id(id, frame, length - 9); // the frame's bytes are gone after a fetch (frame_id)
    if (code == P::s_ok && prepare) code = prepare_now(id, length - 9);
    else if (code == P::s_ok) code = xy_forever::mods_io::startup(id);
    if (code == P::s_ok || code == P::s_started)
        menu_log_event(prepare ? "usb: startup, prepared:" : "usb: startup:", id);
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_startup, seq, code);
        return;
    }
    uint8_t* const p = files;
    P::put32(p, code);
    P::put32(p + 4, 1);
    send(P::t_startup, seq, p, 8);
}
// MENU_CONVERGE: version, mode (0 report, 1 boot saved, 2 try once, 3 save base and stay, 4 import an upload), id NUL
// (modes 2 to 4), SHA-256 confirmation. Mode 3 keeps USB available for readback before menu.continue.
void menu_converge(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length < 41 || length > 72 ? P::s_bad_request :
               P::get32(payload) != 1     ? P::s_unsupported :
               P::get32(payload + 4) > 4  ? P::s_bad_request :
                                            P::s_ok;
    U32 end = 8;
    const char* id = reinterpret_cast<const char*>(payload + 8);
    if (code == P::s_ok) {
        end = P::field_end(payload, length, end);
        const bool named = end != 8;
        if (end + 1 + 32 != length || named != (P::get32(payload + 4) >= 2) ||
            (named && (end - 8 > xyf::store::max_id || !xyf::store::valid_id(id))))
            code = P::s_bad_request;
    }
    if (code == P::s_ok) {
        xyf_core::hash::Sha256 h;
        xyf_core::hash::Digest d;
        // The commit binds the name to the last closed session. An intervening transaction,
        // an expired session or a repeated request cannot select a stale upload.
        const bool save = P::get32(payload + 4) == 3;
        if (save && !package_closed) code = P::s_state;
        else if (!h.update(payload, end + 1) || (save && !h.update(package_token, sizeof(package_token))) ||
                 !h.finish(d) || !sha_equal(d.bytes, payload + end + 1))
            code = P::s_sha;
    }
    const U32 mode = code == P::s_ok ? P::get32(payload + 4) : 0u; // before the settle too
    if (mode) {
        if (!menu_link::usb_link_up()) code = P::s_link;
        else if (page_busy()) code = P::s_busy;
        else {
            char named[xyf::store::max_id + 1] = {};
            frame_id(named, id, end - 8); // before the settle (usb_menu_files.cpp frame_id)
            if (mode >= 2) settle_writes(); // A's window closed, the catalog fetched again
            code = mode == 4 ? xy_forever::mods_io::import_request(named) :
                               xy_forever::mods_io::converge_request(mode, named, true);
            if (code == P::s_ok && mode <= 2) key_ui::host_starts();
            if (code == P::s_ok && mode == 3) package_closed = 0;
        }
    }
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_menu_converge, seq, code);
        return;
    }
    xy_forever::mods_io::ConvergeView v;
    xy_forever::mods_io::converge_report(v);
    uint8_t* const p = files;
    const U32 words[4] = {code, 1, v.state, v.job};
    for (U32 i = 0; i != 4; ++i) P::put32(p + 4 * i, words[i]);
    U32 at = 16;
    for (U32 i = 0; v.reason[i] && i != 80; ++i) p[at++] = uint8_t(v.reason[i]);
    send(P::t_menu_converge, seq, p, at);
}
}
namespace xy_forever { namespace usb_menu {
// settings.json (settings.hpp; usb_menu.hpp).
xs::Record settings_record XYF_DATA = {1, xs::power_play, xs::usb_mtp_serial, 0, xs::saver_1, 1};
U32 settings_loaded XYF_DATA = 0;
// what settings.json holds (as read or last saved): the page marks a row whose value differs from it.
U32 stored_power_on XYF_DATA = xs::power_play;
U32 stored_usb XYF_DATA = xs::usb_mtp_serial;
U32 stored_confirm XYF_DATA = 1;
U32 stored_saver XYF_DATA = xs::saver_1;
U32 stored_workspaces XYF_DATA = 1;
bool settings_load() {
    if (settings_loaded) return true;
    if (!menu_link::usb_idle()) return false; // not while A's catalog is on its way
    if (!a_serving() || job_running() || closing) return false; // later: once A serves, the slot is free
    char text[xs::max_text + 1];
    uint32_t bytes = 0;
    U32 code = file_client::mount_ready(mounted);
    if (code == P::s_ok)
        code =
            file_client::read_file(xs::path, 0, false, reinterpret_cast<uint8_t*>(text), xs::max_text, bytes, mounted);
    if (code == P::s_not_found)
        code = file_client::read_file(xs::old_path, 0, false, reinterpret_cast<uint8_t*>(text), xs::max_text, bytes,
                                      mounted);
    if (code == P::s_ok) xs::parse(text, bytes, settings_record);
    else if (code == P::s_not_found) xs::defaults(settings_record);
    else xs::unreadable(settings_record);
    stored_power_on = settings_record.power_on;
    stored_usb = settings_record.usb; // nothing marked
    stored_confirm = settings_record.confirm;
    stored_saver = settings_record.saver;
    stored_workspaces = settings_record.workspaces;
    settings_loaded = 1; // one try: bounded
    return true;
}
xs::Record& settings() { return settings_record; }
xs::Gate confirm_gate XYF_DATA = {xs::idle, 0};
bool question_unseen() { return confirm_gate.state == xs::unseen; }
void question_sent() { xs::gate_sent(confirm_gate, xyf::clock::ms()); }
bool question_waits() { return confirm_gate.state >= xs::unseen; }
bool question_settled(bool sending) { return xs::gate_settled(confirm_gate, sending, xyf::clock::ms()); }
void question_asks() {
    xs::gate_ask(confirm_gate);
#if defined(XYF_SIM)
    ::xyf_sim::log("trust: its keys count");
#endif
}
bool confirm_key(uint32_t key, uint32_t pressed, bool injected) {
    if (confirm_gate.state == xs::idle) return false; // (answered: until trust_turn takes the answer)
    xs::gate_key(confirm_gate, key, pressed, injected);
    return true;
}
// a pick saves on its own (settings.hpp; as a pack's flip, mods_save.ipp): the whole
// record, quiet_ms after the last pick (quick picks: one write), or the pass after the page is left. due: 1 a pick
// waits for its write, 2 its writes failed (the next pick or leaving tries again); since: the last pick, or the last
// failed write (tried again quiet_ms later, settings_tries writes in all); fails: the writes that failed in a row;
// job: the write's config job (0: none); written: the record it writes (stored_* once it is done); left: 1 the page
// was just left.
U32 settings_due XYF_DATA = 0;
U32 settings_since XYF_DATA = 0;
U32 settings_fails XYF_DATA = 0;
U32 settings_job XYF_DATA = 0;
U32 settings_left XYF_DATA = 0;
static const U32 settings_tries = 3;
xs::Record settings_written XYF_DATA = {1, xs::power_play, xs::usb_mtp_serial, 0, xs::saver_1, 1};
// the setup's end (no question): 1 its record "done" due, 2 that write runs.
U32 setup_stage XYF_DATA = 0;
U32 setup_job XYF_DATA = 0;
// the first start's setup runs this boot: its computer is trusted without the trust question (usb_menu_entry.cpp)
U32 trust_first XYF_DATA = 0;
uint32_t setup_store(bool done) {
    namespace cv = xyf::converge;
    const char* text = done ? cv::setup_done_text : cv::setup_running_text;
    if (!done) trust_first = 1;
    return config_begin(text, xt::length(text), "", cv::setup_path);
}
void setup_end() { setup_stage = 1; }
bool setup_ending() { return setup_stage != 0; }
// The setup's record "done"; then the menu log says so.
void setup_finish() {
    if (setup_stage == 1) {
        const U32 code = setup_store(true);
        if (code == P::s_busy) return; // a job: the next pass
        if (code == P::s_ok) {
            JobView v;
            job_view(v);
            setup_job = v.id;
            setup_stage = 2;
            return;
        }
    } else if (setup_stage == 2) {
        JobView v;
        job_view(v);
        if (v.id == setup_job && v.state == 1) return;
        if (v.id == setup_job && v.state == 2 && v.phase == U32(xc::phase_done)) {
            setup_stage = 0;
            menu_log_event("setup: done");
            return;
        }
    } else return;
    setup_stage = 0; // not written: the next start runs it again
    menu_log_event("setup: its record could not be written; the next start runs it again");
}
uint32_t settings_store() {
    char text[xs::max_text];
    const U32 n = xs::format(text, sizeof(text), settings_record);
    const U32 code = config_begin(text, n, "", xs::path);
    if (code == P::s_ok) settings_written = settings_record;
    return code;
}
U32 settings_marks() {
    const xs::Record& r = settings_record;
    return (r.power_on != stored_power_on ? 1u << xs::row_power_on : 0u) |
           (r.usb != stored_usb ? 1u << xs::row_usb : 0u) | (r.confirm != stored_confirm ? 1u << xs::row_confirm : 0u) |
           (r.saver != stored_saver ? 1u << xs::row_saver : 0u) |
           (r.workspaces != stored_workspaces ? 1u << xs::row_workspaces : 0u);
}
// USB mode as B's copy holds it: a pick applies at once (usb_menu.hpp serial_off, mtp_off).
bool serial_off() { return settings_record.usb == xs::usb_mtp_only; }
bool mtp_off() { return settings_record.usb == xs::usb_serial; }
const char* settings_set(uint32_t row, uint32_t value) {
    if (!settings_loaded) return xs::note_loading;
    xs::Record& r = settings_record;
    if (r.newer) return xs::note_newer; // a newer record: never rewritten here
    if (row >= xs::rows || value >= xs::option_counts[row]) return 0;
    if (row == xs::row_power_on) r.power_on = value;
    else if (row == xs::row_usb) r.usb = value;
    else if (row == xs::row_confirm) r.confirm = value;
    else if (row == xs::row_saver) r.saver = value; // key_ui's next pass uses it
    else if (row == xs::row_workspaces) r.workspaces = value;
    else return 0;
    settings_due = 1;
    settings_fails = 0;
    settings_since = now(); // saved once quiet
    return 0;
}
// A write that failed: tried again at the next quiet moment, until settings_tries; then the line about it.
static const char* settings_failed(U32 code) {
    settings_since = now();
    settings_due = ++settings_fails < settings_tries ? 1u : 2u;
    return settings_due == 1 ? 0 : code == P::s_link ? xs::note_link : xs::note_failed;
}
// The write once due (now: the page was left), or the end of the one running: a line about it, or 0.
const char* settings_step(bool now_due) {
    if (settings_job) {
        JobView v;
        job_view(v);
        if (v.id == settings_job && v.state == 1) return 0; // still running
        const bool ok = v.id == settings_job && v.state == 2 && v.phase == U32(xc::phase_done);
        settings_job = 0;
        if (!ok) return settings_due ? 0 : settings_failed(P::s_storage); // still marked (a pick since: its write)
        settings_fails = 0;
        stored_power_on = settings_written.power_on;
        stored_usb = settings_written.usb;
        stored_confirm = settings_written.confirm;
        stored_saver = settings_written.saver;
        stored_workspaces = settings_written.workspaces;
        return xs::note_saved;
    }
    if (!settings_due) return 0;
    if (!settings_marks()) {
        settings_due = 0;
        return 0;
    } // picked back to what is saved
    if (!now_due && (settings_due == 2 || now() - settings_since < xs::quiet_ms)) return 0;
    const U32 code = settings_store();
    if (code == P::s_busy) return 0; // a job (or the menu's own write): next pass
    if (code != P::s_ok) return settings_failed(code);
    JobView v;
    job_view(v);
    settings_job = v.id;
    settings_due = 0;
    return 0;
}
// settings.get's saving: 0 saved, 1 a change waits for its quiet moment or is being written (a failed write tried
// again too), 2 its writes failed.
uint32_t settings_saving() {
    if (settings_job || (settings_due == 1 && settings_marks())) return 1;
    return settings_due == 2 ? 2u : 0u;
}
bool settings_waiting() { return settings_due == 1 && !settings_job && settings_marks(); }
void settings_now() { settings_left = 1; }
// settings_flush: how long a write may take to begin. One under way ends by itself (file_client.hpp's bounds).
static const U32 flush_ms = 3000;
void settings_flush() {
    upload_drop(); // one cut short would hold the write back
    const U32 t = now();
    while (settings_saving() == 1 && (settings_job || now() - t < xs::quiet_ms)) { // (a write under way always ends)
        settings_step(true);
        job_pump();
        settle_turn();
    }
    // Then config.json. A is asked first as home_reboot asks it: one that is gone is known after 15 s, after a file request
    // only after 60. Over a lost link nothing is written and nothing restarts: the menu keeps the change.
    if (mods_io::unsaved()) menu_link::usb_command(storage_server::command_item);
    while (menu_link::usb_link_up() && mods_io::save_now() && (job_running() || now() - t < flush_ms)) {
        job_pump();
        settle_turn();
    }
}
bool settings_view(xyf::menu::State& s, const char*& line) {
    using xyf::menu::Screen;
    settings_load(); // once A serves (one bounded read)
    const xs::Record& r = settings_record;
    bool changed = false;
    if (content_step(s)) changed = true;
    if (open_xy_step(s, line)) changed = true;
    const bool on_page = s.screen == xyf::menu::Screen::settings;
    if (r.newer && on_page && !s.settings_note) {
        s.settings_note = xs::note_newer;
        changed = true;
    } // the page says so
    // Left: a waiting write starts the pass after
    // (the home menu is drawn first: the write's first request waits for A's window).
    const bool now_due = settings_left == 1;
    settings_left = on_page ? 0u : settings_left ? 2u : 1u;
    if (!settings_job) setup_finish();
    if (const char* note = settings_step(now_due)) {
        if (note == xs::note_saved) { // never shown (a pick applies at once: nothing to confirm)
            menu_log_event("settings: saved");
        } else {
            line = note;
            changed = true;
            if (on_page) s.settings_note = note; // on the page too
        }
    }
    const U32 values[] = {r.power_on, r.usb, r.confirm, r.saver, r.workspaces}; // xs::Row from row_power_on
    static_assert(sizeof(values) / sizeof(values[0]) == xs::rows - xs::row_power_on, "settings values");
    for (U32 i = 0; i != sizeof(values) / sizeof(values[0]); ++i) {
        if (s.settings_picked >> (xs::row_power_on + i) & 1u) continue; // a click not taken yet stays shown
        uint8_t& v = s.setting_value[xs::row_power_on + i];
        if (v != values[i]) changed = true;
        v = uint8_t(values[i]);
    }
    return changed;
}
}}
namespace usb_service {
// the device settings over USB, the Settings pages' own (usb_menu_settings.cpp settings, settings_set): a
// change takes the path a value's knob takes, applied at once and saved quiet_ms after the last change; the pages
// show it on their next pass (settings_view). A build without them: unsupported.
// SETTINGS_GET: u32 version. Reply: u32 status, version, power_on, usb, confirm, saver, workspaces, newer, saving.
// SETTINGS_SET: u32 version, setting (settings.hpp usb_row), value. Reply: u32 status, version, the reason
// (refused: the line the pages would show). busy until settings.json is read.
void settings_get(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length != 4 ? P::s_bad_request : P::get32(payload) != 1 ? P::s_unsupported : P::s_ok;
    namespace us = xy_forever::usb_menu;
    if (code == P::s_ok && !us::settings_load()) code = P::s_busy; // A's first read still to come
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_settings_get, seq, code);
        return;
    }
    const xyf::settings::Record& r = us::settings();
    const U32 words[] = {code, 1, r.power_on, r.usb, r.confirm, r.saver, r.workspaces, r.newer, us::settings_saving()};
    uint8_t* const p = files;
    for (U32 i = 0; i != sizeof(words) / sizeof(words[0]); ++i) P::put32(p + 4 * i, words[i]);
    send(P::t_settings_get, seq, p, sizeof(words));
}
void settings_put(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length != 12 ? P::s_bad_request : P::get32(payload) != 1 ? P::s_unsupported : P::s_ok;
    const char* reason = "";
    namespace xs = xyf::settings;
    namespace us = xy_forever::usb_menu;
    const U32 row = code == P::s_ok ? xs::usb_row(P::get32(payload + 4), P::get32(payload + 8)) : U32(xs::rows);
    if (code == P::s_ok && row == xs::rows) code = P::s_bad_request;
    if (code == P::s_ok && !us::settings_load()) code = P::s_busy;
    if (code == P::s_ok) {
        const char* note = us::settings_set(row, P::get32(payload + 8));
        if (note == xs::note_loading) code = P::s_busy;
        else if (note) {
            code = P::s_refused; // a newer record: kept unchanged
            reason = note;
        }
    }
#if defined(XYF_SIM)
    if (code == P::s_ok)
        ::xyf_sim::log("settings: usb set row %u to %u", unsigned(row), unsigned(P::get32(payload + 8)));
#endif
    result.last_status = code;
    uint8_t* const p = files;
    P::put32(p, code);
    P::put32(p + 4, 1);
    U32 at = 8;
    for (U32 i = 0; reason[i] && i != 80; ++i) p[at++] = uint8_t(reason[i]);
    send(P::t_settings_set, seq, p, at);
}
}
