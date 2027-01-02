// Part of key_ui.cpp: B's screen (what a picture draws), included in place; the screen's facts: key_ui_keys.ipp; how a
// picture is sent: key_ui_present.ipp.
#if defined(XYF_EMMC_PROBE)
const xyf::emmc_probe::Report* emmc_report XYF_DATA = nullptr;
#endif
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
uint32_t status_page XYF_DATA = 0;
const xyf::emmc_status::Report* status_report XYF_DATA = nullptr;
#endif
const char* volatile fault_line XYF_DATA = ""; // screen 4 (fault_screen)
// the line a frame shows (a notice, an error, the main menu's status), to the menu log (at most once per text
// and 30 s: a redraw or a progress count adds nothing). The one place the menu's own messages are drawn; what the USB
// service and its jobs say (say) is logged only.
void log_shown(const char* line) {
    if (line && *line && !(line[0] == ' ' && !line[1])) xy_forever::usb_menu::menu_log_shown("screen:", line);
}
// the uninstall's progress screen (mods_view.hpp uninstall_progress), in the plans' layout.
xyf::mods::Progress uninstall_run XYF_BOOT_ZERO = {};
bool draw_uninstall(uint16_t* fb, const char* line, const xyf::ui::Chrome& chrome, Drawn& d, xyf::gfx::Span& span) {
    uint32_t done, total, unit;
    const uint32_t stage = xy_forever::usb_menu::uninstall_progress(done, total, unit);
    if (!stage) return false;
    xyf::mods::uninstall_progress(uninstall_run, line, stage, done, total, unit, xyf::clock::ms());
    span = xyf::mods::draw_progress(fb, uninstall_run, &chrome, progress_way, d.mods);
    return true;
}
// the screen a frame shows (screen.hpp; the simulator's frame log asks the same).
xyf::screen::Kind screen_kind() {
    xyf::screen::Facts f = screen_facts();
    f.crash = crash_shown != 0;
    f.starting = ui_screen == 2;
    f.fault = ui_screen == 4;
    f.checking = f.checking || ui_screen == 5;
    return xyf::screen::kind(f);
}
// The parts of a page that move by themselves, over the page as d's buffer holds it: its columns.
xyf::gfx::Span draw_moving(uint16_t* fb, xyf::screen::Kind kind, Drawn& d) {
    namespace ui = xyf::ui;
    xyf::gfx::Span span = xyf::gfx::nothing;
    uint32_t at = checking_for ? checking_for : xyf::clock::ms(); // (the heartbeat from its start)
    bool stands = false, bar = app.hold;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    stands = bluetooth_works && !xyf::menu::bluetooth_runs(app);
    bar = bar || xyf::menu::bluetooth_runs(app);
    if (app.screen == xyf::menu::Screen::bluetooth) at -= bluetooth_since; // (the pulse too)
#endif
    if (ui::moves() && !stands) span = ui::light(fb, at);
    if (kind == xyf::screen::menu && bar) { // (beside a picture's dots)
        const xyf::gfx::Span held = xyf::menu::draw_hold(fb, app, d.hold);
        span.from = held.from;
        span.to = held.to;
    }
    const uint32_t hollow = xy_forever::usb_menu::host_marks() & 12u;
    if (hollow != d.hollow) {
        const xyf::gfx::Span marks = ui::host_marks(fb, (hollow & 4u) != 0, (hollow & 8u) != 0);
        if (marks.from < span.from) span.from = marks.from;
        if (marks.to > span.to) span.to = marks.to;
        d.hollow = hollow;
    }
    usb_drawn = (usb_drawn & 3u) | hollow;
    marks_blink = false;
    return span;
}
// The screen into fb, which holds d; the columns drawn. moving: only its moving part, if the rest is there already.
xyf::gfx::Span draw_screen(uint16_t* fb, xyf::screen::Kind kind, bool moving, Drawn& d) {
    using namespace xyf::ui;
    namespace xs = xyf::screen;
#if defined(XYF_EMMC_PROBE)
    if (emmc_report) {
        xyf::emmc_probe::draw(fb, *emmc_report);
        return xyf::gfx::whole;
    }
#endif
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
    if (status_page) {
        xyf::emmc_status::draw(fb, status_page - 1, status_report);
        return xyf::gfx::whole;
    }
#endif
    home_kept = 0;
    xyf::menu::hold_time(app, ms_since(result.start_cycles));
    if (kind == xs::saver) return xyf::saver::draw(fb, saver, d.saver); // (the menu's state stays under it)
    if (moving && d.page == page_now) return draw_moving(fb, kind, d);
    const uint32_t marks = xy_forever::usb_menu::host_marks();   // bit 0 USB, bit 1 MTP
    const char* const activity = xy_forever::usb_menu::host_activity();
    usb_drawn = marks;
    usb_drawn_line = activity;
    namespace U = xy_forever::usb_menu;
    const Chrome chrome = {U::version_label(),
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
    battery_drawn = xyf::battery::view();
    image_drawn = chrome.image;
    if (kind == xs::crash || kind == xs::fault) { // no marks and no activity: USB no longer answers
        const Chrome still = {chrome.version, false, 0, false, chrome.image, false, false, 0, 0, false, false};
        const char* const next = U::power_cycle_text();
        if (kind == xs::crash) xyf::crash::draw(fb, crash_text, next, &still); // key_ui_crash.ipp
        else draw_message(fb, product_name, picture_wrong, fault_title, fault_line, next, &still, 0);
        return xyf::gfx::whole;
    }
    if (kind == xs::starting) {
        log_shown(ui_status);
        draw_starting(fb, starting_what, starting_stays);
    } else if (kind == xs::checking) {
        log_shown("Checking storage.");
        draw_checking(fb);
    } else if (kind == xs::ask) { // Ask before USB control: m1 no, m4 yes
        log_shown("USB control: allow this computer? (asked)");
        namespace st = xyf::settings;
        draw_message(fb, "USB", picture_ask, st::ask_title, st::ask_line, 0, &chrome, st::ask_no, st::ask_yes);
    } else if (kind == xs::uninstall) { // its step, or its end
        const char* message = xy_forever::usb_menu::uninstall_message();
        if (!message) message = ""; // (ended since screen_kind asked)
        const char *title, *why, *next;
        const bool ended = U::uninstall_end(title, why, next);
        if (ended && !next) next = U::again_text(true); // no whole version left
        const Chrome quiet = {
            chrome.version, chrome.usb,   0,     chrome.mtp, chrome.image, chrome.hollow, chrome.mtp_hollow,
            chrome.battery, chrome.power, false, false}; // its line once
        log_shown(ended ? why : message);
        xyf::gfx::Span span;
        if (ended) draw_message(fb, "uninstall", picture_wrong, title, why, next, &quiet, "back"); // m1 back
        else if (draw_uninstall(fb, message, quiet, d, span)) return span;
    } else if (kind == xs::waiting) { // a first start, until the install page connects
        draw_waiting(fb, &chrome);
#if defined(XYF_FRAME_LOG)
        if (measured) draw_message(fb, "measured", xyf::ui::Picture(measured_picture), "", "", 0, &chrome, 0);
#endif
    } else if (kind == xs::progress) {                // the progress screen, from the home menu
        const Chrome quiet = {chrome.version, false, 0, false, chrome.image, false,
                              false,          0,     0, false, false}; // no marks
        return xyf::mods::draw_progress(fb, xy_forever::mods_io::progress_now(), &quiet, progress_way, d.mods);
    } else if (kind == xs::tutorial) {
        xyf::tutorial::draw(fb, lesson, chrome);
    } else {
        const char* status = ui_status;
        if (!status || !*status || (status[0] == ' ' && !status[1])) status = xy_forever::xyf_boot::status();
        char room[xyf::open_xy::problem_bytes];
        const char* const line = xyf::menu::status_line(app, status, &chrome, room);
        if (line != activity) log_shown(line); // (a computer's work has its own lines in the log)
        xyf::menu::draw(fb, app, status, &chrome);
    }
    d.mods.drawn = 0; // (the uninstall's end over its progress)
    d.page = page_now;
    d.hollow = marks & 12u;
    d.hold.on = 0;
    draw_moving(fb, kind, d);
    return xyf::gfx::whole;
}
