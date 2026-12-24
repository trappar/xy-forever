// Part of key_ui.cpp: B's screen (the draw, the present), included in place; the screen's facts: key_ui_keys.ipp.
// Screen model for the next present (set by show()).
volatile uint32_t ui_screen XYF_DATA = 0;
const char* volatile ui_status XYF_DATA = 0;
// the USB service's own screen (b), screen 4; titled "can't start" for a fault (fault_screen).
const char* volatile service_lines[4] XYF_DATA = {"", "", "", ""};
const char* volatile service_title XYF_DATA = "USB service";
const char* volatile service_foot XYF_DATA = "connected to a computer.";
// The framebuffer bytes a present flushes (draw_screen narrows it for a saver frame; present resets it).
uint32_t flush_from XYF_DATA = 0;
uint32_t flush_to XYF_DATA = framebuffer_bytes;
uint32_t saver_corner XYF_DATA = 0;   // the last saver frame had a where code in its corner
// a saver frame; after the first, only the mark's old and new boxes are drawn and flushed (their columns, which
// are one run of the column-major framebuffer). A where code in the corner (now or on the last frame): all of it.
void draw_saver(uint16_t* fb) {
    const uint32_t corner = where_shown;
    const xyf::saver::Span span = xyf::saver::draw(fb, saver, corner || saver_corner);
    saver_corner = corner;
    flush_from = uint32_t(xyf::gfx::width - 1 - span.to) * xyf::gfx::column_stride * 2u;
    flush_to = uint32_t(xyf::gfx::width - span.from) * xyf::gfx::column_stride * 2u;
}

// the line a frame shows (a notice, an error, the main menu's status), to the menu log (at most once per text
// and 30 s: a redraw or a progress count adds nothing). The one place the menu's own messages are drawn; the USB
// service's (say) and jobs log themselves.
void log_shown(const char* line) {
    if (line && *line && !(line[0] == ' ' && !line[1])) xy_forever::usb_menu::menu_log_shown("screen:", line);
}
// the uninstall's progress screen (mods_view.hpp uninstall_progress), in the plans' layout.
xyf::mods::Progress uninstall_run XYF_DATA = {};
bool draw_uninstall(uint16_t* fb, const char* line, const xyf::ui::Chrome& chrome) {
    uint32_t done, total, unit;
    const uint32_t stage = xy_forever::usb_menu::uninstall_progress(done, total, unit);
    if (!stage) return false;
    xyf::mods::uninstall_progress(uninstall_run, line, stage, done, total, unit, xyf::clock::ms());
    xyf::mods::draw_progress(fb, uninstall_run, &chrome, mods_frame);
    return true;
}
// the screen a frame shows (screen.hpp; the simulator's frame log asks the same).
xyf::screen::Kind screen_kind() {
    xyf::screen::Facts f = screen_facts();
    f.crash = crash_shown != 0;
    f.starting = ui_screen == 2;
    f.service = ui_screen == 4;
    return xyf::screen::kind(f);
}
// From present, after the screen: a long wait's label in the top-right corner (where.hpp draw).
void where_draw(uint16_t* fb) {
    if (where_shown) xyf::where::draw(fb, where_shown);
}
void draw_screen(uint16_t* fb, xyf::screen::Kind kind) {
    using namespace xyf::ui;
    namespace xs = xyf::screen;
    const uint32_t marks = xy_forever::usb_menu::host_marks();   // bit 0 USB, bit 1 MTP
    const char* const activity = xy_forever::usb_menu::host_activity();
    usb_drawn = marks;
    usb_drawn_line = activity;
    namespace U = xy_forever::usb_menu;
    const Chrome chrome = {U::version_label(), (marks & 1u) != 0,    activity,
                           (marks & 2u) != 0,  U::image_label(),     (marks & 4u) != 0,
                           (marks & 8u) != 0,  xyf::battery::mark(), xyf::battery::warning()};
    battery_drawn = xyf::battery::view();
    image_drawn = chrome.image;
    if (kind == xs::crash) {                         // key_ui_crash.ipp: the marks off (USB no longer answers)
        const Chrome still = {chrome.version, false, 0, false, chrome.image, false, false, 0, 0};
        xyf::crash::draw(fb, crash_text, &still);        // in the frame; the cause and address big
        return;
    }
    trust_drawn = xy_forever::usb_menu::trust_prompt();
    if (kind == xs::starting) {
        log_shown(ui_status);
        draw_starting(fb, starting_what, 0);
    } else if (kind == xs::ask) { // Ask before USB control; the question band, m1 no, m4 yes
        log_shown("USB control: allow this computer? (asked)");
        namespace st = xyf::settings;
        draw_ask(fb, st::ask_title, st::ask_line, "", st::ask_no, st::ask_yes);
    } else if (kind == xs::uninstall) { // its step, or its end
        const char* message = xy_forever::usb_menu::uninstall_message();
        if (!message) message = ""; // (ended since screen_kind asked)
        log_shown(message);
        const Chrome quiet = {chrome.version,    chrome.usb,     0,           chrome.mtp, chrome.image, chrome.hollow,
                              chrome.mtp_hollow, chrome.battery, chrome.power}; // its line once
        if (draw_uninstall(fb, message, quiet)) return;
        const char* const lines[1] = {message}; // its end: m1 (PLAY, STOP) back
        draw_lines(fb, "uninstall failed", lines, 1, "", &quiet, "back");
    } else if (kind == xs::saver) {                  // the screen saver (the menu's state stays under it)
        draw_saver(fb);
    } else if (kind == xs::service) {
        const char* const lines[4] = {service_lines[0], service_lines[1], service_lines[2], service_lines[3]};
        draw_lines(fb, service_title, lines, 4, service_foot, &chrome);
    } else if (kind == xs::progress) {                // the progress screen, from the home menu
        const Chrome quiet = {chrome.version, false, 0, false, chrome.image,
                              false,          false, 0, 0}; // no USB mark in a boot
        if (!xyf::mods::draw_progress(fb, xy_forever::mods_io::progress_now(), &quiet, mods_frame) && !where_shown)
            flush_to = 0;
        return;
    } else {
        const char* status = ui_status;
        if (!status || !*status || (status[0] == ' ' && !status[1])) status = xy_forever::xyf_boot::status();
        using xyf::menu::Screen;
        const char* note = app.screen == Screen::main ? xyf::menu::main_note(app) : 0;
        log_shown(app.screen == Screen::main ? (note ? note : status) :
                  app.screen == Screen::settings || app.screen == Screen::section || app.screen == Screen::setting ||
                          app.screen == Screen::uninstall ?
                                               app.settings_note :
                                               0);
        if (app.screen == Screen::content || app.screen == Screen::pack)
            log_shown(app.pack_result ? app.pack_result : app.pack_note);
        xyf::menu::draw(fb, app, status, &chrome);
    }
    mods_frame.drawn = 0;                            // anything else drawn: the progress screen's next frame is full
}

