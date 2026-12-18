// Part of key_ui.cpp: B's screen (the screen model, the draw, the present), included in place.
// Screen model for the next present (set by show()).
volatile uint32_t ui_screen __attribute__((section(".data"))) = 0;
const char* volatile ui_status __attribute__((section(".data"))) = 0;
#if defined(XYF_SERVICE_SCREEN)
// Test 054: the USB service's own screen (b), screen 4; #187: titled "can't start" for a fault (fault_screen).
const char* volatile service_lines[4] __attribute__((section(".data"))) = {"", "", "", ""};
const char* volatile service_title __attribute__((section(".data"))) = "USB service";
const char* volatile service_foot __attribute__((section(".data"))) = "connected to a computer.";
#endif
// #187: the starting screen (screen 2): what starts (the catalog entry the menu chose: boot_entry, else the default)
// and why the menu did not run (0: it did).
const char* volatile starting_why __attribute__((section(".data"))) = 0;
uint32_t boot_entry __attribute__((section(".data"))) = ~0u;
char starting_what[64] __attribute__((section(".data"))) = "the OP-XY";
void starting_name() {
    const xyf::catalog::Catalog* c = xy_forever::xyf_boot::catalog();
    const uint32_t i = boot_entry != ~0u ? boot_entry : c ? c->default_index : ~0u;
    if (!c || i >= c->count) return;
    const xyf::catalog::Item& f = c->items[i];
    uint32_t at = 0;
    for (uint32_t k = 0; k != sizeof(f.name) && f.name[k] && at + 1 < sizeof(starting_what); ++k)
        starting_what[at++] = f.name[k];
    if (f.version[0] && at + 1 < sizeof(starting_what)) starting_what[at++] = ' ';
    for (uint32_t k = 0; k != sizeof(f.version) && f.version[k] && at + 1 < sizeof(starting_what); ++k)
        starting_what[at++] = f.version[k];
    starting_what[at] = 0;
}

#if defined(XYF_ONE_SESSION)
// The USB mark, activity line and image line on screen (set by draw_screen), and whether the menu loop has
// the screen (key_ui::host_view redraws only then). The image line counts only on the Info page, the one that
// shows it: it redraws when the image's hash settles (image_label's pointer changes) while it is open.
volatile uint32_t usb_drawn __attribute__((section(".data"))) = 0;
const char* volatile usb_drawn_line __attribute__((section(".data"))) = 0;
const char* volatile image_drawn __attribute__((section(".data"))) = 0;
volatile uint32_t menu_screen __attribute__((section(".data"))) = 0;
#if defined(XYF_SETTINGS)
volatile uint32_t trust_drawn __attribute__((section(".data"))) = 0;      // #65: the question on screen
#endif
bool usb_view_changed() {
#if defined(XYF_SETTINGS)
    if (xy_forever::usb_service::trust_prompt() != (trust_drawn != 0)) return true;
#endif
    return xy_forever::usb_service::host_marks() != usb_drawn ||
           xy_forever::usb_service::host_activity() != usb_drawn_line ||
           (xyf::menu::about_shown(app) && xy_forever::usb_service::image_label() != image_drawn);
}
#endif

// The framebuffer bytes a present flushes (draw_screen narrows it for a saver frame; present resets it).
uint32_t flush_from __attribute__((section(".data"))) = 0;
uint32_t flush_to __attribute__((section(".data"))) = framebuffer_bytes;
#if defined(XYF_SETTINGS)
uint32_t saver_corner __attribute__((section(".data"))) = 0;   // the last saver frame had a where code in its corner
// #315: a saver frame; after the first, only the mark's old and new boxes are drawn and flushed (their columns, which
// are one run of the column-major framebuffer). A where code in the corner (now or on the last frame): all of it.
void draw_saver(uint16_t* fb) {
#if defined(XYF_USB_SERVICE)
    const uint32_t corner = where_shown;
#else
    const uint32_t corner = 0;
#endif
    const xyf::saver::Span span = xyf::saver::draw(fb, saver, corner || saver_corner);
    saver_corner = corner;
    flush_from = uint32_t(xyf::gfx::width - 1 - span.to) * xyf::gfx::column_stride * 2u;
    flush_to = uint32_t(xyf::gfx::width - span.from) * xyf::gfx::column_stride * 2u;
}
#endif

