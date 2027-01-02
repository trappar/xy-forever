// Part of key_ui.cpp: a picture drawn and sent, with two framebuffers in turn: one is drawn while the display's DMA reads
// the other. Included in place; tests/native/present_test.cpp includes it on a display of its own. The includer provides:
//  - buffer(i): framebuffer 0 (the stock one) or 1; flush(i, from, to): its bytes from..to out of the cache;
//  - dma_idle(ms), dma_runs(), wait_dma(), dma_busy(), clear_busy(), transfer(i): the stock display path;
//  - screen_kind(), draw_screen(fb, kind, moving, d), owe_picture(), menu_drawn(), presenting, trust_drawn;
//  - key_ui_pace.ipp: when a picture may be drawn.
// The rules (docs/hardware/display.md): nothing is drawn into a buffer that is being sent, and every line drawn is flushed before the next picture.
// An OS finds the last picture in buffer 0, where its display start sends from (display_finish).

// Screen model for the next present (set by show()).
volatile uint32_t ui_screen XYF_DATA = 0;
const char* volatile ui_status XYF_DATA = 0;

// What a buffer holds, so that a picture draws only what changed in it: the kind of screen, the page (page_now when it
// was drawn whole, 0: not whole), the progress screen's and the saver's own records.
struct Drawn {
    uint32_t kind, page, hollow; // hollow: the marks that are (usb_menu host_marks bits 2 and 3)
    xyf::mods::Frame mods;
    xyf::saver::Drawn saver;
    xyf::ui::Hold hold; // the held key's bar
};
Drawn drawn_in[2] XYF_BOOT_ZERO = {};
uint32_t page_now XYF_DATA = 0; // counts the pictures that are not a moving screen's next one
volatile uint32_t shown XYF_DATA = 0; // the buffer sent last
volatile uint32_t frame_sending XYF_DATA = 0; // a picture's DMA was started (B only)

// (key_ui.hpp Frames): one sample into last/min/max (min 0: no sample yet).
void sample(uint32_t value, uint32_t& last, uint32_t& low, uint32_t& high) {
    last = value;
    if (!low || value < low) low = value;
    if (value > high) high = value;
}

void copy_buffer(uint32_t to) { // the other one as it is, not flushed yet
    const uint32_t* const from = reinterpret_cast<const uint32_t*>(buffer(to ^ 1u));
    uint32_t* const at = reinterpret_cast<uint32_t*>(buffer(to));
    for (uint32_t i = 0; i != framebuffer_bytes / 4; ++i) at[i] = from[i];
}

// Columns from..to of the screen are one run of the framebuffer, the last one first.
void flush_columns(uint32_t buffer, int from, int to) {
    const uint32_t bytes = xyf::gfx::column_stride * 2u;
    flush(buffer, uint32_t(xyf::gfx::width - 1 - to) * bytes, uint32_t(xyf::gfx::width - from) * bytes);
}

