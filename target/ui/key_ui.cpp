#if defined(XYF_BLE_PROBE) || defined(XYF_SIM)
#include "ui/ble_uart.hpp"
#endif
#include "platform/clock.hpp"
#include "platform/hw.hpp"
#include "spans/span_check.hpp"
#include "platform/smmr.hpp"
#include "platform/stack_mark.hpp"
#include "platform/packet_engine.hpp"
#include "boot/cold_layout.hpp"
#include "ui/key_ui.hpp"
#include "platform/decimal.hpp"
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
#include "ui/emmc_question.hpp"
#endif
#if defined(XYF_EMMC_PROBE)
#include "ui/emmc_page.hpp"
#endif
#include "platform/cold_heap.hpp"
// The menu runs inside file boot's link session (every build mode has file boot).
#include "ui/menu_view.hpp"   // XY Forever menu state machine + pages
#include "boot/boot.hpp"        // link hooks, library catalog and boot choice
#include "ui/pages.hpp"  // XY Forever screens (own font/logo; no stock console)
#include "ui/frame.hpp"    // the redesigned frame (the starting, question, message screens)
#include "ui/display_sync.hpp" // sending in step with the display
#if defined(XYF_SIGNAL_PROBE)
#include "platform/decimal.hpp"
#include "ui/signal_probe.hpp"
#endif
#include "boot/mods_io.hpp"     // the saved inputs and the boot plan
#include "ui/mods_view.hpp"   // the progress screen
#include "ui/key_repeat.hpp"        // - / + repeat while held
#include "ui/battery.hpp"         // the battery's readings, the side LED
#include "ui/ble_blocked.hpp"
#include "ui/knob_input.hpp"        // knob turns move the selection
#include "menu/usb_menu.hpp"
#include "boot/hand_over.hpp"
#include "ui/crash_screen.hpp"      // the crash screen's lines (key_ui_crash.ipp)
#include "ui/saver.hpp"         // the screen saver
#include "ui/motion.hpp"        // the pace of a moving screen
#include "ui/tutorial.hpp"
#include "ui/screen.hpp"        // which screen a frame shows
#include "records/state_write.hpp" // id_hash
// B's exception vector while the menu has the screen (key_ui_crash.ipp, asm).
extern "C" void xyf_crash_vector() __asm__("xyf_crash_vector");
// Hold-key UI (see key_ui.hpp). Addresses are the authenticated 1.2.1 bootloader,
// mapped offline in private/xy-forever/analysis/bootloader-121-listing/FINDINGS.md.
namespace xy_forever { namespace key_ui {
// Initialized data, not BSS: the cold link has no zero-initialization.
Result result XYF_BOOT_ZERO = {};
XYF_BOOT_HEAD(result, magic, 0);
Frames frames XYF_DATA = {frames_magic, frames_version};
}}

