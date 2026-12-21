#include "platform/clock.hpp"
#include "platform/hw.hpp"
#include "spans/span_check.hpp"
#include "platform/smmr.hpp"
#include "boot/cold_layout.hpp"
#include "ui/key_ui.hpp"
#include "platform/cold_heap.hpp"
// The menu runs inside file boot's link session (every build mode has file boot).
#include "ui/menu_view.hpp"   // XY Forever menu state machine + pages
#include "boot/boot.hpp"        // Test030: link hooks, library catalog and boot choice
#include "ui/pages.hpp"  // XY Forever screens (own font/logo; no stock console)
#include "ui/frame.hpp"    // #187: the redesigned frame (the starting, question, message screens)
#include "boot/mods_io.hpp"     // the saved inputs and the boot plan
#include "ui/mods_view.hpp"   // the progress screen
#include "ui/key_repeat.hpp"        // - / + repeat while held
#include "ui/knob_input.hpp"        // knob turns move the selection
#include "menu/usb_menu.hpp"
#include "ui/crash_screen.hpp"      // the crash screen's lines (key_ui_crash.ipp)
#include "ui/saver.hpp"         // #315: the screen saver
#include "ui/screen.hpp"        // #455: which screen a frame shows
// B's exception vector while the menu has the screen (key_ui_crash.ipp, asm).
extern "C" void xyf_crash_vector() __asm__("xyf_crash_vector");
// Test018 (see key_ui.hpp). Addresses are the authenticated 1.2.1 bootloader,
// mapped offline in private/xy-forever/analysis/bootloader-121-listing/FINDINGS.md.
namespace xy_forever { namespace key_ui {
// Initialized data, not BSS: the cold link has no zero-initialization.
Result result XYF_DATA = {magic};
Frames frames XYF_DATA = {frames_magic, frames_version};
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

using xyf::spans::crc_at;
uint8_t byte(uint32_t address) { return *reinterpret_cast<const volatile uint8_t*>(address); }
uint32_t word(uint32_t address) { return *reinterpret_cast<const volatile uint32_t*>(address); }
using xyf::clock::cycles_div1024;
// 400 MHz core clock (stock timer rate word 0x88a2ef28 = 400000000, Test017):
// 390625 units of 1024 cycles per second, so ms = units / 390.625 = units *
// 0.00256 ~= units * 21 / 8192 (+0.14%; no division; clock: no overflow for ~3 h).
// Test018 used *41/16, which is microseconds: its "20 s" timeout was 20 ms.
uint32_t ms_since(uint32_t start) { return xyf::clock::ms_from_units(cycles_div1024() - start); }

const uint32_t paint = 0x5ca1ab1eu, stack_top = XYF_STACK_END;
uint32_t stack_pointer() {
    uint32_t sp;
    XYF_STACK_POINTER(sp);
    return sp;
}
// Paint the unused stack below the live frame (from module end) so the
// report shows the deepest stack the stock PSoC/display code reached.
uint32_t paint_stack() {
    uint32_t begin = (XYF_ADDR(uint32_t, XYF_MODULE_END) + 3u) & ~3u;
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
volatile uint32_t play_released XYF_DATA = 0;
volatile uint32_t dirty XYF_DATA = 0;
volatile uint32_t redraw_owed XYF_DATA = 0; // #416: a wait drew for a key (job_frame)
volatile uint32_t link_ms XYF_DATA = 0;
volatile uint32_t last_key_ms XYF_DATA = 0;
// XY Forever menu (menu.hpp): keys go to the state machine; the loop runs
// the action it returns. No catalog yet (built-in copy only).
xyf::menu::State app XYF_DATA = {};
volatile uint32_t app_action XYF_DATA = 0;
uint32_t boot_waits XYF_DATA = 0; // #418: a boot's action waiting for a save to be written
xyf::mods::Frame mods_frame XYF_DATA = {}; // what the framebuffer holds of the progress screen
xyf::key_repeat::Held held XYF_DATA = {xyf::key_repeat::none, 0};
// #315 (saver.hpp): the screen saver, on xyf::clock::ms() (wrap-safe across days of idle menu).
xyf::saver::State saver XYF_DATA = {};

void dispatch(uint32_t key, uint32_t pressed);
// Set while inject_key runs (the host's KEY command): an injected key never answers a confirm prompt.
volatile uint32_t key_injected XYF_DATA = 0;
void on_key(uint32_t key, uint32_t pressed) {
    Result& r = result;
    const uint32_t ms = ms_since(r.start_cycles);
    const uint32_t entry = (key & 0xffu) | ((pressed & 1u) << 8) | ((ms > 0xffffu ? 0xffffu : ms) << 16);
    if (r.events < max_events) r.event[r.events] = entry;
    ++r.events;
    r.last_event = entry;
    last_key_ms = ms;
    xy_forever::knob_input::log_key(key, pressed != 0, key_injected != 0, ms); // #288: the raw input log
    if (key == play_key) {
        if (!pressed) play_released = 1;
        // The held boot key's report must not select: a press counts once PLAY was
        // seen released, or if it arrives well after the link opened (the initial
        // state report reflects the held boot key).
        else if (!(play_released || ms > link_ms + 1000u)) return;
    }
    if (xyf::saver::input(saver, key, pressed != 0, xyf::clock::ms())) { // #315: it woke the menu: nothing else
        dirty = 1;
        return;
    }
    if (xy_forever::usb_menu::confirm_key(key, pressed, key_injected != 0)) { // a prompt has the keys
        if (!pressed) xyf::key_repeat::event(held, key, false, ms); // a held - / + stops repeating
        return;
    }
    xyf::key_repeat::event(held, key, pressed != 0, ms);
    dispatch(key, pressed);
}

// A key to the screen shown: the progress screen or the menu (on_key, and the repeat of a held - / +).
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
    if (xy_forever::usb_menu::uninstall_key(key, pressed != 0)) return;
    // #187: m1 stops the progress screen, as STOP.
    if (xy_forever::mods_io::converging()) { // #197: the progress screen (STOP stops the running step)
        const uint32_t stop = key == xyf::menu::key_track1 ? uint32_t(xyf::menu::key_stop) : key;
        if (xy_forever::mods_io::progress_key(stop, pressed != 0) != xyf::mods::effect_none) dirty = 1;
        return;
    }
    const xyf::menu::Action action = xyf::menu::key(app, key, pressed != 0);
    if (action == xyf::menu::Action::redraw) dirty = 1;
    else if (action != xyf::menu::Action::none) app_action = uint32_t(action);
}

// Knob turns (knob_input.hpp), not on the progress screen: each a turn_key with its knob (#187: knob n turns column n on
// the redesigned pages; the others read any knob as - / +).
void turn_knobs(uint32_t now_ms) {
    const bool job = xy_forever::mods_io::converging();
    const uint32_t frames = xy_forever::knob_input::result.frames;
    int32_t moves[4];
    xy_forever::knob_input::pass(now_ms, !job, moves);
    if (xy_forever::knob_input::result.frames != frames && // #315: a turn is activity; one that wakes moves nothing
        xyf::saver::input(saver, xyf::saver::none, true, xyf::clock::ms())) {
        dirty = 1;
        return;
    }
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
volatile uint32_t key_polling XYF_DATA = 0;
uint32_t keys_at XYF_DATA = 0;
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

#include "key_ui_where.ipp" // where B waits (#114): the corner code
#include "key_ui_crash.ipp" // the crash screen: its record and text, before the draw
#include "key_ui_display.ipp" // the screen model, the draw, the present

// Test 054: 0 unchecked, 1 display code matches its CRC, 2 refused (never draws).
volatile uint32_t service_checked XYF_DATA = 0;

// ---- B's menu (xy_forever_key_ui, below): the checks before it, the heap around it; its loop: key_ui_menu.ipp

// The key status reply the bootloader left (0x8807ce7e, only 2-aligned: read bytewise, as a 32-bit load would fault).
void read_snapshot(Result& r) {
    r.frame_header =
        byte(snapshot) | byte(snapshot + 1) << 8 | byte(snapshot + 2) << 16 | uint32_t(byte(snapshot + 3)) << 24;
    for (uint32_t i = 0; i != 3; ++i)
        r.bitmap[i] = byte(snapshot + 4 + i * 4) | byte(snapshot + 5 + i * 4) << 8 | byte(snapshot + 6 + i * 4) << 16 |
                      uint32_t(byte(snapshot + 7 + i * 4)) << 24;
}

// Whether the menu opens: on B, with the key status reply, PLAY held (or the menu asked for), the stock code it calls
// as checked. False: r.exit_reason says why not, and no stock call was made.
bool menu_opens(Result& r) {
    if (r.role != 1) {
        r.exit_reason = exit_role;
        return false;
    }
    if (byte(snapshot + 2) != 0x42 || byte(snapshot + 3) != 0x0a) {
        r.exit_reason = exit_snapshot;
        return false;
    }
    r.play_snapshot = (byte(snapshot + 4 + play_key / 8) >> (play_key % 8)) & 1u;
    // Test 058: the host asked for the menu (CONTINUE mode 2/3) without PLAY.
    if (!r.play_snapshot && !xy_forever::usb_menu::menu_requested() && !xy_forever::xyf_boot::menu_forced() &&
        !xy_forever::usb_menu::home_active()) {
        r.exit_reason = exit_no_play;
        return false;
    }
    r.stages |= stage_play;

    for (uint32_t i = 0; i != sizeof(spans) / sizeof(spans[0]); ++i)
        if (crc_at(spans[i].address, spans[i].bytes) != spans[i].crc) r.identity_mismatch |= 1u << i;
    if (r.identity_mismatch) {
        r.exit_reason = exit_identity;
        return false;
    }
    r.stages |= stage_identity;
    return true;
}

// The cold heap's guard: ok | its result << 8 (Result.heap_results' half); brk set when ok.
uint32_t heap_check(uint32_t& brk) {
    xy_forever::cold_heap::Snapshot heap;
    xy_forever::cold_heap::Result result_code;
    const bool ok = xy_forever::cold_heap::guard(heap, result_code);
    if (ok) brk = heap.brk;
    return uint32_t(ok) | uint32_t(result_code) << 8;
}

#include "key_ui_menu.ipp" // the menu loop: its pass in steps
}

// B's menu: the checks, the first frame, the key link, the menu, then the stock teardown before the boot goes on.
extern "C" void xy_forever_key_ui() {
    Result& r = result;
    r.version = 4; // 4: Test021+ menu (layout as 3)
    r.start_cycles = cycles_div1024();
    r.role = byte(role_byte);
    read_snapshot(r);
    r.stages = stage_snapshot;
    if (!menu_opens(r)) return;

    r.heap_results = heap_check(r.heap_brk_before);
    const uint32_t painted = paint_stack();
    xy_forever::usb_menu::stack_watch(painted); // STATUS reports the mark live
    r.framebuffer = word(framebuffer);
    r.dma_stat_entry = xyf::smmr::read32(display_dma_stat);
    r.display_entry = byte(smc_dma_active) | uint32_t(byte(frame_pending)) << 8;
    show(0, "Starting key link...");
    r.stages |= stage_display;
    if (r.presents && dma_idle(200)) r.stages |= stage_displayed; // first frame finished
    if (r.stages & stage_displayed) crash_on(); // from here a fault shows the crash screen
    r.display_ms = ms_since(r.start_cycles);

    set_key_callback(on_key);
    poll(); // re-open + greet (stock path)
    r.polls = 1;
    r.link_ms = link_ms = ms_since(r.start_cycles);
    r.link_state = byte(psoc_open) | uint32_t(byte(psoc_greeted)) << 8;
    if (byte(psoc_open)) r.stages |= stage_link;
    if (byte(psoc_greeted)) r.stages |= stage_greeted;
    if (!byte(psoc_open)) {
        r.exit_reason = exit_link;
        starting_why = "no key link.";
        show(2, "No key link. Booting normal OP-XY...");
    } else run_menu(r);
    crash_off(); // the vector the stock code left, before any hand-off
    set_key_callback(0);
    // Same stock teardown the bootloader ran before handoff; closes are
    // guarded by each transport's open flag, so repeating it is idempotent.
    close_links();
    if (!byte(psoc_open)) r.stages |= stage_closed;
    // Leave the display DMA finished and its busy flag clear for the OS.
    if (dma_idle(200)) wait_dma();
    r.heap_results |= heap_check(r.heap_brk_after) << 16;
    r.stack_used = stack_used(painted);
    r.end_ms = ms_since(r.start_cycles);
}

#if defined(XYF_FRAME_LOG)
namespace xy_forever { namespace key_ui {
// #415: the frame log (key_ui.hpp), on the menu log's clock (usb_menu clock_ms) where there is one. Not inlined: the
// verifier finds the frame log by this symbol.
// #416: the pass's longest part so far (key_ui.hpp Lap): its tag and length, and when the last part ended.
uint32_t lap_worst_tag XYF_DATA = 0, lap_worst_ms XYF_DATA = 0;
uint32_t lap_at XYF_DATA = 0;
void frame_lap(uint32_t tag) {
    const uint32_t now = usb_menu::clock_ms();
    if (now - lap_at >= lap_worst_ms) {
        lap_worst_ms = now - lap_at;
        lap_worst_tag = tag;
    }
    lap_at = now;
}
__attribute__((noinline)) void frame_log_mark(FrameMark mark) {
    const uint32_t now = usb_menu::clock_ms();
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
// #416: a menu pass's keys and frame from inside a long wait (where_wait) or a job's own long work (the pack import's
// checkpoint). Keys: read every wait_keys_ms, as a quick menu loop pass reads them, and applied to what the menu shows
// as the loop applies them (the menu's state only: an action a key asks for runs in the loop, after the wait). Then a
// frame when that changed the screen, or a plan's progress screen's next one is due (frame_ms). So a key shows at once,
// and a plan's bar moves, while B waits on storage or works. Only while the menu loop has the screen, never from an
// interrupt, inside a frame, inside a key's handling or inside itself.
const uint32_t wait_keys_ms = 16;
volatile uint32_t wait_pass XYF_DATA = 0;
void job_frame() {
    if (!where_screen || presenting || key_polling || wait_pass ||
        (word(0x1fc02108u) & 0x7fe0u)) // IPEND: never from an interrupt (as where_wait)
        return;
    wait_pass = 1;
    if (menu_screen && ms_since(keys_at) >= wait_keys_ms) {
        read_keys();
        turn_knobs(ms_since(result.start_cycles));
        if (xyf::key_repeat::due(held, ms_since(result.start_cycles))) dispatch(held.key, 1);
    }
    const bool moving = (xy_forever::mods_io::converging() || uninstall_runs()) && frame_due(frame_ms);
    const bool pulsing = menu_screen && xy_forever::usb_menu::host_marks() != usb_drawn; // a host's write advances
    const bool still = saver.on; // the saver's frames are the loop's (a key that wakes it sets dirty and ends it)
    if (dirty) { // the loop's pass still draws its own state at its end (its status line may have changed meanwhile)
        dirty = 0;
        redraw_owed = 1;
        present();
    } else if (!still && (moving || pulsing)) present();
    wait_pass = 0;
}
#if defined(XYF_CRASH_TRIGGER)
bool crash_armed_now() { return crash_armed != 0; }
void crash_fault(uint32_t kind) {
    if (crash_armed) xyf_crash_fault(kind);
}
#endif
}}

namespace xy_forever { namespace key_ui {
// Test 054 (b, USB service): XY Forever header + "USB service" + four lines.
// Same present path as the menu (stock wait_dma/transfer), gated by the CRC of
// the display span; never touches the PSoC link. Returns false if not drawn.
bool service_screen(const char* a, const char* b, const char* c, const char* d) {
    if (!service_checked) service_checked = crc_at(spans[0].address, spans[0].bytes) == spans[0].crc ? 1u : 2u;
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
void refresh_catalog() {
    xyf::menu::rescan(app, xy_forever::xyf_boot::catalog()); // #197: the data, never the home row or the page shown
    app_action = 0;
    dirty = 1;
}
void host_view() {
    if (saver.on) return; // #315: the wake redraws
    if (menu_screen && usb_view_changed()) present();
}
}}
