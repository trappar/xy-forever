// B's menu in the simulator: key_ui's own keys and menu loop (target/ui/key_ui_keys.ipp, key_ui_where.ipp,
// key_ui_menu.ipp, compiled here as they are), on the hardware the simulator has. In place of key_ui.cpp's:
//  - the key link: the PSoC frames and keys its control queued ("knob", "realkey"), taken where the stock poll runs;
//  - the screen: nothing is drawn; a frame logs what it shows as that changes ("frame: menu at N ms", the USB mark and
//    line, a wait's where code), and the end of each pass logs the menu's state as it changes (the page and row, home's
//    rows, the changes list, the Content page); the loop's own events log where they happen (XYF_SIM_LOG);
//  - the pass's pause: B waits for USB data or the device time of its next timer (host/sim/clock.cpp cdc_wait);
//  - no stock identity check, crash vector, stack paint or key link teardown.
#include "runtime.hpp"
#include <stdio.h>
#include <string.h>
#include "ui/key_ui.hpp"
#include "ui/menu.hpp"
#include "ui/mods.hpp"
#include "ui/key_repeat.hpp"
#include "ui/knob_input.hpp"
#include "ui/saver.hpp"
#include "ui/screen.hpp"
#include "ui/pages.hpp"
#include "menu/usb_menu.hpp"
#include "boot/boot.hpp"
#include "boot/mods_io.hpp"
#include "boot/converge.hpp" // doubt_catalog, named in the power-on line
#include "platform/clock.hpp"
#include "records/state_write.hpp" // id_hash

namespace xy_forever { namespace key_ui {
Result result = {magic};
Frames frames = {frames_magic, frames_version}; // no display here: no frame is measured
}}

namespace {
using namespace xy_forever::key_ui;
using xyf::clock::cycles_div1024;
uint8_t byte(uint32_t address) { return xyf_sim::r8(address); }
uint32_t ms_since(uint32_t start) { return xyf::clock::ms_from_units(cycles_div1024() - start); }
uint32_t device_ms() { return uint32_t(xyf_sim::device_cycles() / 400000u); } // the log's times (advance included)
bool in_interrupt() { return false; } // device code runs in no interrupt here
void poll_keys();
void saver_key(uint32_t key);
void log_progress();
void log_key(xyf::menu::Action action);
}