namespace {
using xy_forever::key_ui::Result;
using namespace xy_forever::key_ui;

const uint32_t psoc = 0x88a522c8u;           // stock PSoC command handler
const uint32_t psoc_open = psoc + 0x7f61u;   // comm open flag (cleared by boot teardown)
const uint32_t psoc_greeted = psoc + 0x80f4u;
const uint32_t framebuffer = 0x8803dc58u;    // current display framebuffer pointer
const uint32_t frame_pending = 0x11905f30u;  // display mailbox flag (vsync ISR clears)
// the vsync (PINT) callback never runs at cold time and the
// display DMA busy flag is already stale (1) at entry, so frames were drawn
// but never sent. Present synchronously like the stock 88a1de7c instead.
const uint32_t smc_dma_active = 0x11905cc0u; // display DMA busy (DMA ISR or 889eed4c clears)
const uint32_t display_dma_stat = 0x200a3030u;
const uint32_t dma_running = 0x700u;
// Framebuffer: 480 rows x 512 bytes (16-bit pixels), the range the stock
// render's cache flush 889eea0e covers. The first is the stock one, where its pointer word stays (the stock console, an
// OS's display start); the second is ours. key_ui_present.ipp draws them in turn.
const uint32_t framebuffer_bytes = 0x3c000u;
const uint32_t buffers[2] = {0x8c000000u, XYF_SECOND_FRAME_BEGIN};
static_assert(XYF_SECOND_FRAME_END - XYF_SECOND_FRAME_BEGIN == framebuffer_bytes, "the second framebuffer's size");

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
// 400 MHz core clock (stock timer rate word 0x88a2ef28 = 400000000):
// 390625 units of 1024 cycles per second, so ms = units / 390.625 = units *
// 0.00256 ~= units * 21 / 8192 (+0.14%; no division; clock: no overflow for ~3 h).
// Not *41/16, which gives microseconds: a "20 s" timeout would be 20 ms.
uint32_t ms_since(uint32_t start) { return xyf::clock::ms_from_units(cycles_div1024() - start); }

namespace stack_mark = xy_forever::stack_mark;
const uint32_t stack_top = XYF_STACK_END;
uint32_t stack_pointer() {
    uint32_t sp;
    XYF_STACK_POINTER(sp);
    return sp;
}
// Paint the unused stack below the live frame (from module end) so the
// report shows the deepest stack the stock PSoC/display code reached.
uint32_t paint_stack() {
    uint32_t begin = (XYF_ADDR(uint32_t, XYF_MODULE_END) + 3u) & ~3u;
    if (begin < XYF_STACK_PAINT_FLOOR) begin = XYF_STACK_PAINT_FLOOR;
    const uint32_t end = (stack_pointer() - 256u) & ~3u;
    for (uint32_t a = begin; a < end; a += 4) *reinterpret_cast<volatile uint32_t*>(a) = stack_mark::paint;
    return begin;
}

// One noinline wrapper per stock entry: the address load stays next to its
// call, which keeps the builder's call-target audit straight-line and exact.
__attribute__((noinline)) void delay_us(uint32_t us) { reinterpret_cast<Delay*>(0x88a3426au)(us); }
__attribute__((noinline)) void poll() {
    const xyf::packet_engine::Hold hold; // its companion update decrypts
    reinterpret_cast<Poll*>(0x88a24922u)(psoc);
}
__attribute__((noinline)) void set_key_callback(void (*cb)(uint32_t, uint32_t)) {
    reinterpret_cast<SetKeyCallback*>(0x88a245dcu)(psoc, cb);
}
__attribute__((noinline)) void wait_dma() { reinterpret_cast<WaitDma*>(0x889eed4cu)(); }
__attribute__((noinline)) void transfer(uint32_t i) { // returns once its DMA started
    reinterpret_cast<Transfer*>(0x889efa6au)(buffers[i], 0);
}
__attribute__((noinline)) void close_links() { reinterpret_cast<CloseLinks*>(0x88a35e82u)(1); }
// The key poll (key_ui_keys.ipp read_keys): the stock poll calls on_key for each key that came.
void poll_keys() { poll(); }
// B runs an interrupt handler (IPEND): no frame, no key poll from there.
bool in_interrupt() { return (word(0x1fc02108u) & 0x7fe0u) != 0; }
// Same cache maintenance as the stock render (889eea0e -> 8803d000 FLUSH loop), over bytes from..to of a buffer.
void flush(uint32_t i, uint32_t from, uint32_t to) {
    const uint32_t fb = buffers[i];
    for (uint32_t a = fb + (from & ~31u); a < fb + to; a += 32) XYF_FLUSH(a);
    XYF_SSYNC();
}

// Bounded: the stock 889eed4c spins until the DMA is idle, so check first. The DMA status is a system MMR: read
// with the anomaly 19000058 workaround (smmr.hpp).
bool dma_runs() { return (xyf::smmr::read32(display_dma_stat) & dma_running) != 0; }
bool dma_idle(uint32_t limit_ms) {
    const uint32_t start = cycles_div1024();
    while (dma_runs())
        if (ms_since(start) > limit_ms) return false;
    return true;
}
uint16_t* buffer(uint32_t i) { return reinterpret_cast<uint16_t*>(buffers[i]); }
bool dma_busy() { return byte(smc_dma_active) != 0; }
void clear_busy() { *reinterpret_cast<volatile uint8_t*>(smc_dma_active) = 0; }
#if defined(XYF_DISPLAY_SYNC)
// The panel's refresh signal: port A, pin 7, an input since the bootloader's start (docs/hardware/display.md). A read of a
// register the stock bootloader reads too, with the anomaly workaround.
struct SyncPin {
    bool enabled() const { return (xyf::smmr::read32(0x20040024u) & 0x80u) != 0; }
    bool high() const { return (xyf::smmr::read32(0x2004000cu) & 0x80u) != 0; }
    uint32_t now() const { return cycles_div1024(); }
};
const SyncPin sync_pin = {};
xyf::display_sync::State sync_state XYF_DATA = {};
#endif
struct Drawn;
// What a picture is for: moves, the next one of a screen that moves by itself (nothing else on it changed; its caller
// asked frame_due); changed, the screen as it is now (while something runs it can stay owed: change_due); must, one that
// has to show whatever it takes (the crash, a start, the last one before a boot).
enum Picture { moves, changed, must };
void present(Picture picture);
xyf::screen::Kind screen_kind();
xyf::gfx::Span draw_screen(uint16_t* fb, xyf::screen::Kind kind, bool moving, Drawn& d);

#include "key_ui_keys.ipp" // the keys, the screen's facts, whether the menu is wanted (shared with the simulator)
#include "key_ui_where.ipp" // where B waits (shared with the simulator)
#include "key_ui_crash.ipp" // the crash screen: its record and text, before the draw
#include "key_ui_present.ipp" // a picture drawn and sent: two framebuffers in turn
#include "key_ui_display.ipp" // the screen model, what a picture draws

// 0 unchecked, 1 display code matches its CRC, 2 refused (never draws).
volatile uint32_t service_checked XYF_DATA = 0;
bool display_checked() {
    if (!service_checked) service_checked = crc_at(spans[0].address, spans[0].bytes) == spans[0].crc ? 1u : 2u;
    return service_checked == 1u;
}

// ---- B's menu (xy_forever_key_ui, below): the checks before it, the heap around it; its loop: key_ui_menu.ipp

// Whether the menu opens: wanted (key_ui_keys.ipp), and the stock code it calls as checked. False: r.exit_reason says
// why not, and no stock call was made.
bool menu_opens(Result& r) {
    if (!menu_wanted(r)) return false;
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

// The end of a menu pass (key_ui_menu.ipp): shorter while MTP traffic runs or a screen moves, whose next picture
// is due to the millisecond; none while a job works.
const uint32_t moving_pause_us = 500;
void pass_pause(bool plan) {
    uint32_t pause = plan ? 0u : xy_forever::usb_menu::menu_pause_us();
    if (moving_pace() == xyf::motion::full && pause > moving_pause_us) pause = moving_pause_us;
    if (pause) delay_us(pause);
}

#if defined(XYF_SIGNAL_PROBE)
#include "key_ui_signal.ipp" // the refresh signal's test
#endif
#include "key_ui_menu.ipp" // the menu loop: its pass in steps (shared with the simulator)
}

// B's menu: the checks, the first frame, the key link, the menu, then the stock teardown before the boot goes on.
extern "C" void xy_forever_key_ui() {
    Result& r = result;
    r.version = 4; // 4: menu (layout as 3)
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
    first_picture();
    r.stages |= stage_display;
    if ((r.presents || home_kept) && dma_idle(200)) r.stages |= stage_displayed; // first frame finished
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
        r.exit_reason = exit_link; // no menu: the fault screen follows (xy_forever_no_image)
    } else run_menu(r);
    crash_off(); // the vector the stock code left, before any hand-off
    set_key_callback(0);
    // Same stock teardown the bootloader ran before handoff; closes are
    // guarded by each transport's open flag, so repeating it is idempotent.
    close_links();
    if (!byte(psoc_open)) r.stages |= stage_closed;
    display_finish();
    r.heap_results |= heap_check(r.heap_brk_after) << 16;
    r.stack_used =
        stack_mark::used(XYF_PTR(const volatile uint32_t*, painted), XYF_PTR(const volatile uint32_t*, stack_top));
    r.end_ms = ms_since(r.start_cycles);
}

