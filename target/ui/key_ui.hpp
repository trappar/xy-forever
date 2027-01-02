#ifndef XYF_KEY_UI_HPP
#define XYF_KEY_UI_HPP
#include <stdint.h>
#include "diag/where.hpp"
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
#include "link/emmc_status.hpp"
#endif
#if defined(XYF_EMMC_PROBE) || defined(XYF_SIM)
#include "link/emmc_probe.hpp"
#endif
#if defined(XYF_FRAME_LOG)
#include "diag/frame_log.hpp"
#endif
// Hold-key UI (processor b only; onwards). Reads the stock bootloader's
// boot-time key snapshot (PSoC request 0x41 reply, frame type 0x42, 10-byte key
// bitmap; bit i = key enum i, KPlay = 51). When the menu opens (PLAY held, or
// asked for by the host or a failed check): draws the XY Forever screens,
// re-opens the stock PSoC link, feeds key events to the menu, and closes the
// link again with the stock boot teardown before the boot continues.
// Otherwise (or on processor a) it makes no stock calls.
namespace xyf { namespace tutorial {
struct Report; // ui/tutorial.hpp
}}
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
    exit_snapshot = 7,
    exit_hand_over = 8 // the version just installed starts: the picture stays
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
// how long the menu's frames take, for the host (diag.status block FRM1). Times are in units of 1024 CPU
// cycles (2.56 us at 400 MHz); a min is 0 until its first sample. present() draws what changed into the framebuffer that
// is not on its way to the display, waits for the last frame's DMA if it still runs (and a moving screen's next moment),
// then the stock transfer (889efa6a with 0) starts the frame's display DMA and returns; the DMA runs on (about 15 ms)
// while B goes on.
struct Frames {
    uint32_t magic, version, presents;                     // presents: frames measured (skipped ones are not)
    uint32_t draw_last, draw_min, draw_max;                // the repaint: draw_screen, cache flush
    uint32_t transfer_last, transfer_min, transfer_max;   // the stock transfer: until the frame's DMA started
    uint32_t present_last, present_min, present_max;      // the whole present(): draw + wait + transfer
    uint32_t wait_last, wait_max;                          // of that: the wait for the last frame's DMA and the pace
#if defined(XYF_FRAME_LOG)
    xyf::frame_log::Log log;                               // version 3: frame and input intervals, hitches
#endif
};
static const uint32_t frames_magic = 0x314d5246u;          // "FRM1"
#if defined(XYF_FRAME_LOG)
static_assert(sizeof(Frames) == 14 * 4 + sizeof(xyf::frame_log::Log), "Frames layout");
static const uint32_t frames_version = 3;
// a frame sent, a key poll, a press that changed something (key_ui.cpp): measuring builds only (xyf-build
// --xyf-frames); the product has no frame log, and its verifier refuses this symbol.
enum FrameMark { mark_frame, mark_input, mark_key };
void frame_log_mark(FrameMark mark);
// where a long pass went. XYF_LAP(tag) ends a part of the menu loop's pass (the time since the last lap is that
// tag's); the next key poll's input gap, when a hitch, keeps the tag of its longest part (the ring entry's kind). A
// host request's handling: lap_command + its type. Names: census.py FRAME_LAPS.
enum Lap : uint32_t {
    lap_tail = 1,
    lap_settings,
    lap_knobs,
    lap_keys,
    lap_image,
    lap_stage2,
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
// The framebuffer the display shows: the last picture sent (the USB screenshot).
uint32_t frame_shown();
// The exception vector the stock code left, back in place if the menu had put the crash screen's there
// (key_ui_crash.ipp); a no-op otherwise (and on A). usb_menu::reset_self calls it before B resets.
void crash_disarm();
// B's where codes (where.hpp). A blocking wait on B holds a Where for its whole length (any return clears it) and
// calls wait() in its loop, so the screen and the keys go on meanwhile (job_frame). A wait longer than
// where::long_ms gets a line in the menu's log once it has ended. A nested wait puts the outer code back.
uint32_t where_enter(uint32_t code);     // returns the word before (for where_leave)
uint32_t where_clock();                  // when it began (for where_leave)
void where_leave(uint32_t before, uint32_t since);
// a menu pass's keys and frame from inside a wait (Where::wait) or a job's own long work (the pack import's
// checkpoint): the keys read and shown (their actions run in the menu loop), the moving screen's next frame when due.
// Only while the menu has the screen, never from an interrupt, a frame, a key's handling or itself (key_ui.cpp).
// waits: B only waits for A meanwhile, so a picture costs the least there.
void job_frame(bool waits = false);
// A computer asked for the start that comes next: no question of ours holds it up.
void host_starts();
// The Bluetooth page while the sender works: keys read and dropped, the power controller's messages taken. line: for the
// simulator's log. Only from the menu's own action.
void bluetooth_pass(const char* line);
// An official firmware with this Bluetooth version was added, and the version's file is there: the install page asks once
// the menu is quiet, or before the start that follows, if it is newer than the chip's. version: that firmware's.
void bluetooth_brought(uint32_t app, const char* version);
// The install page's next picture, where the sender finds nothing on the line: the waves, and the bar on its way to done of
// all bytes. It draws and nothing else, and leaves the picture out rather than wait for anything.
void bluetooth_frame(uint32_t done, uint32_t all);
// A start's wait for A's first answer, before the menu (file_boot b_ask), ms so far. Past checking_ms A scans the whole
// volume, as it has no checkpoint: with one the longest answer took 0.64 s, without 9.5-22 s. The screen says so and
// moves. A does the check, on a memory of its own: B only asks for the answer, so the pictures cost it nothing but
// the one that is being drawn when the answer comes. checking_shows: it is on. checking_done: the answer
// is there; the picture stays until the next one.
static const uint32_t checking_ms = 1000;
void checking_wait(uint32_t ms);
bool checking_shows();
void checking_done();
// A start without PLAY (file_boot): the logo alone as soon as B can draw it ("": the name not known yet), then, once A
// has checked the firmware and B has asked for it, the line under it. Nothing when the menu drew that screen already, or when
// the display's code is not the one known. start_picture_stays: both boot, so the display is left as an OS takes it over.
void start_picture(const char* firmware);
void start_picture_stays();
// Inlined: an out-of-line destructor was called through a register (unresolved in the call audit).
class Where {
public:
    __attribute__((always_inline)) explicit Where(uint32_t code) : before_(where_enter(code)), since_(where_clock()) {}
    __attribute__((always_inline)) ~Where() { where_leave(before_, since_); }
    __attribute__((always_inline)) void wait() const { job_frame(true); }

private:
    Where(const Where&);
    Where& operator=(const Where&);
    uint32_t before_, since_;
};
#if defined(XYF_CRASH_TRIGGER)
// Test build xyf-crash-trigger only: whether the crash vector is armed (the menu has the screen), and
// one chosen fault (1..4, key_ui_crash.ipp) when it is; returns otherwise. The simulator halts B instead.
bool crash_armed_now();
void crash_fault(uint32_t kind);
#endif
static const char fault_title[] = "can't start";
// a fault no menu follows: what happened, and what to do (usb_menu power_cycle_text) (b); false when the display code
// check failed.
bool fault_screen(const char* line);
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
bool emmc_confirm();
void emmc_result(uint32_t stage, const xyf::emmc_status::Report* report);
#endif
#if defined(XYF_EMMC_PROBE) || defined(XYF_SIM)
void emmc_snapshot(const xyf::emmc_probe::Report& report);
#endif
void inject_key(uint32_t key, uint32_t pressed);
// The loop's own code only, never inside a wait: the clicks shown and not in effect yet (take_picks) take effect.
void take_clicks();
// menu.tutorial, from the website: action 1 ends the tutorial, 2 begins step, 3 only looks; how far it is then (tutorial.hpp).
void tutorial_asked(uint32_t action, uint32_t step, xyf::tutorial::Report& report);
void refresh_catalog(); // the library was read again: the new catalog, the page shown kept (menu rescan)
// A USB frame arrived (usb_menu home_pump): while the menu loop has the screen, redraw it at once when
// the USB mark or the activity line changed (before a long request such as INSTALL runs).
void host_view();
void burst_frame(); // keys and pictures inside a serial burst on a moving page or in the tutorial
// a frame of the running job's screen from inside a call that keeps the menu's passes waiting (the OS write)
void job_view();
}}
// Pre-copy hook; always returns (never stops the boot).
extern "C" void xy_forever_key_ui();
#endif
