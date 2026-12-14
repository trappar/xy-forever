#ifndef XYF_KEY_UI_HPP
#define XYF_KEY_UI_HPP
#include <stdint.h>
#include "where.hpp"
#if defined(XYF_FRAME_LOG)
#include "xyf_frame_log.hpp"
#endif
// Hold-key UI (processor b only; Test018 onwards). Reads the stock bootloader's
// boot-time key snapshot (PSoC request 0x41 reply, frame type 0x42, 10-byte key
// bitmap; bit i = key enum i, KPlay = 51). When the menu opens (PLAY held, or
// asked for by the host or a failed check): draws the XY Forever screens,
// re-opens the stock PSoC link, feeds key events to the menu, and closes the
// link again with the stock boot teardown before the boot continues.
// Otherwise (or on processor a) it makes no stock calls.
namespace xy_forever { namespace key_ui {
static const uint32_t magic = 0x3149554bu;     // "KUI1"
static const uint32_t max_events = 20;           // 24 in versions 1-2
enum Exit : uint32_t {
    exit_none = 0,
    exit_play = 1,
    exit_timeout = 2,
    exit_link = 3,
    exit_identity = 4,
    exit_role = 5,
    exit_no_play = 6,
    exit_snapshot = 7
};
// Stage bits, set in order reached.
enum Stage : uint32_t {
    stage_snapshot = 1,
    stage_play = 2,
    stage_identity = 4,
    stage_display = 8,
    stage_displayed = 16,
    stage_link = 32,
    stage_greeted = 64,
    stage_closed = 128
};
struct Result {
    uint32_t magic, version, role, stages;
    uint32_t frame_header;          // bytes 0x8807ce7e..81 (expect type 0x42, length 0x0a)
    uint32_t bitmap[3];             // bytes 0x8807ce82..8d (10-byte key bitmap + 2)
    uint32_t play_snapshot, identity_mismatch, framebuffer, start_cycles;
    uint32_t display_ms, link_ms, link_state, polls;
    uint32_t events, exit_reason, end_ms, heap_brk_before;
    uint32_t heap_brk_after, heap_results, last_event, stack_used;
    // Version 3: synchronous display present (no vsync interrupt).
    uint32_t dma_stat_entry;        // display DMA status (0x200a3030) before the first present
    uint32_t display_entry;         // smc_dma_active | frame mailbox flag << 8, at entry
    uint32_t presents;              // transfers started
    uint32_t present_skips;         // DMA not idle in time | stale busy cleared << 16
    uint32_t event[max_events];     // key | pressed << 8 | ms << 16
};
static_assert(sizeof(Result) == 0xc0, "Result layout");
extern Result result;
// #288: how long the menu's frames take, for the host (diag.status block FRM1). Times are in units of 1024 CPU
// cycles (2.56 us at 400 MHz); a min is 0 until its first sample. present() is synchronous end to end: it
// waits for any DMA still running, repaints all 480x216 RGB565 pixels, then the stock transfer (889efa6a with 1)
// sends the frame and returns only once the display DMA is idle again (its loop at 889efc12).
struct Frames {
    uint32_t magic, version, presents;                     // presents: frames measured (skipped ones are not)
    uint32_t draw_last, draw_min, draw_max;                // the repaint: draw_screen, where code, cache flush
    uint32_t transfer_last, transfer_min, transfer_max;   // the stock transfer: the frame's DMA, start to idle
    uint32_t present_last, present_min, present_max;      // the whole present(): wait + draw + transfer
    uint32_t wait_last, wait_max;                          // of that: the wait for a DMA still running at entry
#if defined(XYF_FRAME_LOG)
    xyf::frame_log::Log log;                               // version 3 (#415): frame and input intervals, hitches
#endif
};
static const uint32_t frames_magic = 0x314d5246u;          // "FRM1"
#if defined(XYF_FRAME_LOG)
static_assert(sizeof(Frames) == 14 * 4 + sizeof(xyf::frame_log::Log), "Frames layout");
static const uint32_t frames_version = 3;
// #415: a frame sent, a key poll, a press that changed something (key_ui.cpp): measuring builds only (xyf-build
// --xyf-frames); the product has no frame log, and its verifier refuses this symbol.
enum FrameMark { mark_frame, mark_input, mark_key };
void frame_log_mark(FrameMark mark);
// #416: where a long pass went. XYF_LAP(tag) ends a part of the menu loop's pass (the time since the last lap is that
// tag's); the next key poll's input gap, when a hitch, keeps the tag of its longest part (the ring entry's kind). A
// host request's handling: lap_command + its type. Names: census.py FRAME_LAPS.
enum Lap : uint32_t {
    lap_tail = 1,
    lap_settings,
    lap_knobs,
    lap_keys,
    lap_image,
    lap_stage2,
    lap_rehearsal,
    lap_pack_import,
    lap_pack_job,
    lap_turns,
    lap_job,
    lap_uninstall,
    lap_sweep,
    lap_streams,
    lap_settle,
    lap_menu_log,
    lap_close,
    lap_mtp,
    lap_trust,
    lap_receive,
    lap_tick,
    lap_mods_prepare,
    lap_mods_entry,
    lap_mods_pump,
    lap_action,
    lap_saver,
    lap_present,
    lap_mods_stage = 0x40,
    lap_mods_rest = 0x80,
    lap_pack_step = 0xc0,
    lap_command = 0x100
};
void frame_lap(uint32_t tag);
#define XYF_LAP(tag) ::xy_forever::key_ui::frame_lap(::xy_forever::key_ui::tag)
#define XYF_LAP_COMMAND(type) ::xy_forever::key_ui::frame_lap(::xy_forever::key_ui::lap_command + (type))
#define XYF_LAP_AT(tag, n) ::xy_forever::key_ui::frame_lap(::xy_forever::key_ui::tag + (n))
#else
static_assert(sizeof(Frames) == 14 * 4, "Frames layout");
static const uint32_t frames_version = 2;
#define XYF_LAP(tag) ((void)0)
#define XYF_LAP_COMMAND(type) ((void)0)
#define XYF_LAP_AT(tag, n) ((void)0)
#endif
extern Frames frames;
// The exception vector the stock code left, back in place if the menu had put the crash screen's there
// (key_ui_crash.ipp); a no-op otherwise (and on A). usb_service::reset_self calls it before B resets.
void crash_disarm();
// #114: B's where codes (where.hpp). A blocking wait on B holds a Where for its whole length (any return
// clears it) and calls wait() in its loop: past where::paint_ms while the menu has the screen, that paints the
// code in the top-right corner once (the menu's present, never from an interrupt); the end of a painted wait
// redraws without it. A nested wait puts the outer code back; the outer one counts again from there.
// Built with the USB service (the product builds); the narrow offline modes have no room (a Where does nothing).
#if defined(XYF_USB_SERVICE)
uint32_t where_enter(uint32_t code);     // returns the word before (for where_leave)
void where_wait();
// #416: the progress screen's next frame when one is due (frame_ms after the last; host work: host_frame_ms), from inside a wait (where_wait) or
// a job's own work (the pack import's checkpoint), so the screen keeps moving while B waits on storage or works. Only
// while the menu has the screen and a plan runs (mods_io::converging) or host work moves (usb_service::host_progress),
// never from an interrupt or inside a frame.
void job_frame();
void where_leave(uint32_t before);
// Inlined: an out-of-line destructor was called through a register (unresolved in the call audit).
class Where {
public:
    __attribute__((always_inline)) explicit Where(uint32_t code) : before_(where_enter(code)) {}
    __attribute__((always_inline)) ~Where() { where_leave(before_); }
    __attribute__((always_inline)) void wait() const { where_wait(); }

private:
    Where(const Where&);
    Where& operator=(const Where&);
    uint32_t before_;
};
#else
class Where {
public:
    explicit Where(uint32_t) {}
    void wait() const {}
};
#endif
#if defined(XYF_CRASH_TRIGGER)
// Test build xyf-crash-trigger only (#102): whether the crash vector is armed (the menu has the screen), and
// one chosen fault (1..4, key_ui_crash.ipp) when it is; returns otherwise. The simulator halts B instead.
bool crash_armed_now();
void crash_fault(uint32_t kind);
#endif
#if defined(XYF_SERVICE_SCREEN)
// Test 054: draw the USB service screen (b); false when the display code check failed.
bool service_screen(const char* a, const char* b, const char* c, const char* d);
// #187: a fault no menu follows ("Internal link lost.", "Firmware copy failed."): the same screen, titled "can't start".
bool fault_screen(const char* a, const char* b);
void inject_key(uint32_t key, uint32_t pressed);   // Test 058
#if defined(XYF_ONE_SESSION)
void refresh_catalog();                 // return to the main menu and redraw the current default
// A USB frame arrived (usb_service home_pump): while the menu loop has the screen, redraw it at once when
// the USB mark or the activity line changed (before a long request such as INSTALL runs).
void host_view();
#endif
#endif
}}
// Pre-copy hook; always returns (never stops the boot).
extern "C" void xy_forever_key_ui();
#endif