#if defined(XYF_FRAME_LOG)
namespace xy_forever { namespace key_ui {
// the frame log (key_ui.hpp), on the menu log's clock (usb_menu clock_ms) where there is one. Not inlined: the
// verifier finds the frame log by this symbol.
// the pass's longest part so far (key_ui.hpp Lap): its tag and length, and when the last part ended.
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
uint32_t frame_shown() { return buffers[shown]; }
// before B resets, the last frame's display DMA done (present returns while it runs; on A none ever started) and
// the stock vector back.
void crash_disarm() {
    if (frame_sending && dma_idle(50)) wait_dma();
    crash_off();
}
#if defined(XYF_CRASH_TRIGGER)
bool crash_armed_now() { return crash_armed != 0; }
void crash_fault(uint32_t kind) {
    if (crash_armed) xyf_crash_fault(kind);
}
#endif
}}

namespace xy_forever { namespace key_ui {
// Same present path as the menu (stock wait_dma/transfer), gated by the CRC of
// the display span; never touches the PSoC link.
#if defined(XYF_EMMC_PROBE)
void emmc_snapshot(const xyf::emmc_probe::Report& report) {
    if (!display_checked()) return;
    emmc_report = &report;
    show(4, "");
}
#endif
#if defined(XYF_EMMC_STATUS)
void emmc_result(uint32_t stage, const xyf::emmc_status::Report* report) {
    if (!display_checked()) return;
    status_page = stage + 1;
    status_report = report;
    show(4, "");
}
#include "key_ui_emmc.ipp"
#endif
bool fault_screen(const char* line) {
    if (!display_checked()) return false;
    fault_line = line;
    show(4, "");
    return true;
}
}}