namespace {
#include "../../target/ui/key_ui_keys.ipp"
#include "../../target/ui/key_ui_where.ipp"

// ---- the key link: the PSoC's frames and keys ------------------------------------------------------------------------

// The PSoC frames the board holds for B (runtime.hpp) reach the stock receive queue where the stock poll
// runs in key_ui's loop: each into slot write % 128, the write index advanced (counting on, or wrapping at
// 128), then the read index set to it (the poll pops them all; type 0x45 is dropped).
void knob_deliver() {
    using namespace xyf_sim;
    using xy_forever::knob_input::read_index;
    using xy_forever::knob_input::write_index;
    const uint32_t head = shared->knob_head.load();
    uint32_t tail = shared->knob_tail.load(), limit = uint32_t(shared->knob_per_pass.load());
    const uint32_t first = tail;
    for (uint32_t taken = 0;; ++tail, ++taken) {
        if (tail == shared->knob_jump_at.load()) // a jump comes after the frames sent before it
            if (const int32_t jump = shared->knob_jump.exchange(0)) {
                w32(write_index, r32(write_index) + uint32_t(jump));
                w32(read_index, r32(write_index));
                log("knob: indexes stepped by %d to %u", jump, r32(write_index));
            }
        if (tail == head || (limit && taken == limit)) break;
        const Shared::KnobFrame& f = shared->knob_frame[tail % Shared::knob_frames];
        const uint32_t w = r32(write_index);
        memcpy(host(xy_forever::knob_input::queue + (w % 128) * xy_forever::knob_input::slot_bytes), f.bytes, f.length);
        w32(write_index, shared->knob_wrap ? (w + 1) % 128 : w + 1);
    }
    if (tail == first) return;
    shared->knob_tail.store(tail);
    w32(read_index, r32(write_index));
}
// The poll (key_ui_keys.ipp read_keys): the knob frames into the stock queue (the knob reader takes them after it), the
// key events as the PSoC sends them (control "realkey K P": not injected) to on_key.
void poll_keys() {
    using xyf_sim::shared;
    using xyf_sim::Shared;
    shared->package_gc = xy_forever::usb_menu::idle_gc_state(); // B's idle collector, for the status
    knob_deliver();
    const uint32_t head = shared->real_head.load();
    uint32_t tail = shared->real_tail.load();
    for (; tail != head; ++tail) {
        const uint32_t e = shared->real_key[tail % Shared::real_keys];
        xyf_sim::log("menu: real key %u %s", e & 0xffu, e >> 8 & 1u ? "pressed" : "released");
        on_key(e & 0xffu, e >> 8 & 1u);
    }
    shared->real_tail.store(tail);
}

// ---- the screen: what each frame shows, logged as it changes ---------------------------------------------------------

// the saver's start and end ("saver: on at T ms", "saver: off at T ms: woken by ... after N frames"): saver_on,
// whether the log last saw it on; saver_frames, the frames it drew since.
bool saver_on = false;
uint32_t saver_frames = 0;
void saver_key(uint32_t key) { // saver::input took the key (on_key) or a knob turn (turn_knobs, key none)
    if (!saver_on) xyf_sim::log("saver: key %u released: goes nowhere", key);
    else if (key == xyf::saver::none)
        xyf_sim::log("saver: off at %u ms: woken by a knob turn after %u frames", device_ms(), saver_frames);
    else xyf_sim::log("saver: off at %u ms: woken by key %u after %u frames", device_ms(), key, saver_frames);
    saver_on = saver.on != 0;
}
void saver_pass() { // the pass's saver step (key_ui_menu.ipp saver_step)
    if (saver.on && !saver_on) {
        saver_frames = 0;
        xyf_sim::log("saver: on at %u ms (after %u ms)", device_ms(),
                     xyf::settings::saver_ms(xy_forever::usb_menu::settings().saver));
    } else if (!saver.on && saver_on)
        xyf_sim::log("saver: off at %u ms: busy after %u frames", device_ms(), saver_frames);
    saver_on = saver.on != 0;
}
// The progress screen: a full redraw ("progress: ..."), or the bar and its numbers ("mods bar: ...").
uint32_t plan_dots(const xyf::mods::Progress& r) {
    return xyf::ui::scale(400, xyf::mods::plan_bar(r), xyf::mods::bar_full); // the dots it lights (400: the whole bar)
}
void log_progress() {
    const xyf::mods::Progress& r = xy_forever::mods_io::progress();
    xyf_sim::log("progress: job=%u bar=%u phase=%u done=%u total=%u save=%u stage=%u cancel=%u screen=%u row=%u "
                 "ms=%u plan_now=%u plan_steps=%u dots=%u title=%s note=%s",
                 r.job, r.bar, r.job_phase, r.job_done, r.job_total, r.save, r.save_stage, r.cancel,
                 uint32_t(app.screen), app.main_selected, device_ms(), r.plan_now, r.plan_steps, plan_dots(r),
                 r.title ? r.title : "", r.note);
}
void log_bar() {
    const xyf::mods::Progress& r = xy_forever::mods_io::progress();
    xyf_sim::log("mods bar: job=%u bar=%u phase=%u done=%u total=%u ms=%u plan_now=%u plan_steps=%u dots=%u", r.job,
                 r.bar, r.job_phase, r.job_done, r.job_total, device_ms(), r.plan_now, r.plan_steps, plan_dots(r));
}
// A key the menu took (key_ui_keys.ipp dispatch) that changed what it shows: the page, its row and setting
// (settings.hpp Row, or a fact), or the line saying why a row is refused (while storage starts).
void log_key(xyf::menu::Action action) {
    if (action != xyf::menu::Action::redraw) return;
    if (app.note) xyf_sim::log("menu: line: %s", app.note);
    else
        xyf_sim::log("menu: screen %u row %u setting %u", uint32_t(app.screen), app.main_selected,
                     xyf::menu::settings_row(app));
}
// The menu leaves to boot: what it boots.
void log_boot(uint32_t once) {
    const xyf::catalog::Catalog* c = xy_forever::xyf_boot::catalog();
    if (once != ~0u) xyf_sim::log("menu: boots once %s", c && once < c->count ? c->items[once].id : "(none)");
    else
        xyf_sim::log("menu: boots the default %s",
                     c && c->default_index < c->count ? c->items[c->default_index].id : "(none)");
}

// One line of the log per thing shown, written when its text changes (Shown::log).
struct Shown {
    char text[512];
    bool log(const char* now) {
        if (!strcmp(now, text)) return false;
        snprintf(text, sizeof(text), "%s", now);
        xyf_sim::log("%s", now);
        return true;
    }
};
// What the last frame showed: its screen (screen.hpp), the USB mark and line, the Info page's image line, a where code.
xyf::screen::Kind drawn = xyf::screen::held;
uint32_t ui_screen = 0;
const char* ui_status = " ";
bool usb_seen = false, usb_hollow = false, mtp_hollow = false;
const char* image_logged = 0;
uint32_t where_logged = 0;
Shown status_line, bar_shown, picks_shown, shift_shown;
// A progress screen's frame: the plan's step, the dots lit and the count, as draw_progress takes them.
void log_bar_frame(const xyf::mods::Progress& r) {
    char line[160];
    snprintf(line, sizeof(line), "bar shown: step=%u dots=%u done=%u total=%u title=%s", r.plan_now, plan_dots(r),
             r.job_done, r.job_total, r.title ? r.title : "");
    bar_shown.log(line);
}
// A menu frame: home's firmware, or the selected setting's value.
void log_picks_frame() {
    char line[96];
    if (app.screen == xyf::menu::Screen::main)
        snprintf(line, sizeof(line), "frame: home firmware %s", app.firmware ? app.firmware->id : "-");
    else if (xyf::menu::in_settings(app.screen) && xyf::menu::settings_row(app) < xyf::settings::rows)
        snprintf(line, sizeof(line), "frame: setting %u is %u", xyf::menu::settings_row(app),
                 xyf::menu::setting_value(app, xyf::menu::settings_row(app)));
    else return;
    picks_shown.log(line);
    if (app.screen != xyf::menu::Screen::main) return;
    snprintf(line, sizeof(line), "frame: home shift %s",
             !app.shift_held         ? "up" :
             xyf::menu::applies(app) ? "held, m4 apply" :
                                       "held");
    shift_shown.log(line);
}
void present() {
    xyf::screen::Facts f = screen_facts();
    f.starting = ui_screen == 2;
    const xyf::screen::Kind kind = xyf::screen::kind(f); // held: no frame, the screen stays as it is
    if (kind == xyf::screen::held) return;
    presenting = 1;
    if (kind != drawn) xyf_sim::log("frame: %s at %u ms", xyf::screen::names[kind], device_ms());
    drawn = kind;
    if (kind == xyf::screen::saver) ++saver_frames;
    if (kind == xyf::screen::progress) log_bar_frame(xy_forever::mods_io::progress_now());
    if (kind == xyf::screen::menu) {
        menu_drawn();
        log_picks_frame();
    }
    namespace U = xy_forever::usb_menu;
    uint32_t done, total, unit;
    if (const uint32_t stage = kind == xyf::screen::uninstall ? U::uninstall_progress(done, total, unit) : 0) {
        static xyf::mods::Progress run; // as key_ui's draw_uninstall
        xyf::mods::uninstall_progress(run, U::uninstall_message(), stage, done, total, unit, xyf::clock::ms());
        log_bar_frame(run);
    }
    const uint32_t marks = U::host_marks(); // as key_ui's draw_screen: the marks, the lines, the question
    const bool seen = U::host_seen(), hollow = (marks & 4u) != 0, mtp = (marks & 8u) != 0;
    if (hollow != usb_hollow) xyf_sim::log("menu: usb mark %s at %u ms", hollow ? "hollow" : "solid", device_ms());
    if (mtp != mtp_hollow) xyf_sim::log("menu: mtp mark %s at %u ms", mtp ? "hollow" : "solid", device_ms());
    if (seen != usb_seen) xyf_sim::log("menu: usb mark %s at %u ms", seen ? "on" : "off", device_ms());
    if (U::host_activity() != usb_drawn_line)
        xyf_sim::log("menu: usb line: %s at %u ms", U::host_activity() ? U::host_activity() : "none", device_ms());
    usb_seen = seen;
    usb_hollow = hollow;
    mtp_hollow = mtp;
    usb_drawn = marks;
    usb_drawn_line = U::host_activity();
    image_drawn = U::image_label();
    trust_drawn = U::trust_prompt();
    if (kind == xyf::screen::menu && xyf::menu::about_shown(app) && image_drawn != image_logged)
        xyf_sim::log("menu: info image: %s at %u ms", image_drawn, device_ms());
    image_logged = kind == xyf::screen::menu && xyf::menu::about_shown(app) ? image_drawn : 0;
    if (where_shown != where_logged) {
        if (where_shown) xyf_sim::log("menu: where W%u shown at %u ms", where_shown, device_ms());
        else xyf_sim::log("menu: where W%u cleared at %u ms", where_logged, device_ms());
        where_logged = where_shown;
    }
    presented_at = cycles_div1024();
    presenting = 0;
}
// home's status line ("menu: line: ...") as the menu sets it: logged where a frame takes it.
void show(uint32_t screen, const char* status) {
    char line[512];
    snprintf(line, sizeof(line), "menu: line: %s", status ? status : "");
    if (screen == 0) status_line.log(line);
    ui_screen = screen;
    ui_status = status;
    present();
}

// ---- the end of a pass: the menu's state, logged as it changes; the pause ---------------------------------------------

Shown home_row, changes, rows, home_content, settings_record, knob_stats, pack_page;
void log_menu() {
    using xyf::menu::Screen;
    char now[512];
    snprintf(now, sizeof(now), "menu: home row: %s pending=%u; note=%s;", xyf::menu::boot_label(app),
             app.pending ? 1u : 0u, app.continue_note ? app.continue_note : "");
    home_row.log(now);
    // home's row and the list ("menu: changes Changes: 2: Content=on; Screen saver=off")
    int at = app.changes_count ? snprintf(now, sizeof(now), "menu: changes Changes: %u:", app.changes_count) :
                                 snprintf(now, sizeof(now), "menu: changes No changes:");
    for (uint32_t i = 0; i != app.changes_shown && at > 0 && at < int(sizeof(now)); ++i)
        at += snprintf(now + at, sizeof(now) - size_t(at), "%s %s=%s", i ? ";" : "", app.change_titles[i],
                       app.change_values[i]);
    changes.log(now);
    { // home's rows and Settings' sections ("menu: rows firmware content settings | ...")
        uint32_t shown[xyf::menu::main_items];
        const uint32_t n = xyf::menu::home_rows(app, shown);
        at = snprintf(now, sizeof(now), "menu: rows");
        for (uint32_t i = 0; i != n && at > 0 && at < int(sizeof(now)); ++i)
            at += snprintf(now + at, sizeof(now) - size_t(at), " %s", xyf::menu::main_label(app, shown[i]));
        for (uint32_t i = 0; i != xyf::settings::sections && at > 0 && at < int(sizeof(now)); ++i)
            at +=
                snprintf(now + at, sizeof(now) - size_t(at), "%s%s", i ? " " : " | ", xyf::settings::section_names[i]);
        rows.log(now);
    }
    if (app.screen == Screen::main) { // home's content value ("-": the packs not read)
        uint32_t on = 0;
        for (uint32_t i = 0; app.pack_ready && app.pack_flags && i != app.pack_count; ++i)
            on += app.pack_flags[i] & xyf::menu::pf_on ? 1u : 0u;
        if (app.pack_ready && app.pack_flags) snprintf(now, sizeof(now), "menu: home content: %u on", on);
        else snprintf(now, sizeof(now), "menu: home content: -");
        home_content.log(now);
    }
    { // the settings as the menu holds them (defaults until the record is read)
        const xyf::settings::Record& s = xy_forever::usb_menu::settings();
        snprintf(now, sizeof(now), "settings: confirm=%u power_on=%u usb=%u saver=%u newer=%u", s.confirm, s.power_on,
                 s.usb, s.saver, s.newer);
        settings_record.log(now);
    }
    { // knob_input's counts
        const xy_forever::knob_input::Result& k = xy_forever::knob_input::result;
        snprintf(now, sizeof(now),
                 "knob: read=%u frames=%u dropped=%u resyncs=%u skipped=%u idle=%u moves=%u max_read=%u "
                 "max_moves=%u",
                 k.pass_read, k.frames, k.dropped, k.resyncs, k.skipped, k.idle, k.moves, k.max_read, k.max_moves);
        knob_stats.log(now);
    }
    // the Content page (the list or a pack's page): reading (no rows yet), then its rows, the line, the budget
    const bool on_packs = app.screen == Screen::content || app.screen == Screen::pack;
    if (!on_packs) {
        pack_page.text[0] = 0;
        return;
    }
    if (!app.pack_ready) {
        pack_page.log("pack page: reading");
        return;
    }
    at = snprintf(now, sizeof(now), "pack page: %u rows, %s, %s", app.pack_count, app.disk_text ? app.disk_text : "",
                  app.screen == Screen::pack ? "a pack's page" : "the list");
    for (uint32_t i = 0; i < app.pack_count && at > 0 && at < int(sizeof(now)); ++i)
        at += snprintf(now + at, sizeof(now) - size_t(at), "|%s|%u|%u", app.pack_names[i], unsigned(app.pack_flags[i]),
                       i == app.pack_selected);
    if (!strcmp(now, pack_page.text)) return;
    snprintf(pack_page.text, sizeof(pack_page.text), "%s", now);
    if (app.pack_result) xyf_sim::log("pack result: %s", app.pack_result);
    for (uint32_t i = 0; i < app.pack_count; ++i)
        xyf_sim::log("pack row: %s | %u | %s | %s | %s | %s", app.pack_names[i], unsigned(app.pack_flags[i]),
                     i == app.pack_selected ? app.pack_facts[0] : "", i == app.pack_selected ? app.pack_facts[1] : "",
                     i == app.pack_selected ? app.pack_facts[2] : "", i == app.pack_selected ? app.pack_facts[3] : "");
    xyf_sim::log("pack page: %u rows, %s, %s", app.pack_count, app.disk_text ? app.disk_text : "",
                 app.screen == Screen::pack ? "a pack's page" : "the list");
}
// The device time at which ms_since(result.start_cycles) reaches ms (the clock steps no further than a timer's due).
uint64_t due_cycles(uint32_t ms) {
    uint32_t units = uint32_t((uint64_t(ms) * 8192u + 20u) / 21u); // ms_from_units' inverse, then exact
    while (xyf::clock::ms_from_units(units) < ms) ++units;
    while (units && xyf::clock::ms_from_units(units - 1) >= ms) --units;
    const uint32_t since = cycles_div1024() - result.start_cycles;
    const uint64_t now = xyf_sim::device_cycles();
    return units <= since ? now : ((now >> 10) + (units - since)) << 10;
}
// The end of a pass (key_ui_menu.ipp): its state logged, then B waits for USB data or its next timer (a held key's next
// repeat, home's passing line, the m4 hold's next step): the clock's steps stop there (host/sim/clock.cpp).
void pass_pause(bool) {
    log_menu();
    uint32_t due = held.key != xyf::key_repeat::none ? held.due_ms : 0;
    if (const uint32_t passing = xyf::menu::passing_due(app)) due = due && due < passing ? due : passing;
    if (const uint32_t hold = xyf::menu::hold_due(app)) due = due && due < hold ? due : hold;
    xyf_sim::cdc_wait(1, due ? due_cycles(due) : 0);
}

#include "../../target/ui/key_ui_menu.ipp"
}

