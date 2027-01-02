#if defined(XYF_BLE_PROBE) || defined(XYF_SIM)
#include "ui/ble_uart.hpp"
#endif
// B's menu in the simulator: key_ui's own keys and menu loop (target/ui/key_ui_keys.ipp, key_ui_where.ipp,
// key_ui_menu.ipp, compiled here as they are), on the hardware the simulator has. In place of key_ui.cpp's:
//  - the key link: the PSoC frames and keys its control queued ("knob", "realkey"), taken where the stock poll runs;
//  - the screen: nothing is drawn, but the menu's pages for a test that asks (XYF_SIM_PICTURES); a frame logs what it
//    shows as that changes ("frame: menu at N ms", the USB mark and line, a wait's where code), and the end of each pass
//    logs the menu's state as it changes (the page and row, home's rows, the changes list, the Sound packs page); the
//    loop's own events log where they happen (XYF_SIM_LOG);
//  - the pass's pause: B waits for USB data or the device time of its next timer (host/sim/clock.cpp cdc_wait);
//  - the PSoC's side of the battery (control "battery"): its answers into the stock receive queue, the side LED's colour;
//  - no stock identity check, crash vector, stack paint or key link teardown.
#include "runtime.hpp"
#include <array>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui/key_ui.hpp"
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
#include "ui/emmc_question.hpp"
#endif
#include "ui/frame.hpp"
#include "ui/emmc_page.hpp"
#include "ui/menu.hpp"
#include "ui/menu_view.hpp"
#include "ui/mods.hpp"
#include "ui/key_repeat.hpp"
#include "ui/battery.hpp"
#include "ui/ble_blocked.hpp"
#include "ui/knob_input.hpp"
#include "ui/saver.hpp"
#include "ui/motion.hpp"
#include "ui/tutorial.hpp"
#include "ui/screen.hpp"
#include "ui/pages.hpp"
#include "menu/usb_menu.hpp"
#include "boot/hand_over.hpp"
#include "boot/boot.hpp"
#include "boot/mods_io.hpp"
#include "boot/cold_layout.hpp"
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
bool dma_runs() { return xyf_sim::display_hangs(); } // no display; or one whose last picture never ends
bool page_ready() { return true; }
enum Picture { moves, changed, must };
void present(Picture picture);
void saver_key(uint32_t key);
void log_progress();
void log_key(xyf::menu::Action action);
}

