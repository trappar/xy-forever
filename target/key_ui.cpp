#include "xyf_clock.hpp"
#include "xyf_smmr.hpp"
#include "cold_layout.hpp"
#include "key_ui.hpp"
#include "cold_heap.hpp"
// The menu runs inside file boot's link session (every build mode has file boot).
#include "xyf_menu_view.hpp"   // XY Forever menu state machine + pages
#include "xyf_boot.hpp"        // Test030: link hooks, library catalog and boot choice
#include "ui_screens.hpp"  // XY Forever screens (own font/logo; no stock console)
#include "ui_frame.hpp"    // #187: the redesigned frame (the starting, question, message screens)
#include "xyf_mods_io.hpp"     // the Mods page (product build: XYF_MODS_PAGE)
#include "xyf_mods_switch.hpp" // #393: mods off
#include "xyf_mods_view.hpp"
#include "key_repeat.hpp"        // - / + repeat while held
#include "knob_input.hpp"        // knob turns move the selection
#include "usb_service.hpp"
#include "crash_screen.hpp"      // the crash screen's lines (key_ui_crash.ipp)
#include "xyf_saver.hpp"         // #315: the screen saver
#include "xyf_screen.hpp"        // #455: which screen a frame shows
// B's exception vector while the menu has the screen (key_ui_crash.ipp, asm).
extern "C" void xyf_crash_vector() __asm__("xyf_crash_vector");
#if defined(XYF_STAGE2)
#include "xyf_stage2.hpp"      // stage-2 ABI; the call goes through xyf_stage2_enter (asm)
extern "C" uint32_t xyf_stage2_enter(uint32_t entry, const xyf::stage2::Abi* abi) __asm__("xyf_stage2_enter");
#endif
// Test018 (see key_ui.hpp). Addresses are the authenticated 1.2.1 bootloader,
// mapped offline in private/xy-forever/analysis/bootloader-121-listing/FINDINGS.md.
namespace xy_forever { namespace key_ui {
// Initialized data, not BSS: the cold link has no zero-initialization.
Result result __attribute__((section(".data"))) = {magic};
Frames frames __attribute__((section(".data"))) = {frames_magic, frames_version};
}}