// #356: the line a frame shows (a notice, an error, the main menu's status), to the menu log (at most once per text
// and 30 s: a redraw or a progress count adds nothing). The one place the menu's own messages are drawn; the USB
// service's (say) and jobs log themselves.
void log_shown(const char* line) {
#if defined(XYF_MENU_LOG)
    if (line && *line && !(line[0] == ' ' && !line[1])) xy_forever::usb_service::menu_log_shown("screen:", line);
#else
    (void)line;
#endif
}
#if defined(XYF_SETTINGS) && defined(XYF_SETTING_OPTIONS) && defined(XYF_MODS_PAGE)
// #418: the uninstall's progress screen (xyf_mods_view.hpp uninstall_progress), in the plans' layout.
xyf::mods::Progress uninstall_run __attribute__((section(".data"))) = {};
bool uninstall_runs() {
    uint32_t part, parts, done, total, unit;
    return xy_forever::usb_service::uninstall_progress(part, parts, done, total, unit) != 0;
}
bool draw_uninstall(uint16_t* fb, const char* line, const xyf::ui::Chrome& chrome) {
    uint32_t part = 0, parts = 1, done = 0, total = 0, unit = 0;
    const uint32_t step = xy_forever::usb_service::uninstall_progress(part, parts, done, total, unit);
    if (!step) return false;
    xyf::mods::uninstall_progress(uninstall_run, line, step, xy_forever::usb_service::uninstall_steps, part, parts,
                                  done, total, unit, xyf::clock::ms());
    xyf::mods::draw_progress(fb, uninstall_run, &chrome, mods_frame);
    return true;
}
#elif defined(XYF_MODS_PAGE)
bool uninstall_runs() { return false; }
#endif
// #455: the screen a frame shows (xyf_screen.hpp; the simulator's frame log asks the same): leaving, set when the menu
// leaves for a boot (only the starting screen from then on), and the kind of the last frame drawn.
volatile uint32_t leaving __attribute__((section(".data"))) = 0;
uint32_t drawn_kind __attribute__((section(".data"))) = xyf::screen::held;
// #456: and USB refuses anything new from then on (usb_service boot_claim)
void set_leaving(bool on) {
    leaving = on ? 1u : 0u;
#if defined(XYF_ONE_SESSION)
    xy_forever::usb_service::boot_claim(on);
#endif
}
xyf::screen::Kind screen_kind() {
    xyf::screen::Facts f = {};
    f.crash = crash_shown != 0;
    f.starting = ui_screen == 2;
    f.leaving = leaving != 0;
#if defined(XYF_SETTINGS)
    f.ask = xy_forever::usb_service::trust_prompt();
    f.uninstall = xy_forever::usb_service::uninstall_message() != 0;
    f.saver = saver.on != 0;
#endif
#if defined(XYF_SERVICE_SCREEN)
    f.service = ui_screen == 4;
#endif
#if defined(XYF_MODS_PAGE)
    f.converging = xy_forever::mods_io::converging();
    f.progress = xy_forever::mods_io::progress_shown();
    f.page = page_shown();
#endif
    return xyf::screen::kind(f);
}
void draw_screen(uint16_t* fb, xyf::screen::Kind kind) {
    using namespace xyf::ui;
    namespace xs = xyf::screen;
    drawn_kind = kind;
#if defined(XYF_ONE_SESSION)
    const uint32_t marks = xy_forever::usb_service::host_marks();   // 188: bit 0 USB, bit 1 MTP
    const char* const activity = xy_forever::usb_service::host_activity();
    usb_drawn = marks;
    usb_drawn_line = activity;
    namespace U = xy_forever::usb_service;
    const Chrome chrome = {U::version_label(), (marks & 1u) != 0, activity,
                           (marks & 2u) != 0,  U::image_label(),  (marks & 4u) != 0};
    image_drawn = chrome.image;
#else
    const Chrome chrome = {"", false, 0, false, "", false};
#endif
    if (kind == xs::crash) {                         // key_ui_crash.ipp: the marks off (USB no longer answers)
        const Chrome still = {chrome.version, false, 0, false, chrome.image, false};
#if defined(XYF_SETTING_OPTIONS)
        xyf::crash::draw(fb, crash_text, &still);        // #187: in the frame; #387: the cause and address big
#else
        draw_message(fb, xyf::crash::message(crash_text, &still));
#endif
        return;
    }
#if defined(XYF_SETTINGS)
    trust_drawn = xy_forever::usb_service::trust_prompt();
#endif
    if (kind == xs::starting) {
        log_shown(ui_status);
#if defined(XYF_SETTING_OPTIONS)
        draw_starting(fb, starting_what, starting_why); // #187
#else
        const Message bye = {"Starting", {ui_status}, 1, "", &chrome};
        draw_message(fb, bye);
#endif
#if defined(XYF_SETTINGS)
    } else if (kind == xs::ask) { // #65: Ask before USB control; #187: the question band, m1 no, m4 yes
        log_shown("USB control: allow this computer? (asked)");
        namespace st = xyf::settings;
        draw_ask(fb, st::ask_title, st::ask_line, "", st::ask_no, st::ask_yes);
    } else if (kind == xs::uninstall) { // #318: its step, or its end
        const char* message = xy_forever::usb_service::uninstall_message();
        if (!message) message = ""; // (ended since screen_kind asked)
        log_shown(message);
#if defined(XYF_SETTING_OPTIONS)
        const Chrome quiet = {chrome.version, chrome.usb,   0,
                              chrome.mtp,     chrome.image, chrome.hollow}; // #418: its line once
#if defined(XYF_MODS_PAGE)
        if (draw_uninstall(fb, message, quiet)) return;
#endif
        const char* const lines[1] = {message}; // its end: m1 (PLAY, STOP) back
        draw_lines(fb, "uninstall failed", lines, 1, "", &quiet, "back");
#else
        const Message progress = {"Uninstall XY Forever", {message}, 1, "", &chrome};
        draw_message(fb, progress);
#endif
    } else if (kind == xs::saver) {                  // #315: the screen saver (the menu's state stays under it)
        draw_saver(fb);
#endif
#if defined(XYF_SERVICE_SCREEN)
    } else if (kind == xs::service) {
        const char* const lines[4] = {service_lines[0], service_lines[1], service_lines[2], service_lines[3]};
#if defined(XYF_SETTING_OPTIONS)
        draw_lines(fb, service_title, lines, 4, service_foot, &chrome); // #187
#else
        const Message usb = {service_title,
                             {lines[0], lines[1], lines[2], lines[3]},
                             4,
                             "Connected to a computer (xyf_host.py)",
                             &chrome};
        draw_message(fb, usb);
#endif
#endif
#if defined(XYF_MODS_PAGE)
    } else if (kind == xs::progress) {                // #197: the progress screen, from the home menu
        const Chrome quiet = {chrome.version, false, 0, false, chrome.image, false}; // #456: no USB mark in a boot
        xyf::mods::draw_progress(fb, xy_forever::mods_io::progress_now(), &quiet, mods_frame); // #416: as of now
        return;
    } else if (kind == xs::mods) {
        log_shown(xyf::mods::bottom_line(xy_forever::mods_io::page()));
        xyf::mods::draw(fb, xy_forever::mods_io::page(), &chrome, mods_frame);
        return;
#endif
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
#if defined(XYF_SETTING_OPTIONS)
        if (app.screen == Screen::content || app.screen == Screen::pack)   // #292
            log_shown(app.pack_result ? app.pack_result : app.pack_note);
#endif
        xyf::menu::draw(fb, app, status, &chrome);
    }
#if defined(XYF_MODS_PAGE)
    mods_frame.drawn = 0;                            // anything else drawn: the page's next frame is full
#endif
}