namespace xy_forever { namespace key_ui {
void crash_disarm() {} // no vector: the screen is not hosted
#if defined(XYF_CRASH_TRIGGER)
bool crash_armed_now() { return where_screen != 0; } // as key_ui: armed while the menu has the screen
void crash_fault(uint32_t kind) { // no exception vector here: B stops answering
    xyf_sim::log("crash trigger: kind %u; the simulator has no fault or crash screen: B halts here", kind);
    xyf_sim::exit_processor(xyf_sim::exit_halt);
}
#endif
bool service_screen(const char* a, const char* b, const char* c, const char* d) {
    xyf_sim::log("screen: %s | %s | %s | %s", a ? a : "", b ? b : "", c ? c : "", d ? d : "");
    return true;
}
bool fault_screen(const char* a, const char* b) { return service_screen(a, b, "", ""); }
}}

// B's menu as key_ui.cpp runs it, without what needs the hardware: whether it is wanted, then the menu on the key link.
extern "C" void xy_forever_key_ui() {
    Result& r = result;
    r.version = 4;
    r.start_cycles = cycles_div1024();
    r.role = byte(role_byte);
    read_snapshot(r);
    r.stages = stage_snapshot;
    if (!menu_wanted(r)) return;
    r.stages |= stage_identity | stage_link; // the stock image is the authenticated one; the key link opens
    xyf_sim::log("menu (home): %s", xy_forever::xyf_boot::status());
    drawn = xyf::screen::held; // nothing drawn yet: the menu's first frame
    usb_seen = usb_hollow = mtp_hollow = false;
    usb_drawn_line = 0;
    image_logged = 0;
    saver_on = false;
    where_screen = 1; // as key_ui's crash_on: the menu has the screen
    r.link_ms = link_ms = ms_since(r.start_cycles);
    run_menu(r);
    where_screen = 0;
}