// Draw the screen into the buffer that is not on its way to the display, wait until the last picture is out (its DMA
// done: the stock wait stops it and clears the busy flag), then start sending this one. The stock transfer returns once
// its DMA started; the next picture, the menu's end and B's reset (crash_disarm) wait for it.
// The crash and fault screens come from anywhere, so they wait first and take buffer 0.
void present(Picture picture) {
    const bool moving = picture == moves;
    const xyf::screen::Kind kind = screen_kind(); // held: no frame, the screen stays as it is
    if (kind == xyf::screen::held) return;
    Result& r = result;
    Frames& f = frames;
    const uint32_t entry = cycles_div1024();
    const bool last = kind == xyf::screen::crash || kind == xyf::screen::fault;
    if (last && !dma_idle(100)) {
        ++r.present_skips;
        return;
    }
    // The question at once, as keys wait for it, and so the page after it, as the keys are that page's again.
    const bool on_glass = drawn_in[shown].kind == uint32_t(xyf::screen::ask),
               asks = kind == xyf::screen::ask ? xy_forever::usb_menu::question_unseen() : on_glass;
    if (picture == changed && !asks && !change_due()) return owe_picture();
    presenting = 1;
    if (!moving) ++page_now;
    const uint32_t to = last ? 0u : shown ^ 1u;
    Drawn &d = drawn_in[to], &before = drawn_in[to ^ 1u];
    if (last || d.kind != uint32_t(kind)) d.page = d.mods.drawn = d.saver.on = d.hold.on = 0;
    // A page that only moves is the same in both buffers: copied, not drawn again from facts that may be newer.
    const bool copied = moving && d.page != page_now && before.page == page_now && before.kind == uint32_t(kind);
    if (copied) {
        copy_buffer(to);
        d = before;
    }
    d.kind = kind;
    xyf::gfx::Span span = draw_screen(buffer(to), kind, moving, d);
    // Nothing new for this buffer is not enough: the display shows the other one.
    const bool same = moving && xyf::gfx::empty(span) && before.page == page_now && before.hollow == d.hollow &&
                      xyf::ui::same_light(buffer(to), buffer(to ^ 1u));
    if (copied) span = xyf::gfx::whole;
    if (span.dots[0] | span.dots[1]) { // single dots of a picture of dots
        for (int i = 0; i != 59; ++i)
            if (span.dots[i >> 5] >> (i & 31) & 1u) flush_columns(to, 6 + i * 8, 9 + i * 8);
    }
    if (span.to >= span.from) flush_columns(to, span.from, span.to);
    const uint32_t drawn = cycles_div1024();
#if defined(XYF_DISPLAY_SYNC)
    const bool hold = kind == xyf::screen::menu && app.hold;
    const bool animate = !last && !asks && (hold || xyf::ui::moves() || kind == xyf::screen::saver);
    const bool first = before.kind != uint32_t(kind) || (hold && !before.hold.on);
    if (animate && first) xyf::display_sync::begin(sync_state);
    const bool align = animate && panel_pace();
    if (align && !sync_pin.enabled()) sync_state.misses = xyf::display_sync::give_up;
#else
    const bool align = false;
#endif
    if ((d.mods.drawn && before.mods.drawn && xyf::mods::same(d.mods, before.mods)) || same) {
#if defined(XYF_DISPLAY_SYNC)
        // A fade can stay on one shade for several refreshes. Keep its phase even without a transfer.
        if (align) xyf::display_sync::align(sync_state, sync_pin, false, presented_at);
#endif
        presented_at = align ? cycles_div1024() : drawn; // check again at the normal frame rate
        presenting = 0;
        picture_paid(drawn - entry, false);
        return;
    }
    if (!dma_idle(100)) { // (at once for a moving picture, and for any while something runs: none was due before)
        ++r.present_skips;
        presenting = 0;
        return;
    }
    wait_dma();
    if (dma_busy()) { // DMA idle without a done bit: flag is stale
        clear_busy();
        r.present_skips += 0x10000u;
    }
#if defined(XYF_DISPLAY_SYNC)
    if (align) xyf::display_sync::align(sync_state, sync_pin, first, presented_at);
#endif
    const uint32_t ready = cycles_div1024();
    frame_sending = 1;
    transfer(to);
    const uint32_t sent = cycles_div1024();
    if (dma_busy()) { // it started: this buffer is the display's now
        shown = to;
        ++r.presents;
        trust_drawn = xy_forever::usb_menu::trust_prompt();
        if (kind == xyf::screen::ask) xy_forever::usb_menu::question_sent();
        if (kind == xyf::screen::menu) menu_drawn();
    }
    // A moving screen's pictures keep the display's rhythm: a little late once, the next one is not late too.
    const uint32_t apart = sent - presented_at;
    presented_at = moving && !align && apart > xyf::motion::tick && apart < xyf::motion::tick + 800u ?
                       presented_at + xyf::motion::tick :
                       sent;
    presenting = 0;
    picture_paid(sent - entry, true);
    ++f.presents;
    sample(drawn - entry, f.draw_last, f.draw_min, f.draw_max);
    sample(sent - ready, f.transfer_last, f.transfer_min, f.transfer_max);
    sample(sent - entry, f.present_last, f.present_min, f.present_max);
    f.wait_last = ready - drawn;
    if (f.wait_last > f.wait_max) f.wait_max = f.wait_last;
#if defined(XYF_FRAME_LOG)
    frame_log_mark(mark_frame); // sent
#endif
}

// Both buffers hold the page shown: its next moving picture draws only what moves.
bool page_ready() { return page_now && drawn_in[0].page == page_now && drawn_in[1].page == page_now; }

void show(uint32_t screen, const char* status) {
    ui_screen = screen;
    ui_status = status;
    present(screen ? must : changed);
}

// The display as an OS takes it over: the DMA finished and its busy flag clear, the picture on it in buffer 0.
void display_finish() {
    if (dma_idle(200)) wait_dma();
    if (!shown) return;
    copy_buffer(0);
    flush(0, 0, framebuffer_bytes);
    drawn_in[0].kind = xyf::screen::held; // (its record is another picture's)
    shown = 0;
}