// Same cache maintenance as the stock render (889eea0e -> 8803d000 FLUSH loop), over bytes from..to of it.
void flush_framebuffer(uint32_t fb, uint32_t from = 0, uint32_t to = framebuffer_bytes) {
    for (uint32_t a = fb + (from & ~31u); a < fb + to; a += 32) __asm__ volatile("FLUSH [%0];" : : "a"(a) : "memory");
    __asm__ volatile("SSYNC;" : : : "memory");
}

// Bounded: the stock 889eed4c spins until the DMA is idle, so check first. The DMA status is a system MMR: read
// with the anomaly 19000058 workaround (xyf_smmr.hpp, #314).
bool dma_idle(uint32_t limit_ms) {
    const uint32_t start = cycles_div1024();
    while (xyf::smmr::read32(display_dma_stat) & dma_running)
        if (ms_since(start) > limit_ms) return false;
    return true;
}

// #288 (key_ui.hpp Frames): one sample into last/min/max (min 0: no sample yet).
void sample(uint32_t value, uint32_t& last, uint32_t& low, uint32_t& high) {
    last = value;
    if (!low || value < low) low = value;
    if (value > high) high = value;
}

// #416: when the last frame was sent (cycles_div1024), and a present is running (a wait inside it draws nothing).
uint32_t presented_at __attribute__((section(".data"))) = 0;
volatile uint32_t presenting __attribute__((section(".data"))) = 0;
volatile uint32_t frame_sending __attribute__((section(".data"))) = 0; // #416: a frame's DMA was started (B only)
// #416: a plan's progress screen: a frame every frame_ms, about 25 a second, each about 3 ms of B's time (the draw and
// the transfer's start; the display DMA then runs on its own). #413: host work draws no progress (its frames cost the
// transfer's pace): the USB mark's turns say it advances (xyf_usb_pulse.hpp), at most four frames a second.
const uint32_t frame_ms = 40;
#if defined(XYF_ONE_SESSION) // (its callers': a stage-2 build has none)
bool frame_due(uint32_t every) { return ms_since(presented_at) >= every; }
#endif