namespace xyf_sim {
// Control "knob", "knob_raw", "knob_jump" and "realkey" (runtime.hpp): the PSoC's frames and keys for B.
std::string input_command(const std::string& line, const char* verb) {
    if (!strcmp(verb, "knob") || !strcmp(verb, "knob_raw")) {
        static uint8_t seq = 0xc4; // the PSoC's frame counter (as measured)
        Shared::KnobFrame f = {};
        long count = 1;
        if (verb[4] == 0) { // knob ID DELTA [COUNT]: one record each
            long id = 0, delta = 0;
            if (sscanf(line.c_str(), "knob %ld %ld %ld", &id, &delta, &count) < 2 || id < 0 || id > 255)
                return "{\"ok\": false, \"error\": \"knob: ID DELTA [COUNT]\"}";
            const uint8_t bytes[] = {0x41, 0, 0x45, 3, uint8_t(id), uint8_t(uint16_t(delta) >> 8), uint8_t(delta)};
            f.length = sizeof(bytes);
            memcpy(f.bytes, bytes, sizeof(bytes));
        } else { // knob_raw HEX [COUNT]: exactly these bytes
            char hex[96] = "";
            sscanf(line.c_str(), "knob_raw %95s %ld", hex, &count);
            for (const char* h = hex; h[0] && h[1] && f.length < sizeof(f.bytes); h += 2) {
                unsigned byte = 0;
                if (sscanf(h, "%2x", &byte) != 1) return "{\"ok\": false, \"error\": \"knob_raw: bad hex\"}";
                f.bytes[f.length++] = uint8_t(byte);
            }
        }
        const uint32_t head = shared->knob_head.load(), tail = shared->knob_tail.load();
        if (count < 1 || head - tail + uint32_t(count) > Shared::knob_frames)
            return "{\"ok\": false, \"error\": \"knob: COUNT 1.., the mailbox holds 512\"}";
        for (long i = 0; i != count; ++i) {
            Shared::KnobFrame& slot = shared->knob_frame[(head + uint32_t(i)) % Shared::knob_frames];
            slot = f;
            if (verb[4] == 0) slot.bytes[1] = seq++;
        }
        shared->knob_head.store(head + uint32_t(count));
        return "{\"ok\": true}";
    }
    if (!strcmp(verb, "realkey")) { // realkey K P
        long key = -1, pressed = -1;
        if (sscanf(line.c_str(), "realkey %ld %ld", &key, &pressed) != 2 || key < 0 || key > 255 || pressed < 0 ||
            pressed > 1)
            return "{\"ok\": false, \"error\": \"realkey: K P\"}";
        const uint32_t head = shared->real_head.load();
        if (head - shared->real_tail.load() >= Shared::real_keys)
            return "{\"ok\": false, \"error\": \"realkey: mailbox full\"}";
        shared->real_key[head % Shared::real_keys] = uint32_t(key) | uint32_t(pressed) << 8;
        shared->real_head.store(head + 1);
        return "{\"ok\": true}";
    }
    long jump = 0;
    if (!strcmp(verb, "knob_jump") &&
        sscanf(line.c_str(), "knob_jump %ld", &jump) == 1) { // after the frames sent before it
        if (!shared->knob_jump) shared->knob_jump_at = shared->knob_head.load();
        shared->knob_jump += int32_t(jump);
        return "{\"ok\": true}";
    }
    return "{\"ok\": false, \"error\": \"unknown command\"}";
}
}
