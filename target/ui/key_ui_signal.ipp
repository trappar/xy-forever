// Part of key_ui.cpp in the signal test build only (XYF_SIGNAL_PROBE; xyf_build.py refuses it in any other mode): the
// panel's refresh signal measured, and a bar by which an eye judges when a transfer may start. docs/operating/paces.md.
// Reads only: the port's input enable and data registers, which the stock bootloader uses, never written.
// Injected keys (measure_key): 1 the test, 2 the bar with each transfer in the display's pause, 3 the bar with each
// 0.7 ms after the pause's end, 0 back to the menu.
struct Signal {
    uint32_t key, runs, at; // key: what runs; runs: watches done; at: when the next one is due
    xyf::signal_probe::Sum sum;
};
Signal signal_test XYF_DATA = {};
const uint32_t still_runs = 20, sending_runs = 5, late_units = 273; // 0.7 ms

struct SignalLine { // a line of numbers for the menu's log
    char text[112];
    uint32_t n;
    void add(const char* s) {
        while (*s && n + 1 < sizeof(text)) text[n++] = *s++;
        text[n] = 0;
    }
    void us(uint32_t units) { // 2.56 us each
        uint32_t v = units * 41u >> 4;
        char digits[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        uint32_t i = 6;
        do { // (no division: B links no libgcc)
            uint32_t tens = 0;
            while ((tens + 1) * 10000u <= v) tens += 1000u;
            while ((tens + 1) * 10u <= v) ++tens;
            digits[--i] = char('0' + (v - tens * 10u));
            v = tens;
        } while (v && i);
        add(digits + i);
    }
};
void signal_say(const SignalLine& line) { xy_forever::usb_menu::menu_log_event("signal:", line.text); }

void signal_start(uint32_t key) {
    signal_test.key = key;
    signal_test.runs = 0;
    signal_test.at = cycles_div1024();
    xyf::signal_probe::Sum& s = signal_test.sum;
    s.rises = s.period_min = s.period_max = s.high_min = s.high_max = s.wild = 0;
    if (key != 1) return;
    if (xyf::smmr::read32(0x20040024u) & 0x80u) return;
    xy_forever::usb_menu::menu_log_event("signal: the pin is no input: leave the sync out");
    signal_test.key = 0;
}
void signal_watch() {
    if (int32_t(cycles_div1024() - signal_test.at) < 0) return;
    const bool sending = signal_test.runs >= still_runs;
    if (sending) present(must);
    xyf::signal_probe::Watch w;
    xyf::signal_probe::watch(sync_pin, w);
    xyf::signal_probe::add(signal_test.sum, w);
    SignalLine line;
    line.n = 0;
    line.add(sending ? "sending, " : "still, ");
    line.add(w.high ? "high" : "low");
    for (uint32_t i = 0; i != w.changes && i != xyf::signal_probe::max_changes; ++i) {
        line.add(" ");
        line.us(w.at[i]);
    }
    line.add(w.changes > xyf::signal_probe::max_changes ? " and more us" : " us");
    signal_say(line);
    signal_test.at = cycles_div1024() + 390625u;
    if (++signal_test.runs != still_runs + sending_runs) return;
    const xyf::signal_probe::Sum& s = signal_test.sum;
    line.n = 0;
    line.add("rise to rise ");
    line.us(s.period_min);
    line.add(" to ");
    line.us(s.period_max);
    line.add(" us, high ");
    line.us(s.high_min);
    line.add(" to ");
    line.us(s.high_max);
    line.add(" us");
    signal_say(line);
    xy_forever::usb_menu::menu_log_event("signal:", xyf::signal_probe::verdicts[xyf::signal_probe::verdict(s)]);
    signal_test.key = 0;
    dirty = 1;
}
// The next picture of the bar: a white one 24 px wide that goes 4 px on a picture.
void signal_bar() {
    const uint32_t to = shown ^ 1u;
    uint16_t* const fb = buffer(to);
    xyf::gfx::clear(fb, xyf::gfx::black);
    xyf::gfx::fill(fb, int(signal_test.runs), 0, 24, xyf::gfx::height, xyf::gfx::white);
    signal_test.runs = signal_test.runs >= 456u ? 0u : signal_test.runs + 4u;
    flush(to, 0, framebuffer_bytes);
    drawn_in[to].kind = xyf::screen::held;
    if (!dma_idle(100)) return;
    wait_dma();
    if (dma_busy()) clear_busy();
    xyf::display_sync::State s = {0};
    if (xyf::display_sync::wait(s, sync_pin) && signal_test.key == 3) {
        const uint32_t from = cycles_div1024();
        while (sync_pin.high() && cycles_div1024() - from < xyf::display_sync::limit) {}
        const uint32_t ended = cycles_div1024();
        while (cycles_div1024() - ended < late_units) {}
    }
    frame_sending = 1;
    transfer(to);
    if (dma_busy()) shown = to;
    presented_at = cycles_div1024();
    frame_log_mark(mark_frame);
}
// A pass of the menu loop: true while the bar has the screen.
__attribute__((noinline)) bool signal_pass() {
    if (signal_test.key == 1) signal_watch();
    if (signal_test.key != 2 && signal_test.key != 3) return false;
    signal_bar();
    return true;
}