// Finish the previous frame (its DMA done: the stock wait stops it and clears the busy flag), then draw the screen and
// start sending it. #416: the stock transfer returns once its DMA started (it took 15 ms of B's time while it ran to
// the end); the next present, the menu's end and B's reset (crash_disarm) wait for it, so nothing draws into the
// framebuffer while the DMA reads it.
void present() {
    const xyf::screen::Kind kind = screen_kind(); // #455: held: no frame, the screen stays as it is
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
    where_draw(reinterpret_cast<uint16_t*>(word(framebuffer)));    // a long wait's code (key_ui_where.ipp)
    flush_framebuffer(word(framebuffer), flush_from, flush_to);
    const uint32_t drawn = cycles_div1024();
    transfer(0);
    frame_sending = 1;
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
    frame_log_mark(mark_frame); // #415: sent
#endif
}

void show(uint32_t screen, const char* status) {
    ui_screen = screen;
    ui_status = status;
#if defined(XYF_ONE_SESSION)
    const uint64_t start = xyf::clock::cycles();   // #144: redraws while MTP traffic runs (usb_service drawn)
    present();
    xy_forever::usb_service::drawn(start);
#else
    present();
#endif
}
// A lost link ends the menu only when nothing can answer (#3): with USB on, B never resets itself; the
// live menu stays (its status line says so, commands that need A answer link) until a power cycle.
bool lost_ends_menu() {
#if defined(XYF_ONE_SESSION)
    return xy_forever::xyf_boot::link_lost() && !xy_forever::usb_service::home_usb();
#else
    return xy_forever::xyf_boot::link_lost();   // both boot built-in
#endif
}