// Same cache maintenance as the stock render (889eea0e -> 8803d000 FLUSH loop), over bytes from..to of it.
void flush_framebuffer(uint32_t fb, uint32_t from = 0, uint32_t to = framebuffer_bytes) {
    for (uint32_t a = fb + (from & ~31u); a < fb + to; a += 32) XYF_FLUSH(a);
    XYF_SSYNC();
}

// Bounded: the stock 889eed4c spins until the DMA is idle, so check first. The DMA status is a system MMR: read
// with the anomaly 19000058 workaround (smmr.hpp).
bool dma_idle(uint32_t limit_ms) {
    const uint32_t start = cycles_div1024();
    while (xyf::smmr::read32(display_dma_stat) & dma_running)
        if (ms_since(start) > limit_ms) return false;
    return true;
}

// (key_ui.hpp Frames): one sample into last/min/max (min 0: no sample yet).
void sample(uint32_t value, uint32_t& last, uint32_t& low, uint32_t& high) {
    last = value;
    if (!low || value < low) low = value;
    if (value > high) high = value;
}

volatile uint32_t frame_sending XYF_DATA = 0; // a frame's DMA was started (B only)

// Finish the previous frame (its DMA done: the stock wait stops it and clears the busy flag), then draw the screen and
// start sending it. The stock transfer returns once its DMA started (it took 15 ms of B's time while it ran to
// the end); the next present, the menu's end and B's reset (crash_disarm) wait for it, so nothing draws into the
// framebuffer while the DMA reads it.
void present() {
    const xyf::screen::Kind kind = screen_kind(); // held: no frame, the screen stays as it is
    if (kind == xyf::screen::held) return;
    Result& r = result;
    Frames& f = frames;
    const uint32_t entry = cycles_div1024();
    if (!dma_idle(100)) {
        ++r.present_skips;
        return;
    }
    presenting = 1;
    wait_dma();
    if (byte(smc_dma_active)) {     // DMA idle without a done bit: flag is stale
        *reinterpret_cast<volatile uint8_t*>(smc_dma_active) = 0;
        r.present_skips += 0x10000u;
    }
    const uint32_t drawing = cycles_div1024();
    flush_from = 0;
    flush_to = framebuffer_bytes;
    draw_screen(reinterpret_cast<uint16_t*>(word(framebuffer)), kind); // full repaint (a saver frame: its boxes)
    if (kind == xyf::screen::progress && !flush_to) { // unchanged count, dots and text, no wait label
        presented_at = cycles_div1024(); // check again at the normal frame rate
        presenting = 0;
        return;
    }
    where_draw(reinterpret_cast<uint16_t*>(word(framebuffer)));    // a long wait's code (key_ui_where.ipp)
    flush_framebuffer(word(framebuffer), flush_from, flush_to);
    const uint32_t drawn = cycles_div1024();
    transfer(0);
    frame_sending = 1;
    if (kind == xyf::screen::menu) menu_drawn();
    const uint32_t sent = cycles_div1024();
    presented_at = sent;
    presenting = 0;
    if (byte(smc_dma_active)) ++r.presents;
    ++f.presents;
    sample(drawn - drawing, f.draw_last, f.draw_min, f.draw_max);
    sample(sent - drawn, f.transfer_last, f.transfer_min, f.transfer_max);
    sample(sent - entry, f.present_last, f.present_min, f.present_max);
    f.wait_last = drawing - entry;
    if (f.wait_last > f.wait_max) f.wait_max = f.wait_last;
#if defined(XYF_FRAME_LOG)
    frame_log_mark(mark_frame); // sent
#endif
}

void show(uint32_t screen, const char* status) {
    ui_screen = screen;
    ui_status = status;
    present();
}