namespace { // What the last frame showed: its screen (screen.hpp).
xyf::screen::Kind drawn = xyf::screen::held;
bool pulses = false; // the Bluetooth install page with its moving waves
const char* frame_named = 0; // as the log names it: the starting screen without a name is "logo"
}
namespace xyf { namespace ui { // (no picture is drawn here: the screens that always have one that moves)
bool moves() { return drawn == screen::ask || drawn == screen::waiting || drawn == screen::checking || pulses; }
}}
namespace {
#include "../../target/ui/key_ui_keys.ipp"
#include "../../target/ui/key_ui_where.ipp"

// ---- the key link: the PSoC's frames and keys ------------------------------------------------------------------------

// The PSoC frames the board holds for B (runtime.hpp) reach the stock receive queue where the stock poll
// runs in key_ui's loop: each into slot write % 128, the write index advanced, then the read index set to it (the
// poll pops them all; type 0x45 is dropped).
void knob_deliver() {
    using namespace xyf_sim;
    using xy_forever::knob_input::read_index;
    using xy_forever::knob_input::write_index;
    const uint32_t head = shared->knob_head.load();
    uint32_t tail = shared->knob_tail.load();
    if (tail == head) return;
    for (; tail != head; ++tail) {
        const uint32_t w = r32(write_index);
        memcpy(host(xy_forever::knob_input::queue + (w % 128) * xy_forever::knob_input::slot_bytes),
               shared->knob_frame[tail % Shared::knob_frames], Shared::knob_frame_bytes);
        w32(write_index, w + 1);
    }
    shared->knob_tail.store(tail);
    w32(read_index, r32(write_index));
}
// The poll (key_ui_keys.ipp read_keys): the knob frames into the stock queue (the knob reader takes them after it), the
// key events as the PSoC sends them (control "realkey K P": not injected) to on_key.
void poll_keys() {
    using xyf_sim::shared;
    using xyf_sim::Shared;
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
// The progress screen's full redraw ("progress: ...").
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
// A key the menu took (key_ui_keys.ipp dispatch) that changed what it shows: the page, Home's row and the setting, or the
// row of Device (settings.hpp Row), or the line saying why a row is refused (while storage starts).
void log_key(xyf::menu::Action action) {
    if (action != xyf::menu::Action::redraw) return;
    if (app.note) xyf_sim::log("menu: line: %s", app.note);
    else
        xyf_sim::log("menu: screen %u row %u setting %u", uint32_t(app.screen), app.main_selected,
                     app.screen == xyf::menu::Screen::device ? xyf::menu::part(app).first + app.device_selected :
                                                               app.settings_selected);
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
// What the last frame showed as well: the USB mark and line, the About page's image line, a where code.
uint32_t ui_screen = 0;
const char* ui_status = " ";
uint32_t battery_logged = 0;
bool usb_seen = false, usb_hollow = false, mtp_hollow = false;
const char* image_logged = 0;
Shown status_line, bar_shown, picks_shown, shift_shown, dot_pace;
// A progress screen's frame: the plan's step, the dots lit and the count, as draw_progress takes them.
void log_bar_frame(const xyf::mods::Progress& r) {
    char line[160];
    snprintf(line, sizeof(line), "bar shown: step=%u dots=%u done=%u total=%u title=%s", r.plan_now, plan_dots(r),
             r.job_done, r.job_total, r.title ? r.title : "");
    bar_shown.log(line);
    xyf::motion::head_for(progress_way, plan_dots(r) << 8, r.ms, false); // as draw_progress: the dot's way there
    if (moving_pace() == xyf::motion::work) dot_pace.log("progress: the dot moves");
}
// A menu frame: home's firmware, or the selected setting's value.
void log_picks_frame() {
    char line[96];
    if (app.screen == xyf::menu::Screen::main)
        snprintf(line, sizeof(line), "frame: home firmware %s", app.firmware ? app.firmware->id : "-");
    else if (app.screen == xyf::menu::Screen::settings && app.settings_selected < xyf::settings::rows)
        snprintf(line, sizeof(line), "frame: setting %u is %u", app.settings_selected,
                 xyf::menu::setting_value(app, app.settings_selected));
    else return;
    picks_shown.log(line);
    if (app.screen != xyf::menu::Screen::main) return;
    snprintf(line, sizeof(line), "frame: home shift %s",
             !app.shift_held         ? "up" :
             xyf::menu::applies(app) ? "held, m4 apply" :
                                       "held");
    shift_shown.log(line);
}
// The menu's page as key_ui draws it, added to the file XYF_SIM_PICTURES names when it differs from the last one: the
// device time (ms) and the battery's mark (two 32-bit words), then the framebuffer.
void keep_picture() {
    static const char* const path = getenv("XYF_SIM_PICTURES");
    if (!path) return;
    namespace U = xy_forever::usb_menu;
    static uint16_t last[xyf::gfx::framebuffer_halfwords], now[xyf::gfx::framebuffer_halfwords];
    const uint32_t marks = U::host_marks();
    const char* const activity = U::host_activity();
    const xyf::ui::Chrome chrome = {U::version_label(),
                                    (marks & 1u) != 0,
                                    activity,
                                    (marks & 2u) != 0,
                                    U::image_label(),
                                    (marks & 4u) != 0,
                                    (marks & 8u) != 0,
                                    xyf::battery::mark(),
                                    xyf::battery::warning(),
                                    U::host_alarm(activity),
                                    false};
    const char* status = ui_status;
    if (!status || !*status || (status[0] == ' ' && !status[1])) status = xy_forever::xyf_boot::status();
    xyf::menu::draw(now, app, status, &chrome);
    if (!memcmp(now, last, sizeof(now))) return;
    memcpy(last, now, sizeof(now));
    const uint32_t head[2] = {device_ms(), chrome.battery};
    if (FILE* const f = fopen(path, "ab")) {
        fwrite(head, sizeof(head), 1, f);
        fwrite(now, sizeof(now), 1, f);
        fclose(f);
    }
}
void present(Picture picture) {
    xyf::screen::Facts f = screen_facts();
    f.starting = ui_screen == 2;
    f.checking = f.checking || ui_screen == 5;
    const xyf::screen::Kind kind = xyf::screen::kind(f); // held: no frame, the screen stays as it is
    if (kind == xyf::screen::held) return;
    const bool asks = kind == xyf::screen::ask ? xy_forever::usb_menu::question_unseen() : drawn == xyf::screen::ask;
    if (picture == changed && !asks && !change_due()) // (as key_ui's)
        return owe_picture();
    presenting = 1;
    home_kept = 0;
    const char* const name = kind == xyf::screen::starting && !*starting_what ? "logo" : xyf::screen::names[kind];
    if (kind != drawn || name != frame_named) xyf_sim::log("frame: %s at %u ms", name, device_ms());
    drawn = kind;
    frame_named = name;
    if (kind == xyf::screen::saver) ++saver_frames;
    if (kind == xyf::screen::progress) log_bar_frame(xy_forever::mods_io::progress_now());
    if (kind == xyf::screen::starting) xyf_sim::log("menu: starting screen: %s | %s", starting_what, starting_stays);
    pulses = kind == xyf::screen::menu && app.screen == xyf::menu::Screen::bluetooth &&
             (app.bluetooth.phase == xyf::menu::Bluetooth::runs ||
              (app.bluetooth.phase == xyf::menu::Bluetooth::ready &&
               app.bluetooth.unfinished == xyf::menu::Bluetooth::App::none));
    if (pulses) ++xyf_sim::pulse_frames;
    if (kind == xyf::screen::menu) {
        menu_drawn();
        log_picks_frame();
        keep_picture();
    }
    namespace U = xy_forever::usb_menu;
    uint32_t done, total, unit;
    if (const uint32_t stage = kind == xyf::screen::uninstall ? U::uninstall_progress(done, total, unit) : 0) {
        static xyf::mods::Progress run; // as key_ui's draw_uninstall
        xyf::mods::uninstall_progress(run, U::uninstall_message(), stage, done, total, unit, xyf::clock::ms());
        log_bar_frame(run);
    }
    static const char* end_logged = nullptr;
    const char *title, *end = nullptr, *next = nullptr;
    if (kind == xyf::screen::uninstall && U::uninstall_end(title, end, next) && end != end_logged)
        xyf_sim::log("menu: uninstall end: %s | %s | %s", title, end, next ? next : U::again_text(true));
    end_logged = end;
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
    battery_drawn = xyf::battery::view();
    if (battery_drawn != battery_logged) {
        const char* const warning = xyf::battery::warning();
        const uint32_t mark = xyf::battery::mark();
        if (!mark) xyf_sim::log("menu: battery: not known");
        else
            xyf_sim::log("menu: battery: %u of %u%s%s%s%s", mark & xyf::ui::battery_level,
                         uint32_t(xyf::ui::battery_steps), mark & xyf::ui::battery_charging ? " charging" : "",
                         mark & xyf::ui::battery_low ? " low" : "", warning ? ": " : "", warning ? warning : "");
        battery_logged = battery_drawn;
    }
    image_drawn = U::image_label();
    trust_drawn = U::trust_prompt();
    if (kind == xyf::screen::ask) U::question_sent();
    if (kind == xyf::screen::menu && xyf::menu::about_shown(app) && image_drawn != image_logged)
        xyf_sim::log("menu: info image: %s at %u ms", image_drawn, device_ms());
    image_logged = kind == xyf::screen::menu && xyf::menu::about_shown(app) ? image_drawn : 0;
    presented_at = cycles_div1024();
    presenting = 0;
    picture_paid(0, false); // (nothing is drawn here: tests/native/present_test.cpp has pictures that take time)
}
// home's status line ("menu: line: ...") as the menu sets it: logged where a frame takes it.
void show(uint32_t screen, const char* status) {
    char line[512];
    snprintf(line, sizeof(line), "menu: line: %s", status ? status : "");
    if (screen == 0) status_line.log(line);
    ui_screen = screen;
    ui_status = status;
    present(screen ? must : changed);
}

// ---- the end of a pass: the menu's state, logged as it changes; the pause ---------------------------------------------

// Most passes have the same rows and counters. Compare them before formatting the lines.
template<class T, size_t N> struct LastValues {
    std::array<T, N> last{};
    bool seen = false;
    bool changed(const std::array<T, N>& values) {
        if (seen && last == values) return false;
        last = values;
        seen = true;
        return true;
    }
    template<class... Args> void log(const char* format, Args... args) {
        if (changed({args...})) xyf_sim::log(format, args...);
    }
};
LastValues<const char*, xyf::menu::main_items> rows;
LastValues<uint32_t, 5> settings_record;
LastValues<uint32_t, 9> knob_stats;
Shown home_row, changes, home_content, pack_page, mods_page, mods_about;
void log_menu() {
    using xyf::menu::Screen;
    char now[512];
    snprintf(now, sizeof(now), "menu: home row: %s pending=%u; note=%s;", xyf::menu::boot_label(app),
             app.pending ? 1u : 0u, app.continue_note ? app.continue_note : "");
    home_row.log(now);
    // home's row and the list ("menu: changes Changes: 2: Content=on; Screen saver=off")
    const uint32_t count = app.changes ? xyf::changes::total(*app.changes) : 0;
    int at = count ? snprintf(now, sizeof(now), "menu: changes Changes: %u:", count) :
                     snprintf(now, sizeof(now), "menu: changes No changes:");
    for (uint32_t i = 0; app.changes && i != app.changes->count && at > 0 && at < int(sizeof(now)); ++i)
        at += snprintf(now + at, sizeof(now) - size_t(at), "%s %s=%s", i ? ";" : "",
                       xyf::changes::title(app.changes->rows[i]), xyf::menu::change_value(app, app.changes->rows[i]));
    changes.log(now);
    { // home's rows, Settings' and Device's ("menu: rows firmware content settings | ...")
        uint32_t shown[xyf::menu::main_items];
        const uint32_t n = xyf::menu::home_rows(app, shown);
        std::array<const char*, xyf::menu::main_items> labels{};
        for (uint32_t i = 0; i != n; ++i) labels[i] = xyf::menu::main_label(app, shown[i]);
        if (rows.changed(labels)) { // main_label and the settings row names are static strings
            at = snprintf(now, sizeof(now), "menu: rows");
            for (uint32_t i = 0; i != n && at > 0 && at < int(sizeof(now)); ++i)
                at += snprintf(now + at, sizeof(now) - size_t(at), "%s %s", i ? "," : "", labels[i]);
            for (uint32_t i = 0; i != xyf::settings::page_rows && at > 0 && at < int(sizeof(now)); ++i)
                at +=
                    snprintf(now + at, sizeof(now) - size_t(at), "%s%s", i ? ", " : " | ", xyf::settings::row_names[i]);
            xyf_sim::log("%s", now);
        }
    }
    if (app.screen == Screen::main) { // home's content value ("-": the packs not read)
        uint32_t on = 0;
        for (uint32_t i = 0; app.pack_ready && app.pack_flags && i != app.pack_count; ++i)
            on += app.pack_flags[i] & xyf::menu::pf_on ? 1u : 0u;
        if (app.pack_failed) snprintf(now, sizeof(now), "menu: home packs: can't read");
        else if (app.pack_ready && app.pack_flags) snprintf(now, sizeof(now), "menu: home packs: %u on", on);
        else snprintf(now, sizeof(now), "menu: home packs: -");
        home_content.log(now);
    }
    { // the settings as the menu holds them (defaults until the record is read)
        const xyf::settings::Record& s = xy_forever::usb_menu::settings();
        settings_record.log("settings: confirm=%u power_on=%u usb=%u saver=%u newer=%u", s.confirm, s.power_on, s.usb,
                            s.saver, s.newer);
    }
    { // knob_input's counts
        const xy_forever::knob_input::Result& k = xy_forever::knob_input::result;
        knob_stats.log("knob: read=%u frames=%u dropped=%u resyncs=%u skipped=%u idle=%u moves=%u max_read=%u "
                       "max_moves=%u",
                       k.pass_read, k.frames, k.dropped, k.resyncs, k.skipped, k.idle, k.moves, k.max_read,
                       k.max_moves);
    }
    if (xyf::menu::on_mods(app.screen)) { // the selected mod as its page says it
        namespace ox = xyf::open_xy;
        char why[ox::problem_bytes];
        const ox::Row* r = xyf::menu::selected_mod(app);
        const char* bad =
            r ? ox::problem(*app.mods, app.mods->list[app.mods_selected], ox::unchanged(*app.mods), why) : 0;
        const char* line = app.mods_line              ? app.mods_line :
                           app.mods_note              ? app.mods_note :
                           app.mods && app.mods->held ? ox::held_line(*app.mods) :
                                                        "";
        if (!app.mods) snprintf(now, sizeof(now), "mods page: reading");
        else
            snprintf(now, sizeof(now), "mods page: %u mods, %u on, settings %u, %s %u|%s|%s|%s|%s|%s|%s",
                     app.mods->files, ox::count_on(*app.mods), app.mods->settings, ox::filter_names[app.mods->filter],
                     app.mods->shown, r ? r->id : "", r ? r->name : "", r ? r->kind : "",
                     !r           ? "" :
                     ox::gone(*r) ? "delete" :
                     ox::on(*r)   ? "on" :
                                    "off",
                     bad ? bad : "", line);
        mods_page.log(now);
        const char* const about = xyf::menu::selected_about(app);
        snprintf(now, sizeof(now), "mods about: %s: %s", r ? r->id : "", about && *about ? about : "-");
        mods_about.log(now);
    }
    // the Sound packs page (the list or a pack's page): reading (no rows yet), then its rows, the line, the budget
    const bool on_packs = app.screen == Screen::content;
    if (!on_packs) {
        pack_page.text[0] = 0;
        return;
    }
    if (!app.pack_ready) {
        pack_page.log("pack page: reading");
        return;
    }
    if (app.pack_failed) {
        snprintf(now, sizeof(now), "pack page: %s", app.pack_note ? app.pack_note : "failed");
        pack_page.log(now);
        return;
    }
    at = snprintf(now, sizeof(now), "pack page: %u rows, %s", app.pack_count, app.disk_text ? app.disk_text : "");
    for (uint32_t i = 0; i < app.pack_count && at > 0 && at < int(sizeof(now)); ++i)
        at += snprintf(now + at, sizeof(now) - size_t(at), "|%s|%u|%u|%u", app.pack_names[i],
                       unsigned(app.pack_flags[i]), app.pack_kib[i], i == app.pack_selected);
    if (!strcmp(now, pack_page.text)) return;
    snprintf(pack_page.text, sizeof(pack_page.text), "%s", now);
    if (app.pack_result) xyf_sim::log("pack result: %s", app.pack_result);
    for (uint32_t i = 0; i < app.pack_count; ++i)
        xyf_sim::log("pack row: %s | %u | %u KiB%s", app.pack_names[i], unsigned(app.pack_flags[i]), app.pack_kib[i],
                     i == app.pack_selected ? " | selected" : "");
    xyf_sim::log("pack page: %u rows, %s", app.pack_count, app.disk_text ? app.disk_text : "");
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
// repeat, home's passing line, the m2 hold's end, the tutorial's page gone): the clock's steps stop there (host/sim/clock.cpp).
void pass_pause(bool) {
    log_menu();
    uint32_t due = held.key != xyf::key_repeat::none ? held.due_ms : 0;
    if (const uint32_t passing = xyf::menu::passing_due(app)) due = due && due < passing ? due : passing;
    if (const uint32_t hold = xyf::menu::hold_due(app)) due = due && due < hold ? due : hold;
    if (const uint32_t next = xyf::tutorial::due(lesson)) due = due && due < next ? due : next;
    xyf_sim::cdc_wait(1, due ? due_cycles(due) : 0);
}

bool display_checked() { return true; }
void display_finish() { xyf_sim::log("display: the OS's"); }
#include "../../target/ui/key_ui_menu.ipp"
}

namespace xy_forever { namespace key_ui {
uint32_t frame_shown() { return xyf_sim::r32(0x8803dc58u); } // one framebuffer here
void crash_disarm() {} // no vector: the screen is not hosted
#if defined(XYF_FRAME_LOG)
void frame_lap(uint32_t) {}
void frame_log_mark(FrameMark) {}
#endif
#if defined(XYF_CRASH_TRIGGER)
bool crash_armed_now() { return where_screen != 0; } // as key_ui: armed while the menu has the screen
void crash_fault(uint32_t kind) { // no exception vector here: B stops answering
    xyf_sim::log("crash trigger: kind %u; the simulator has no fault or crash screen: B halts here", kind);
    xyf_sim::exit_processor(xyf_sim::exit_halt);
}
#endif
void emmc_snapshot(const xyf::emmc_probe::Report& r) {
    xyf_sim::log("eMMC: B report %08x %08x %08x %08x %08x %08x %u Kbit", r.flags, r.command, r.raw, r.mask, r.irq,
                 r.card, r.cache_kbit);
    if (const char* path = getenv("XYF_SIM_PICTURES")) {
        static uint16_t fb[xyf::gfx::framebuffer_halfwords];
        xyf::emmc_probe::draw(fb, r);
        if (FILE* file = fopen(path, "ab")) {
            const uint32_t stamp[2] = {device_ms(), 0};
            fwrite(stamp, sizeof(stamp), 1, file);
            fwrite(fb, sizeof(fb), 1, file);
            fclose(file);
        }
    }
}
void emmc_result(uint32_t stage, const xyf::emmc_status::Report* r) {
    if (r)
        xyf_sim::log("CMD13 result %08x %08x %08x %08x %08x %08x", r->flags, r->command, r->raw, r->mask, r->irq,
                     r->response);
    else xyf_sim::log("CMD13 page %u", stage);
    if (const char* path = getenv("XYF_SIM_PICTURES")) {
        static uint16_t fb[xyf::gfx::framebuffer_halfwords];
        xyf::emmc_status::draw(fb, stage, r);
        if (FILE* file = fopen(path, "ab")) {
            const uint32_t stamp[2] = {device_ms(), 0};
            fwrite(stamp, sizeof(stamp), 1, file);
            fwrite(fb, sizeof(fb), 1, file);
            fclose(file);
        }
    }
}
#include "../../target/ui/key_ui_emmc.ipp"
bool fault_screen(const char* line) {
    xyf_sim::log("screen: %s | %s | %s", fault_title, line, xy_forever::usb_menu::power_cycle_text());
    return true;
}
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
    battery_logged = 0;
    saver_on = false;
    first_picture();
    where_screen = 1; // as key_ui's crash_on: the menu has the screen
    r.link_ms = link_ms = ms_since(r.start_cycles);
    run_menu(r);
    where_screen = 0;
}

namespace xyf_sim {
// The PSoC says USB changed: B reads the battery again.
void usb_changed() {
    const uint32_t head = shared->knob_head.load();
    const uint8_t bytes[Shared::knob_frame_bytes] = {0x41, 0, uint8_t(xyf::battery::says_usb)};
    memcpy(shared->knob_frame[head % Shared::knob_frames], bytes, sizeof(bytes));
    shared->knob_head.store(head + 1);
}
// A message B sent to the PSoC: its two battery questions are answered into the stock receive queue as the stock UART
// handler stores a frame (and the stock poll pops it); the LED's colour is kept for status; 0x96 drops USB.
void psoc_message(uint32_t type, const uint8_t* payload, uint32_t length) {
    namespace B = xyf::battery;
    using namespace xy_forever::knob_input;
    if (type == B::ask_led && length == 4 && payload[0] == 3) {
        const int32_t led = payload[1] << 16 | payload[2] << 8 | payload[3];
        if (shared->led.exchange(led) != led) log("led: %06x", unsigned(led));
        return;
    }
    if (type == B::ask_roles && !length) {
        if (shared->battery_turns && !--shared->battery_turns) {
            shared->battery_supplies = 0;
            shared->battery_ma = 640;
        }
        log("PSoC: 0x96: %s at %u ms", shared->battery_supplies ? "supplies" : "takes power", device_ms());
        shared->usb_bus_resets.fetch_add(1); // as control "unplug"
        usb_changed();
        return;
    }
    if ((type != B::ask_battery && type != B::ask_power) || length) crash("PSoC message %02x is not simulated", type);
    if (shared->battery_silent) return;
    const int32_t ma = shared->battery_ma, mv = 4050;
    const bool supplies = shared->battery_supplies != 0;
    const uint8_t limit = uint8_t(shared->battery_limit_ma / 10);
    const uint8_t battery[] = {0x41,
                               0,
                               uint8_t(B::says_battery),
                               7,
                               1,
                               uint8_t(shared->battery_percent),
                               31,
                               uint8_t(uint32_t(ma) >> 8),
                               uint8_t(ma),
                               uint8_t(mv >> 8),
                               uint8_t(mv)};
    const uint8_t power[] = {0x41, 0, uint8_t(B::says_power), 2, uint8_t(supplies), uint8_t(supplies ? 1 : limit)};
    const uint32_t w = r32(write_index);
    memcpy(host(queue + (w % slots) * slot_bytes), type == B::ask_battery ? battery : power,
           type == B::ask_battery ? sizeof(battery) : sizeof(power));
    w32(write_index, w + 1);
    w32(read_index, w + 1);
    active(); // a next pass, which takes it
}
// Control "knob", "realkey" and "battery" (runtime.hpp): the PSoC's frames and keys for B, and its battery.
std::string input_command(const std::string& line, const char* verb) {
    if (!strcmp(verb, "knob")) { // knob ID DELTA [COUNT]: one record each
        static uint8_t seq = 0xc4; // the PSoC's frame counter (as measured)
        long id = 0, delta = 0, count = 1;
        if (sscanf(line.c_str(), "knob %ld %ld %ld", &id, &delta, &count) < 2 || id < 0 || id > 255)
            return "{\"ok\": false, \"error\": \"knob: ID DELTA [COUNT]\"}";
        const uint32_t head = shared->knob_head.load(), tail = shared->knob_tail.load();
        if (count < 1 || head - tail + uint32_t(count) > Shared::knob_frames)
            return "{\"ok\": false, \"error\": \"knob: COUNT 1.., the mailbox holds 512\"}";
        for (long i = 0; i != count; ++i) {
            const uint8_t bytes[] = {0x41, seq++, 0x45, 3, uint8_t(id), uint8_t(uint16_t(delta) >> 8), uint8_t(delta)};
            static_assert(sizeof(bytes) == Shared::knob_frame_bytes, "a knob record's frame");
            memcpy(shared->knob_frame[(head + uint32_t(i)) % Shared::knob_frames], bytes, sizeof(bytes));
        }
        shared->knob_head.store(head + uint32_t(count));
        return "{\"ok\": true}";
    }
    if (!strcmp(verb, "battery")) { // battery PERCENT MA [SUPPLIES [LIMIT_MA]], or battery none
        int percent = 0, ma = 0, supplies = 0, limit = 1200;
        const bool none = line == "battery none";
        if (!none && (sscanf(line.c_str(), "battery %d %d %d %d", &percent, &ma, &supplies, &limit) < 2 ||
                      percent < 0 || percent > 100 || ma < -32768 || ma > 32767 || limit < 0 || limit > 2550))
            return "{\"ok\": false, \"error\": \"battery: PERCENT MA [SUPPLIES [LIMIT_MA]], or none\"}";
        shared->battery_silent = none;
        if (!none) {
            shared->battery_percent = percent;
            shared->battery_ma = ma;
            shared->battery_supplies = supplies != 0;
            shared->battery_limit_ma = limit;
        }
        usb_changed();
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
    return "{\"ok\": false, \"error\": \"unknown command\"}";
}
}