namespace {
using xy_forever::key_ui::Result;
using namespace xy_forever::key_ui;

const uint32_t role_byte = 0x8807cac4u;      // 0 = storage processor a, 1 = b
const uint32_t snapshot = 0x8807ce7eu;       // key status reply (request 0x41)
const uint32_t psoc = 0x88a522c8u;           // stock PSoC command handler
const uint32_t psoc_open = psoc + 0x7f61u;   // comm open flag (cleared by boot teardown)
const uint32_t psoc_greeted = psoc + 0x80f4u;
const uint32_t framebuffer = 0x8803dc58u;    // current display framebuffer pointer
const uint32_t frame_pending = 0x11905f30u;  // display mailbox flag (vsync ISR clears)
// Test018/019: the vsync (PINT) callback never runs at cold time and the
// display DMA busy flag is already stale (1) at entry, so frames were drawn
// but never sent. Present synchronously like the stock 88a1de7c instead.
const uint32_t smc_dma_active = 0x11905cc0u; // display DMA busy (DMA ISR or 889eed4c clears)
const uint32_t display_dma_stat = 0x200a3030u;
const uint32_t dma_running = 0x700u;
// Framebuffer: 480 rows x 512 bytes (16-bit pixels), the range the stock
// render's cache flush 889eea0e covers. Every frame is a full repaint.
const uint32_t framebuffer_bytes = 0x3c000u;
const uint32_t play_key = 51;
const uint32_t idle_timeout_ms = 60000;      // no key for 60 s -> Continue

// Stock entry points, CRC-gated below (DDR code only; never L1 instruction).
typedef void SetKeyCallback(uint32_t, void (*)(uint32_t, uint32_t));  // 88a245dc
typedef uint32_t Poll(uint32_t);                   // 88a24922 open/greet + dispatch
typedef void CloseLinks(uint32_t);                 // 88a35e82 stock "shut down for boot" links
typedef void Delay(uint32_t);                      // 88a3426a microseconds (busy after teardown)
typedef void WaitDma();                            // 889eed4c poll display DMA done, stop it, clear busy
typedef void Transfer(uint32_t, uint32_t);         // 889efa6a framebuffer transfer (0: returns once its DMA started)

struct Span {
    uint32_t address, bytes, crc;
};
// Parsed and cross-checked against the bootloader by xyf_build.py.
const Span spans[] = {
    {0x889ee800u, 0x1600u, 0x46ad94d9u},  // text console, glyphs, display post/vsync path
    {0x88a24500u, 0x63cu, 0xa8d90843u},   // PSoC handler: set callback, greet, key diff, open, poll
    {0x88a24c94u, 0x50u, 0x85f79bb1u},    // poll frame-type switch table (0x42 -> key diff)
    {0x88a35e82u, 0x4au, 0xb7d8d12eu},    // link teardown
    {0x88a3426au, 0xdcu, 0x81cb4889u},    // microsecond delay
};

uint32_t crc32(uint32_t address, uint32_t bytes) {
    uint32_t crc = 0xffffffffu;
    const volatile uint8_t* p = reinterpret_cast<const volatile uint8_t*>(address);
    for (uint32_t i = 0; i != bytes; ++i) {
        crc ^= p[i];
        for (uint32_t b = 0; b != 8; ++b) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
uint8_t byte(uint32_t address) { return *reinterpret_cast<const volatile uint8_t*>(address); }
uint32_t word(uint32_t address) { return *reinterpret_cast<const volatile uint32_t*>(address); }
uint32_t cycles_div1024() {
    uint32_t low, high;
    __asm__ volatile("%0 = CYCLES; %1 = CYCLES2;" : "=d"(low), "=d"(high));
    return (low >> 10) | (high << 22);
}
// 400 MHz core clock (stock timer rate word 0x88a2ef28 = 400000000, Test017):
// 390625 units of 1024 cycles per second, so ms = units / 390.625 = units *
// 0.00256 ~= units * 21 / 8192 (+0.14%; no division; xyf_clock: no overflow for ~3 h).
// Test018 used *41/16, which is microseconds: its "20 s" timeout was 20 ms.
uint32_t ms_since(uint32_t start) { return xyf::clock::ms_from_units(cycles_div1024() - start); }

extern "C" char xy_forever_module_end[] __asm__("__end");
const uint32_t paint = 0x5ca1ab1eu, stack_top = XYF_STACK_END;
uint32_t stack_pointer() {
    uint32_t sp;
    __asm__ volatile("%0 = SP;" : "=d"(sp));
    return sp;
}
// Paint the unused stack below the live frame (from module end) so the
// report shows the deepest stack the stock PSoC/display code reached.
uint32_t paint_stack() {
    uint32_t begin = (reinterpret_cast<uint32_t>(xy_forever_module_end) + 3u) & ~3u;
#if defined(XYF_STACK_PAINT_FLOOR)
    if (begin < XYF_STACK_PAINT_FLOOR) begin = XYF_STACK_PAINT_FLOOR;
#endif
    const uint32_t end = (stack_pointer() - 256u) & ~3u;
    for (uint32_t a = begin; a < end; a += 4) *reinterpret_cast<volatile uint32_t*>(a) = paint;
    return begin;
}
uint32_t stack_used(uint32_t begin) {
    uint32_t a = begin;
    while (a < stack_top && *reinterpret_cast<volatile uint32_t*>(a) == paint) a += 4;
    return stack_top - a;
}

// Callback state (written from the stock poll, in this thread).
volatile uint32_t play_released __attribute__((section(".data"))) = 0;
volatile uint32_t dirty __attribute__((section(".data"))) = 0;
volatile uint32_t redraw_owed __attribute__((section(".data"))) = 0; // #416: a wait drew for a key (job_frame)
volatile uint32_t link_ms __attribute__((section(".data"))) = 0;
volatile uint32_t last_key_ms __attribute__((section(".data"))) = 0;
// XY Forever menu (xyf_menu): keys go to the state machine; the loop runs
// the action it returns. No catalog yet (built-in copy only).
xyf::menu::State app __attribute__((section(".data"))) = {};
volatile uint32_t app_action __attribute__((section(".data"))) = 0;
uint32_t boot_waits __attribute__((section(".data"))) = 0; // #418: a boot's action waiting for a save to be written
#if defined(XYF_MODS_PAGE)
volatile uint32_t mods_shown __attribute__((section(".data"))) = 0;   // the Mods page is on screen
// #414: the page only with mods on (XYF_MODS): off, nothing opens it and its code is not linked.
inline bool page_shown() { return xyf::mods_on() && mods_shown; }
xyf::mods::Frame mods_frame __attribute__((section(".data"))) = {};    // what the framebuffer holds of it
#endif
xyf::key_repeat::Held held __attribute__((section(".data"))) = {xyf::key_repeat::none, 0};
#if defined(XYF_SETTINGS)
// #315 (xyf_saver.hpp): the screen saver, on xyf::clock::ms() (wrap-safe across days of idle menu).
xyf::saver::State saver __attribute__((section(".data"))) = {};
#endif
#if defined(XYF_STAGE2)
// Key events for stage 2 (filled by on_key while stage 2 runs).
const uint32_t stage2_queue = 8;
volatile uint32_t stage2_active __attribute__((section(".data"))) = 0;
volatile uint32_t stage2_head __attribute__((section(".data"))) = 0;
volatile uint32_t stage2_tail __attribute__((section(".data"))) = 0;
volatile uint32_t stage2_events[stage2_queue] __attribute__((section(".data"))) = {};
#endif

void dispatch(uint32_t key, uint32_t pressed);
// Set while inject_key runs (the host's KEY command): an injected key never answers a confirm prompt.
volatile uint32_t key_injected __attribute__((section(".data"))) = 0;
void on_key(uint32_t key, uint32_t pressed) {
    Result& r = result;
    const uint32_t ms = ms_since(r.start_cycles);
    const uint32_t entry = (key & 0xffu) | ((pressed & 1u) << 8) | ((ms > 0xffffu ? 0xffffu : ms) << 16);
    if (r.events < max_events) r.event[r.events] = entry;
    ++r.events;
    r.last_event = entry;
    last_key_ms = ms;
    xy_forever::knob_input::log_key(key, pressed != 0, key_injected != 0, ms);   // #288: the raw input log
#if defined(XYF_STAGE2)
    if (stage2_active) {
        if (key == play_key) {
            if (!pressed) play_released = 1;
            else if (!(play_released || ms > link_ms + 1000u)) return;   // the held boot key
        }
        if (stage2_head - stage2_tail < stage2_queue)     // full: drop the newest
            stage2_events[stage2_head++ & (stage2_queue - 1)] =
                (key & 0xffu) | (pressed & 1u) << 8 | xyf::stage2::event_key;
        return;
    }
#endif
    if (key == play_key) {
        if (!pressed) play_released = 1;
        // The held boot key's report must not select: a press counts once PLAY was
        // seen released, or if it arrives well after the link opened (the initial
        // state report reflects the held boot key).
        else if (!(play_released || ms > link_ms + 1000u)) return;
    }
#if defined(XYF_SETTINGS)
    if (xyf::saver::input(saver, key, pressed != 0, xyf::clock::ms())) {   // #315: it woke the menu: nothing else
        dirty = 1;
        return;
    }
    if (xy_forever::usb_service::confirm_key(key, pressed, key_injected != 0)) {   // a prompt has the keys
        if (!pressed) xyf::key_repeat::event(held, key, false, ms);              // a held - / + stops repeating
        return;
    }
#endif
    xyf::key_repeat::event(held, key, pressed != 0, ms);
    dispatch(key, pressed);
}

// A key to the page on screen: the Mods page or the menu (on_key, and the repeat of a held - / +).
#if defined(XYF_FRAME_LOG)
void dispatch_key(uint32_t key, uint32_t pressed);
void dispatch(uint32_t key, uint32_t pressed) { // #415: a press that asks for a redraw or an action: its key latency
    dispatch_key(key, pressed);
    if (pressed && (dirty || app_action)) frame_log_mark(mark_key);
}
void dispatch_key(uint32_t key, uint32_t pressed) {
#else
void dispatch(uint32_t key, uint32_t pressed) {
#endif
#if defined(XYF_SETTINGS)
    if (xy_forever::usb_service::uninstall_key(key, pressed != 0)) return;
#endif
#if defined(XYF_MODS_PAGE)
    // #187: m1 stops the progress screen, as STOP. The Mods page takes the keys as they come (knob n turns column n).
    if (xy_forever::mods_io::converging()) {         // #197: the progress screen (STOP cancels a build)
        const uint32_t stop = key == xyf::menu::key_track1 ? uint32_t(xyf::menu::key_stop) : key;
        if (xy_forever::mods_io::progress_key(stop, pressed != 0) != xyf::mods::effect_none) dirty = 1;
        return;
    }
    if (page_shown()) {                              // the page has the keys (m1 on Mods itself: back)
        const xyf::mods::Effect effect = xy_forever::mods_io::key(key, pressed != 0);
        if (effect == xyf::mods::effect_leave) mods_shown = 0;
        if (effect != xyf::mods::effect_none) dirty = 1;
        return;
    }
#endif
    const xyf::menu::Action action = xyf::menu::key(app, key, pressed != 0);
    if (action == xyf::menu::Action::redraw) dirty = 1;
    else if (action != xyf::menu::Action::none) app_action = uint32_t(action);
}

// Knob turns (knob_input.hpp), not on the progress screen: each a turn_key with its knob (#187: knob n turns column n on
// the redesigned pages; the others read any knob as - / +).
void turn_knobs(uint32_t now_ms) {
#if defined(XYF_MODS_PAGE)
    const bool job = xy_forever::mods_io::converging();
#else
    const bool job = false;
#endif
    const uint32_t frames = xy_forever::knob_input::result.frames;
    int32_t moves[4];
    xy_forever::knob_input::pass(now_ms, !job, moves);
#if defined(XYF_SETTINGS)
    if (xy_forever::knob_input::result.frames != frames &&   // #315: a turn is activity; one that wakes moves nothing
        xyf::saver::input(saver, xyf::saver::none, true, xyf::clock::ms())) {
        dirty = 1;
        return;
    }
#else
    (void)frames;
#endif
    for (uint32_t k = 0; k != 4; ++k) {
        const uint32_t step = xyf::menu::turn_key(k + 1, moves[k] > 0);
        for (int32_t i = moves[k] < 0 ? -moves[k] : moves[k]; i; --i) dispatch(step, 1);
    }
}

// One noinline wrapper per stock entry: the address load stays next to its
// call, which keeps the builder's call-target audit straight-line and exact.
__attribute__((noinline)) void delay_us(uint32_t us) { reinterpret_cast<Delay*>(0x88a3426au)(us); }
__attribute__((noinline)) void poll() { reinterpret_cast<Poll*>(0x88a24922u)(psoc); }
__attribute__((noinline)) void set_key_callback(void (*cb)(uint32_t, uint32_t)) {
    reinterpret_cast<SetKeyCallback*>(0x88a245dcu)(psoc, cb);
}
__attribute__((noinline)) void wait_dma() { reinterpret_cast<WaitDma*>(0x889eed4cu)(); }
__attribute__((noinline)) void transfer(uint32_t wait) {
    reinterpret_cast<Transfer*>(0x889efa6au)(word(framebuffer), wait);
}
__attribute__((noinline)) void close_links() { reinterpret_cast<CloseLinks*>(0x88a35e82u)(1); }

// The menu's key poll: the stock poll calls on_key for each key that came. #416: also from inside a long wait
// (job_frame); key_polling: a key's own handling runs (nothing polls or draws inside it); keys_at: the last poll.
volatile uint32_t key_polling __attribute__((section(".data"))) = 0;
uint32_t keys_at __attribute__((section(".data"))) = 0;
void read_keys() {
    key_polling = 1;
    poll();
    key_polling = 0;
    keys_at = cycles_div1024();
    ++result.polls;
#if defined(XYF_FRAME_LOG)
    frame_log_mark(mark_input); // #415: the gap between key polls
#endif
}

#include "key_ui_where.ipp"     // where B waits (#114): the corner code
#include "key_ui_crash.ipp"     // the crash screen: its record and text, before the draw
#include "key_ui_display.ipp"   // the screen model, the draw, the present

#if defined(XYF_SERVICE_SCREEN)
// Test 054: 0 unchecked, 1 display code matches its CRC, 2 refused (never draws).
volatile uint32_t service_checked __attribute__((section(".data"))) = 0;
#endif
#include "key_ui_stage2.ipp"     // the stage-2 services and run_stage2 (XYF_STAGE2 modes)
}

extern "C" void xy_forever_key_ui() {
    Result& r = result;
    r.version = 4;                                   // 4: Test021+ menu (layout as 3)
    r.start_cycles = cycles_div1024();
    r.role = byte(role_byte);
    // 0x8807ce7e is only 2-aligned: read bytewise (a 32-bit load would fault).
    r.frame_header =
        byte(snapshot) | byte(snapshot + 1) << 8 | byte(snapshot + 2) << 16 | uint32_t(byte(snapshot + 3)) << 24;
    for (uint32_t i = 0; i != 3; ++i)
        r.bitmap[i] = byte(snapshot + 4 + i * 4) | byte(snapshot + 5 + i * 4) << 8 | byte(snapshot + 6 + i * 4) << 16 |
                      uint32_t(byte(snapshot + 7 + i * 4)) << 24;
    r.stages = stage_snapshot;
    if (r.role != 1) {
        r.exit_reason = exit_role;
        return;
    }
    if (byte(snapshot + 2) != 0x42 || byte(snapshot + 3) != 0x0a) {
        r.exit_reason = exit_snapshot;
        return;
    }
    r.play_snapshot = (byte(snapshot + 4 + play_key / 8) >> (play_key % 8)) & 1u;
#if defined(XYF_USB_MENU)
    // Test 058: the host asked for the menu (CONTINUE mode 2/3) without PLAY.
    if (!r.play_snapshot && !xy_forever::usb_service::menu_requested() && !xy_forever::xyf_boot::menu_forced() &&
        !xy_forever::usb_service::home_active()) {
        r.exit_reason = exit_no_play;
        return;
    }
#else
    if (!r.play_snapshot) {
        r.exit_reason = exit_no_play;
        return;
    }
#endif
    r.stages |= stage_play;

    for (uint32_t i = 0; i != sizeof(spans) / sizeof(spans[0]); ++i)
        if (crc32(spans[i].address, spans[i].bytes) != spans[i].crc) r.identity_mismatch |= 1u << i;
    if (r.identity_mismatch) {
        r.exit_reason = exit_identity;
        return;
    }
    r.stages |= stage_identity;

    {
        xy_forever::cold_heap::Snapshot heap;
        xy_forever::cold_heap::Result result_code;
        const bool ok = xy_forever::cold_heap::guard(heap, result_code);
        r.heap_results = uint32_t(ok) | uint32_t(result_code) << 8;
        if (ok) r.heap_brk_before = heap.brk;
    }
    const uint32_t painted = paint_stack();
    xy_forever::usb_service::stack_watch(painted);   // STATUS reports the mark live
    r.framebuffer = word(framebuffer);
    r.dma_stat_entry = xyf::smmr::read32(display_dma_stat);
    r.display_entry = byte(smc_dma_active) | uint32_t(byte(frame_pending)) << 8;
    show(0, "Starting key link...");
    r.stages |= stage_display;
    if (r.presents && dma_idle(200)) r.stages |= stage_displayed;   // first frame finished
    if (r.stages & stage_displayed) crash_on();     // from here a fault shows the crash screen
    r.display_ms = ms_since(r.start_cycles);

    set_key_callback(on_key);
    poll();       // re-open + greet (stock path)
    r.polls = 1;
    r.link_ms = link_ms = ms_since(r.start_cycles);
    r.link_state = byte(psoc_open) | uint32_t(byte(psoc_greeted)) << 8;
    if (byte(psoc_open)) r.stages |= stage_link;
    if (byte(psoc_greeted)) r.stages |= stage_greeted;
    if (!byte(psoc_open)) {
        r.exit_reason = exit_link;
        starting_why = "no key link.";
        show(2, "No key link. Booting normal OP-XY...");
    } else {
        const char* status = " ";
        bool status_runs = false; // #413: status is a running job's line (a key leaves it)
        last_key_ms = r.link_ms;
#if defined(XYF_STAGE2)
        if (run_stage2()) {         // false: stage 2 chose to boot (or the link was lost)
            last_key_ms = ms_since(r.start_cycles);
#endif
            set_leaving(false); // #455: (a choice that could not boot comes back here)
            xyf::menu::start(app, xy_forever::xyf_boot::catalog(), true);
#if defined(XYF_ONE_SESSION)
            app.storage = xy_forever::xyf_boot::storage_view();   // 193: the first row waits for the library
            if (const char* note = xy_forever::usb_service::start_note()) { // the first start after an install
                status = note;
                xyf::menu::pass_line(app, note);
            }
#endif
#if defined(XYF_MODS_PAGE)
            // #197: A doubted the saved inputs at a plain power-on: the progress screen from the first frame, then the boot
            if (const uint32_t doubt = xy_forever::xyf_boot::take_converge())
                xy_forever::mods_io::converge_begin(xy_forever::mods_io::why_power_on, doubt);
#endif
            show(0, status);
            xy_forever::knob_input::start(!r.identity_mismatch && (r.stages & stage_identity));
#if defined(XYF_SETTINGS)
            xyf::saver::start(saver, xyf::clock::ms());
#endif
#if defined(XYF_ONE_SESSION)
            menu_screen = 1;                             // key_ui::host_view may redraw from here
            bool shown_lost = false;                     // the status line already shows the lost link
#endif
            for (;;) {
                read_keys();
#if defined(XYF_SETTINGS)
                { // once A serves; the rows, marks, the save on leaving
                    const char* line = 0;
                    if (xy_forever::usb_service::settings_view(app, line)) dirty = 1;
                    if (line) {
                        status = line;
                        status_runs = false;
                        dirty = 1;
                    }
                }
#endif
                XYF_LAP(lap_settings);
                turn_knobs(ms_since(r.start_cycles)); // after the stock poll
                XYF_LAP(lap_knobs);
                if (xyf::key_repeat::due(held, ms_since(r.start_cycles))) dispatch(held.key, 1); // a held - / + repeats
#if defined(XYF_SETTING_OPTIONS)
                // #187: m4 held on Uninstall (#318): the band, then the uninstall (as a key's)
                {
                    const xyf::menu::Action held = xyf::menu::hold_step(app, ms_since(r.start_cycles));
                    if (held == xyf::menu::Action::uninstall) app_action = uint32_t(held);
                    else if (held != xyf::menu::Action::none) dirty = 1;
                }
#if defined(XYF_SETTINGS)
                { // #417: the OS the Uninstall page names, checked as the uninstall checks it
                    const uint32_t os =
                        xy_forever::usb_service::uninstall_check(app.screen == xyf::menu::Screen::uninstall);
                    if (os != app.uninstall_os) dirty = 1;
                    app.uninstall_os = os;
                }
#endif
#endif
#if defined(XYF_ONE_SESSION)
                // Test 065: home answers every USB command; CONTINUE leaves home to boot the default.
                if (const uint32_t leave = xy_forever::usb_service::home_pump()) {
                    // 2 + i = library.boot of catalog entry i, the PLAY-on-an-entry path below.
                    set_leaving(true); // #455, #456: nothing drawn but the starting screen
                    if (leave == 1) xy_forever::xyf_boot::choose_default();
                    else xy_forever::xyf_boot::choose_dev(boot_entry = leave - 2);
                    r.exit_reason = exit_play;
                    break;
                }
#endif
                XYF_LAP(lap_receive);
                if (xy_forever::xyf_boot::tick()) dirty = 1;
                XYF_LAP(lap_tick);
#if defined(XYF_ONE_SESSION)
                if (const uint32_t view =
                        xy_forever::xyf_boot::storage_view()) { // 193: the first row, the rows that need it
                    if (view != app.storage) {
                        app.storage = view;
                        dirty = 1;
                    }
                }
#if defined(XYF_SETTING_OPTIONS)
                { // #187: home's storage wait moves (#418: its dot blinks about every 0.5 s)
                    using xyf::menu::Screen;
                    const uint32_t v = app.storage;
                    if (app.screen == Screen::main &&
                        (v == xyf::menu::storage_starting || v == xyf::menu::storage_checking ||
                         v == xyf::menu::storage_repairing)) {
                        const uint32_t step = ms_since(r.start_cycles) >> 9;
                        if (step != app.wait_phase) {
                            app.wait_phase = step;
                            dirty = 1;
                        }
                    }
                }
#endif
#endif
#if defined(XYF_ONE_SESSION)
                const bool lost = xy_forever::xyf_boot::link_lost();
                if (lost && !shown_lost) {
                    shown_lost = true;
                    status = " ";
                    dirty = 1;
                } // #3: shown at once
#else
            const bool lost = false;
#endif
                if (lost_ends_menu()) {
                    r.exit_reason = exit_link;
                    break;
                }
#if defined(XYF_MODS_PAGE)
                // The Settings pages read the mod packages too (Mod memory needs the base's layouts)
                const bool settings_shown = !page_shown() && (app.screen == xyf::menu::Screen::settings ||
                                                              app.screen == xyf::menu::Screen::section ||
                                                              app.screen == xyf::menu::Screen::setting);
                // #293: home and Changes read them too (the changes list's mods rows, the build refusal)
                const bool home_shown = !page_shown() && (app.screen == xyf::menu::Screen::main
#if defined(XYF_SETTING_OPTIONS)
                                                          || app.screen == xyf::menu::Screen::changes
#endif
                                                         );
                if ((settings_shown || home_shown) && xyf::mods_on()) xy_forever::mods_io::prepare(); // #393
                XYF_LAP(lap_mods_prepare);
                if (xy_forever::mods_io::pump(page_shown() || settings_shown || home_shown) &&
                    (page_shown() || xy_forever::mods_io::converging()))
                    dirty = 1; // the page's reading, the progress screen
                if (xy_forever::mods_io::menu_state(app) && !page_shown()) dirty = 1; // pending, the first row
                if ((xy_forever::mods_io::converging() || uninstall_runs()) && frame_due(frame_ms))
                    dirty = 1; // #416: the progress screen moves (#418: the uninstall's too)
                XYF_LAP(lap_mods_pump);
#endif
#if defined(XYF_CONTENT_SWITCH)
                uint32_t kind = 0;
                if (const char* line = xy_forever::usb_service::content_line(kind)) {
                    status = line;
                    status_runs = kind == xy_forever::usb_service::line_progress;
                    xyf::menu::pass_line(app, kind == xy_forever::usb_service::line_passes ? line : 0); // #413
                    dirty = 1;
                }
                app.undo_offer = xy_forever::usb_service::content_offer(); // PLAY on the first row undoes
#endif
#if defined(XYF_MODS_PAGE)
                // The converge sequence ended (#197): boot the default (the desired state), or back to the menu with
                // the reason (the changes stay pending).
                if (const uint32_t saved = xy_forever::mods_io::converge_state()) {
                    if (saved == xy_forever::mods_io::converge_boot) {
#if defined(XYF_TFW_CHECK)
                        // A finished converge can still have its boot deferred when a USB rehearsal starts.
                        if (lost || !xy_forever::xyf_boot::link_idle() || xy_forever::usb_service::page_busy())
                            continue;
#endif
                        present(); // #418: the progress screen's last frame (the plan done: every dot lit) first
                        set_leaving(true); // #455, #456: then nothing more (the menu log's write waits draw no frame)
                        const uint32_t once = xy_forever::mods_io::converge_entry(); // #204: a boot once
                        xy_forever::mods_io::converge_done();
#if defined(XYF_MENU_LOG)
                        xy_forever::usb_service::menu_log_leave("leave: the saved setup applied, booting",
                                                                once != ~0u ? "once" : "the default");
#endif
                        if (once != ~0u) xy_forever::xyf_boot::choose_dev(boot_entry = once);
                        else xy_forever::xyf_boot::choose_default();
                        r.exit_reason = exit_play;
                        break;
                    }
                    if (saved == xy_forever::mods_io::converge_failed || saved == xy_forever::mods_io::converge_note) {
                        bool passes = false;
                        status = xy_forever::mods_io::converge_reason(&passes);
                        status_runs = false;
                        xyf::menu::pass_line(app, passes ? status : 0); // #413: a note only for information
                        xy_forever::mods_io::converge_done();
                        dirty = 1;
#if defined(XYF_SETTINGS)
                        // #289: the first start's setup ends: its record "done" (#407: no question)
                        if (xy_forever::mods_io::setup_ended()) xy_forever::usb_service::setup_end();
#endif
                    }
                }
#endif
                if (app.pressed) { // #413: a key: a failure's or a note's line goes (not a running job's, an offer)
                    app.pressed = false;
                    if (!status_runs && !app.undo_offer && !(status[0] == ' ' && !status[1])) {
                        status = " ";
                        dirty = 1;
                    }
                }
#if defined(XYF_USB_FILE_WRITE)
                boot_waits = xyf::menu::waiting_boot(app, boot_waits); // #411: home left: the waiting boot goes
                if (boot_waits && !app_action && !xy_forever::usb_service::page_busy()) { // #418: its save written
                    app_action = boot_waits;
                    boot_waits = 0;
                }
#endif
                if (uint32_t action = app_action) {
                    using xyf::menu::Action;
                    app_action = 0;
                    dirty = 1;
#if defined(XYF_MODS_PAGE)
                    // The converge sequence runs (the progress screen): no other action.
                    if (action != uint32_t(Action::redraw) && xy_forever::mods_io::converging()) {
                        app.screen = xyf::menu::Screen::main;
                        continue;
                    }
                    // #470, #508: the key found nothing pending, then home_pump took a change over USB before the
                    // action runs here, or the active workspace does not match the default: converge first
                    if (action == uint32_t(Action::continue_boot) &&
                        (xy_forever::mods_io::unsaved() || xy_forever::mods_io::workspace_mismatch()))
                        action = uint32_t(Action::apply);
#endif
                    const bool boots = action == uint32_t(Action::continue_boot) ||
                                       action == uint32_t(Action::safe_mode) || action == uint32_t(Action::restore) ||
                                       action == uint32_t(Action::apply);
                    if (lost && boots) {
                        app.screen = xyf::menu::Screen::main;
                        status = " "; // the status line shows the lost link
                        continue;
                    }
#if defined(XYF_USB_FILE_WRITE)
#if defined(XYF_MODS_PAGE)
                    const bool own =
                        xy_forever::mods_io::saving(); // the Mods page's own write: converging waits for it
#else
                    const bool own = false;
#endif
                    if (boots && !own) { // not while a USB job runs
                        if (const char* busy = xy_forever::usb_service::menu_busy()) {
                            app.screen = xyf::menu::Screen::main;
                            // #418: a save still written (a setting, a pack turned on): the boot waits for it, then
                            // goes on by itself; only a job that does not end by itself refuses
                            if (xy_forever::usb_service::page_finishing()) boot_waits = action;
                            else status = busy;
                            continue;
                        }
#if defined(XYF_SETTINGS)
                        if (xy_forever::usb_service::settings_waiting()) { // #455: a setting saved now, in this boot
                            xy_forever::usb_service::settings_now();
                            boot_waits = action;
                            continue;
                        }
#endif
                    }
                    if (action != uint32_t(Action::redraw)) boot_waits = 0; // another key: the waiting boot goes
#endif
                    if (action == uint32_t(Action::continue_boot)) {
                        set_leaving(true); // #455, #456: nothing drawn but the starting screen
#if defined(XYF_MENU_LOG)
                        xy_forever::usb_service::menu_log_leave("leave: boot the default (PLAY)");
#endif
                        xy_forever::xyf_boot::choose_default();
                        r.exit_reason = exit_play;
                        break;
                    }
#if defined(XYF_CONTENT_SWITCH)
                    if (action == uint32_t(Action::undo)) { // the source-missing line's offer: the previous entry back
                        if (const char* line = xy_forever::usb_service::content_undo()) status = line;
                        continue;
                    }
#endif
#if defined(XYF_MODS_PAGE) && defined(XYF_SETTING_OPTIONS)
                    if (action == uint32_t(Action::pick_base)) { // #407: the Firmware page's knob 2
                        xy_forever::mods_io::base_pick(app.entry);
                        continue;
                    }
                    if (action == uint32_t(Action::mark_base)) { // the Firmware page's m4: a delete mark, or its undo
                        app.base_note = xy_forever::mods_io::base_mark(app.entry);
                        continue;
                    }
                    if (action == uint32_t(Action::undo_change)) { // #293: a Changes row put back (#413: its row
                        bool done = false; // goes; a line only when it cannot be)
                        const char* said = xy_forever::mods_io::undo_change(app.entry, done);
                        app.changes_note = done ? 0 : said;
#if defined(XYF_MENU_LOG)
                        xy_forever::usb_service::menu_log_event("changes: undo:", said ? said : "-");
#endif
                        continue;
                    }
#endif
#if defined(XYF_MODS_PAGE)
                    if (boots) { // #197: the inputs set, then converge (the progress screen)
                        using namespace xy_forever::mods_io;
                        converge_begin(action == uint32_t(Action::safe_mode) ? why_safe :
                                       action == uint32_t(Action::restore)   ? why_restore :
                                                                               why_apply);
                        continue;
                    }
#endif
#if defined(XYF_SETTINGS) && defined(XYF_SETTING_OPTIONS)
                    // #187: a value's knob on the Settings pages: #191, in effect at once and saved on its own at a
                    // quiet moment (Mod memory as the Mods page, built at the next boot); the line says why not.
                    if (action == uint32_t(Action::set_setting)) {
                        if (app.entry != xyf::settings::row_memory)
                            app.settings_note = xy_forever::usb_service::settings_set(app.entry, app.setting_pick);
#if defined(XYF_MODS_PAGE)
                        else if (xyf::mods_on()) app.settings_note = xy_forever::mods_io::memory_flip(); // (or why not)
                        else app.settings_note = "Mods: not available in this build."; // #414: no Mod memory row
#else
                        else app.settings_note = "Mods: not available in this build.";
#endif
                        continue;
                    }
                    if (action == uint32_t(Action::uninstall)) { // #318: the Uninstall page's hold, to its end
                        app.settings_note = xy_forever::usb_service::menu_uninstall();
                        dirty = 1;
                        continue;
                    }
#endif
                    if (action == uint32_t(Action::open_mods)) {
#if defined(XYF_MODS_PAGE)
                        if (xyf::mods_on()) {
                            mods_shown = 1;
                            xy_forever::mods_io::open();
                        }
#else
                    status = "Mods: not available in this build.";
#endif
                        continue;
                    }
                    app.screen = xyf::menu::Screen::main; // show the result line
                    status = "Not available in this build.";
                }
#if defined(XYF_ONE_SESSION)
                XYF_LAP(lap_action);
                if (usb_view_changed()) dirty = 1; // the USB mark, the activity line or the Info page's image changed
#endif
#if defined(XYF_SETTINGS)
                // #315: the saver's start, frames and end; while it has the screen, nothing else redraws (one full
                // redraw on the wake shows the menu as it is then).
                {
                    // A screen that stays, USB work, a build or a content change: it ends, idle starts again.
#if defined(XYF_MODS_PAGE)
                    const bool build = xy_forever::usb_service::page_busy() || xy_forever::mods_io::converging();
#else
                    const bool build = false;
#endif
                    const bool frame = xyf::saver::pass(
                        saver, xyf::clock::ms(), xyf::settings::saver_ms(xy_forever::usb_service::settings().saver),
                        xyf::saver::holds(app, xy_forever::usb_service::trust_prompt()) || build ||
                            xy_forever::usb_service::host_activity() != 0 || xy_forever::usb_service::host_requested());
                    if (saver.on) dirty = frame;
                    else if (frame) dirty = 1;
                }
#endif
                XYF_LAP(lap_saver);
                // #413: home's passing line (pass_line) goes passing_ms after it is first drawn, drawn once more
                if (app.passing && app.passing != status) xyf::menu::pass_line(app, 0); // replaced or gone
                if (const char* gone = xyf::menu::passing_step(app, ms_since(r.start_cycles))) {
                    status = " ";
                    dirty = 1;
#if defined(XYF_MENU_LOG)
                    xy_forever::usb_service::menu_log_event("screen: gone:", gone);
#endif
                }
                if (dirty || redraw_owed) {
                    dirty = redraw_owed = 0;
                    show(0, status);
                }
                XYF_LAP(lap_present);
                // Test 059: after a failed check the menu waits for a choice (never the broken default).
#if defined(XYF_ONE_SESSION)
                // Test 066 (project rule): the boot menu never times out.
                if (false) {
#else
            if (!xy_forever::xyf_boot::menu_forced() && ms_since(r.start_cycles) > last_key_ms + idle_timeout_ms) {
#endif
                    r.exit_reason = exit_timeout;
                    break;
                }
#if defined(XYF_ONE_SESSION)
#if defined(XYF_MODS_PAGE)
                const bool plan = xy_forever::mods_io::converging(); // #416: a plan's steps run every pass, no pause
#else
                const bool plan = false;
#endif
                // #144: shorter while MTP traffic runs; #416: none while a job works
                if (const uint32_t pause = plan ? 0u : xy_forever::usb_service::menu_pause_us()) delay_us(pause);
#else
            delay_us(5000);
#endif
            }
#if defined(XYF_ONE_SESSION)
            menu_screen = 0;
#endif
#if defined(XYF_STAGE2)
        }
#endif
        starting_name();
        if (r.exit_reason != exit_play) starting_why = "no keys for 60 s.";
        // #455: the starting screen (the logo) right after home or a boot's progress screen: nothing drawn between
        show(2, r.exit_reason == exit_play ? "Booting normal OP-XY..." : "No keys for 60 s. Booting normal OP-XY...");
    }
    crash_off(); // the vector the stock code left, before any hand-off
    set_key_callback(0);
    // Same stock teardown the bootloader ran before handoff; closes are
    // guarded by each transport's open flag, so repeating it is idempotent.
    close_links();
    if (!byte(psoc_open)) r.stages |= stage_closed;
    // Leave the display DMA finished and its busy flag clear for the OS.
    if (dma_idle(200)) wait_dma();
    {
        xy_forever::cold_heap::Snapshot heap;
        xy_forever::cold_heap::Result result_code;
        const bool ok = xy_forever::cold_heap::guard(heap, result_code);
        r.heap_results |= (uint32_t(ok) | uint32_t(result_code) << 8) << 16;
        if (ok) r.heap_brk_after = heap.brk;
    }
    r.stack_used = stack_used(painted);
    r.end_ms = ms_since(r.start_cycles);
}

#if defined(XYF_FRAME_LOG)
namespace xy_forever { namespace key_ui {
// #415: the frame log (key_ui.hpp), on the menu log's clock (usb_service clock_ms) where there is one. Not inlined: the
// verifier finds the frame log by this symbol.
// #416: the pass's longest part so far (key_ui.hpp Lap): its tag and length, and when the last part ended.
uint32_t lap_worst_tag __attribute__((section(".data"))) = 0, lap_worst_ms __attribute__((section(".data"))) = 0;
uint32_t lap_at __attribute__((section(".data"))) = 0;
void frame_lap(uint32_t tag) {
#if defined(XYF_ONE_SESSION)
    const uint32_t now = usb_service::clock_ms();
#else
    const uint32_t now = ms_since(result.start_cycles);
#endif
    if (now - lap_at >= lap_worst_ms) {
        lap_worst_ms = now - lap_at;
        lap_worst_tag = tag;
    }
    lap_at = now;
}
__attribute__((noinline)) void frame_log_mark(FrameMark mark) {
#if defined(XYF_ONE_SESSION)
    const uint32_t now = usb_service::clock_ms();
#else
    const uint32_t now = ms_since(result.start_cycles);
#endif
    if (mark == mark_frame) xyf::frame_log::frame(frames.log, now);
    else if (mark == mark_input) {
        frame_lap(lap_tail);
        xyf::frame_log::input(frames.log, now, lap_worst_tag);
        lap_worst_tag = lap_worst_ms = 0;
    } else xyf::frame_log::key(frames.log, now);
}
}}
#endif

namespace xy_forever { namespace key_ui {
// #416: before B resets, the last frame's display DMA done (present returns while it runs; on A none ever started) and
// the stock vector back.
void crash_disarm() {
    if (frame_sending && dma_idle(50)) wait_dma();
    crash_off();
}
#if defined(XYF_USB_SERVICE)
// #416: a menu pass's keys and frame from inside a long wait (where_wait) or a job's own long work (the pack import's
// checkpoint). Keys: read every wait_keys_ms, as a quick menu loop pass reads them, and applied to what the menu shows
// as the loop applies them (the menu's state only: an action a key asks for runs in the loop, after the wait). Then a
// frame when that changed the screen, or a plan's progress screen's next one is due (frame_ms). So a key shows at once,
// and a plan's bar moves, while B waits on storage or works. Only while the menu loop has the screen, never from an
// interrupt, inside a frame, inside a key's handling or inside itself.
const uint32_t wait_keys_ms = 16;
volatile uint32_t wait_pass __attribute__((section(".data"))) = 0;
void job_frame() {
    if (!where_screen || presenting || key_polling || wait_pass ||
        (word(0x1fc02108u) & 0x7fe0u)) // IPEND: never from an interrupt (as where_wait)
        return;
    wait_pass = 1;
#if defined(XYF_ONE_SESSION)
    if (menu_screen && ms_since(keys_at) >= wait_keys_ms) {
        read_keys();
        turn_knobs(ms_since(result.start_cycles));
        if (xyf::key_repeat::due(held, ms_since(result.start_cycles))) dispatch(held.key, 1);
    }
#endif
#if defined(XYF_MODS_PAGE)
    const bool moving = (xy_forever::mods_io::converging() || uninstall_runs()) && frame_due(frame_ms);
#else
    const bool moving = false;
#endif
#if defined(XYF_ONE_SESSION)
    const bool pulsing = menu_screen && xy_forever::usb_service::host_marks() != usb_drawn; // a host's write advances
#else
    const bool pulsing = false;
#endif
#if defined(XYF_SETTINGS)
    const bool still = saver.on; // the saver's frames are the loop's (a key that wakes it sets dirty and ends it)
#else
    const bool still = false;
#endif
    if (dirty) { // the loop's pass still draws its own state at its end (its status line may have changed meanwhile)
        dirty = 0;
        redraw_owed = 1;
        present();
    } else if (!still && (moving || pulsing)) present();
    wait_pass = 0;
}
#endif
#if defined(XYF_CRASH_TRIGGER)
bool crash_armed_now() { return crash_armed != 0; }
void crash_fault(uint32_t kind) {
    if (crash_armed) xyf_crash_fault(kind);
}
#endif
}}

#if defined(XYF_SERVICE_SCREEN)
namespace xy_forever { namespace key_ui {
// Test 054 (b, USB service): XY Forever header + "USB service" + four lines.
// Same present path as the menu (stock wait_dma/transfer), gated by the CRC of
// the display span; never touches the PSoC link. Returns false if not drawn.
bool service_screen(const char* a, const char* b, const char* c, const char* d) {
    if (!service_checked) service_checked = crc32(spans[0].address, spans[0].bytes) == spans[0].crc ? 1u : 2u;
    if (service_checked != 1u) return false;
    service_lines[0] = a ? a : "";
    service_lines[1] = b ? b : "";
    service_lines[2] = c ? c : "";
    service_lines[3] = d ? d : "";
    show(4, "");
    return true;
}
bool fault_screen(const char* a, const char* b) {
    service_title = "can't start";
    service_foot = 0;
    return service_screen(a, b, "", "");
}
// Test 058: a key event from the host (menu over USB), as if from the PSoC.
void inject_key(uint32_t key, uint32_t pressed) {
    if (key >= xyf::menu::key_turn_first && key <= xyf::menu::key_turn_last) { // #187: a knob turn, one row
        const uint32_t knob = ((key - xyf::menu::key_turn_first) >> 1) + 1;
        if (pressed) dispatch(xyf::menu::turn_key(knob, (key & 1u) != 0), 1);
        return;
    }
    key_injected = 1;
    on_key(key, pressed);
    key_injected = 0;
}
#if defined(XYF_ONE_SESSION)
void refresh_catalog() {
    xyf::menu::rescan(app, xy_forever::xyf_boot::catalog()); // #197: the data, never the home row or the page shown
    app_action = 0;
    dirty = 1;
}
void host_view() {
#if defined(XYF_SETTINGS)
    if (saver.on) return; // #315: the wake redraws
#endif
    if (menu_screen && usb_view_changed()) present();
}
#endif
}}
#endif
