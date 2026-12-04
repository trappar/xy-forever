// Part of usb_service.cpp: settings.txt and the Settings page's stored rows (xyf_settings.hpp; usb_service.hpp).
#if defined(XYF_CONTENT_SWITCH)
// settings.txt (xyf_settings.hpp; usb_service.hpp).
namespace xs = xyf::settings;
#include "usb_service_pack_list.ipp"   // #292: the Content page
xs::Record settings_record __attribute__((section(".data"))) = {1, xs::power_play, xs::usb_mtp_serial, 0, xs::saver_1};
U32 settings_loaded __attribute__((section(".data"))) = 0;
// #21: what settings.txt holds (as read or last saved): the page marks a row whose value differs from it.
U32 stored_power_on __attribute__((section(".data"))) = xs::power_play;
U32 stored_usb __attribute__((section(".data"))) = xs::usb_mtp_serial;
U32 stored_confirm __attribute__((section(".data"))) = 1;
U32 stored_saver __attribute__((section(".data"))) = xs::saver_1;
bool settings_load() {
    if (settings_loaded) return true;
    if (!menu_link::usb_idle()) return false;                           // 191: not while A's catalog is on its way
    if (!a_serving() || job_running() || closing) return false;         // later: once A serves, the slot is free
    char text[xs::max_text];
    uint32_t bytes = 0;
    U32 code = file_client::mount_ready(mounted);
    if (code == P::s_ok)
        code =
            file_client::read_file(xs::path, 0, false, reinterpret_cast<uint8_t*>(text), sizeof(text), bytes, mounted);
    if (code == P::s_not_found)
        code = file_client::read_file(xs::old_path, 0, false, reinterpret_cast<uint8_t*>(text), sizeof(text), bytes,
                                      mounted);
    if (code == P::s_ok) xs::parse(text, bytes, settings_record);
    else xs::defaults(settings_record);                                 // absent or unreadable: the defaults
    stored_power_on = settings_record.power_on;
    stored_usb = settings_record.usb;   // nothing marked
    stored_confirm = settings_record.confirm;
    stored_saver = settings_record.saver;
    settings_loaded = 1;                                                // one try: bounded
    return true;
}
xs::Record& settings() { return settings_record; }
xs::Gate confirm_gate __attribute__((section(".data"))) = {xs::idle};
U32 key_from_host __attribute__((section(".data"))) = 0;               // the last key event was injected (diag.key)
bool confirm_key(uint32_t key, uint32_t pressed, bool injected) {
    key_from_host = injected;
    if (confirm_gate.state != xs::pending) return false;
    xs::gate_key(confirm_gate, key, pressed, injected);
    return true;
}
// #191: a pick saves on its own (xyf_settings.hpp; as the Mods page's flips, xyf_mods_save.ipp pick_step): the whole
// record, quiet_ms after the last pick (quick picks: one write), or the pass after the page is left. due: 1 a pick
// waits for its write, 2 its write failed (the next pick or leaving tries again); since: the last pick; job: the write's
// config job (0: none); written: the record it writes (stored_* once it is done); left: 1 the page was just left.
U32 settings_due __attribute__((section(".data"))) = 0;
U32 settings_since __attribute__((section(".data"))) = 0;
U32 settings_job __attribute__((section(".data"))) = 0;
U32 settings_left __attribute__((section(".data"))) = 0;
xs::Record settings_written __attribute__((section(".data"))) = {1, xs::power_play, xs::usb_mtp_serial, 0, xs::saver_1};
// #289: the setup's question: 1 open, 2 answered (settings.txt due even when unchanged), 3 its write runs, 4 written:
// the setup's record "done" next, 5 that write runs.
U32 setup_stage __attribute__((section(".data"))) = 0;
U32 setup_job __attribute__((section(".data"))) = 0;
uint32_t setup_store(bool done) {
    namespace cv = xyf::converge;
    const char* text = done ? cv::setup_done_text : cv::setup_running_text;
    U32 n = 0;
    while (text[n]) ++n;
    return config_begin(text, n, "", cv::setup_path, cv::setup_old, cv::setup_part);
}
const char* setup_ask(xyf::menu::State& s) {
    setup_stage = 1;
    settings_load();
    xyf::menu::open_setup(s);
    return !settings_loaded ? xs::note_loading : settings_record.newer ? xs::note_newer : 0;
}
// The setup's record "done" once the answer is written; then its plan ends (job.status) and the menu log says so.
void setup_finish() {
    if (setup_stage == 4) {
        const U32 code = setup_store(true);
        if (code == P::s_busy) return; // a job: the next pass
        if (code == P::s_ok) {
            JobView v;
            job_view(v);
            setup_job = v.id;
            setup_stage = 5;
            return;
        }
    } else if (setup_stage == 5) {
        JobView v;
        job_view(v);
        if (v.id == setup_job && v.state == 1) return;
        if (v.id == setup_job && v.state == 2 && v.phase == U32(xc::phase_done)) {
            setup_stage = 0;
            plan_progress(0, 0, "");
            menu_log_event("setup: done");
            return;
        }
    } else return;
    setup_stage = 0; // not written: the next start asks again
    plan_progress(0, 0, "");
    menu_log_event("setup: its record could not be written; the next start asks again");
}
uint32_t settings_store() {
    char text[xs::max_text];
    const U32 n = xs::format(text, sizeof(text), settings_record);
    const U32 code = config_begin(text, n, "", xs::path, xs::old_path, xs::part_path);
    if (code == P::s_ok) settings_written = settings_record;
    return code;
}
U32 settings_marks() {
    const xs::Record& r = settings_record;
    return (r.power_on != stored_power_on ? 1u << xs::row_power_on : 0u) |
           (r.usb != stored_usb ? 1u << xs::row_usb : 0u) | (r.confirm != stored_confirm ? 1u << xs::row_confirm : 0u) |
           (r.saver != stored_saver ? 1u << xs::row_saver : 0u);
}
// #191: USB mode as B's copy holds it: a pick applies at once (usb_service.hpp serial_off, mtp_off).
bool serial_off() { return settings_record.usb == xs::usb_mtp_only; }
bool mtp_off() { return settings_record.usb == xs::usb_serial; }
void packs_reopen(xyf::menu::State& s, uint32_t selected, const char* result) {
    s.pack_reload = true;      // read again (a rescan can follow any change on the device)
    s.pack_selected = selected;
    s.pack_result = result;
    s.pack_op = xyf::menu::pack_op_none;
    s.pack_confirm = false;
}
const char* settings_set(uint32_t row, uint32_t value) {
    if (!settings_loaded) return xs::note_loading;
    xs::Record& r = settings_record;
    if (r.newer) return xs::note_newer; // a newer record: never rewritten here
    if (row == xs::row_confirm && key_from_host) return xs::note_on_device; // #65: never from the host
    if (row >= xs::rows || value >= xs::option_counts[row]) return 0;
    if (row == xs::row_power_on) r.power_on = value;
    else if (row == xs::row_usb) r.usb = value;
    else if (row == xs::row_confirm) r.confirm = value;
    else if (row == xs::row_saver) r.saver = value; // #315: key_ui's next pass uses it
    else return 0;
    if (row == xs::row_power_on && setup_stage == 1) setup_answer(); // #289: the setup's answer
    settings_due = 1;
    settings_since = now(); // saved once quiet
    return 0;
}
void setup_answer() {
    if (setup_stage != 1) return;
    setup_stage = 2; // written even when unchanged (settings_step)
    settings_due = 1;
    settings_since = now();
    menu_log_event("setup: power-on:", xs::power_on_text(settings_record.power_on));
}
// The write once due (now: the page was left), or the end of the one running: a line about it, or 0.
const char* settings_step(bool now_due) {
    if (settings_job) {
        JobView v;
        job_view(v);
        if (v.id == settings_job && v.state == 1) return 0;              // still running
        const bool ok = v.id == settings_job && v.state == 2 && v.phase == U32(xc::phase_done);
        settings_job = 0;
        if (setup_stage == 3) setup_stage = ok ? 4u : 2u; // #289: the answer written: the setup's record next
        if (!ok) {
            if (!settings_due) settings_due = 2;
            return xs::note_failed;
        }   // still marked
        stored_power_on = settings_written.power_on;
        stored_usb = settings_written.usb;
        stored_confirm = settings_written.confirm;
        stored_saver = settings_written.saver;
        return xs::note_saved;
    }
    if (!settings_due) return 0;
    if (!settings_marks() && setup_stage != 2) {
        settings_due = 0;
        return 0;
    }               // picked back to what is saved (the setup's answer is written all the same)
    if (!now_due && (settings_due == 2 || now() - settings_since < xs::quiet_ms)) return 0;
    const U32 code = settings_store();
    if (code == P::s_busy) return 0; // a job (or the Mods page's write): next pass
    if (code != P::s_ok) {
        settings_due = 2;
        return code == P::s_link ? xs::note_link : xs::note_failed;
    }
    JobView v;
    job_view(v);
    settings_job = v.id;
    settings_due = 0;
    if (setup_stage == 2) setup_stage = 3;
    return 0;
}
bool settings_view(xyf::menu::State& s, const char*& line) {
    using xyf::menu::Screen;
    settings_load(); // once A serves (one bounded read)
    const xs::Record& r = settings_record;
    bool changed = false;
    if (content_step(s)) changed = true;   // #292
    if (r.newer && !s.settings_note) {
        s.settings_note = xs::note_newer;
        changed = true;
    } // the page says so
    // Left (none of the Settings pages: a section's, a setting's): a waiting write starts the pass after
    // (the home menu is drawn first: the write's first request waits for A's window).
    const bool on_page = xyf::menu::in_settings(s.screen);
    const bool now_due = settings_left == 1;
    settings_left = on_page ? 0u : settings_left ? 2u : 1u;
    if (!settings_job) setup_finish(); // #289
    if (const char* note = settings_step(now_due)) {
        line = note;
        changed = true;
        if (note != xs::note_saved && on_page) s.settings_note = note; // on the page too
    }
    const U32 values[] = {r.power_on, r.usb, r.confirm, r.saver}; // xs::Row from row_power_on
    for (U32 i = 0; i != 4; ++i) {
        uint8_t& v = s.setting_value[xs::row_power_on + i];
        if (v != values[i]) changed = true;
        v = uint8_t(values[i]);
    }
    return changed;
}
#endif
