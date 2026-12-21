#ifndef XYF_USB_SERVICE_HPP
#define XYF_USB_SERVICE_HPP
#include <stdint.h>
#include "usb_proto.hpp"
#include "cold_storage.hpp"
#include "xyf_settings.hpp"
#include "xyf_pack_plan.hpp"
namespace xyf { namespace library {
struct Library;
}}
namespace xyf { namespace menu {
struct State;
}}   // xyf_menu.hpp (settings_view)
// XY Forever USB service (processor b; XYF_USB_SERVICE). Lets the
// host tool (xyf_host.py) read status/files, stage a build, install it into
// the NAND boot partition and reboot, without the dev menu or key presses.
//
// Entry (boot model v3, Test 065): the menu is home. b's file boot opens the menu
// with USB after our own REBOOT (marker), with PLAY at power-on, or when the default
// can't boot; menu_start_usb restarts the stock smxUSBD with the CDC "Serial"
// function only (88a35044 mask 0x400) and the menu loop answers every command
// (home_pump). menu_release() stops USB (88a34fec(1)) before any boot.
//
// Safety (docs/SAFETY.md):
//  - every stock function reached is CRC-checked first (usb_spans.hpp);
//  - INSTALL accepts only a staged image whose SHA-256 the host announced
//    (PUT_BEGIN) AND confirms again (INSTALL token), that parses as an LDR
//    stream, carries the XY Forever cold descriptor and fits the boot
//    partition; it writes only through the stock commit-last A/B writer
//    88a06a7e, then reads the active boot partition back sector by sector;
//  - a answers only the exact Track-5 request set (storage_server.hpp);
//  - never SPI flash, companions or SPI metadata.
namespace xy_forever { namespace usb_service {
#if defined(XYF_SIM)
uint32_t idle_gc_state(); // simulator-only: active/open-file flags and reference count
#endif

static const uint32_t magic = 0x31425355u;          // "USB1"
// b SDRAM (hold-mode b never uses its session scratch 0x8b800000..0x8b810000
// except the remote-read tail): frame buffers, file buffer, read-back buffer.
static const uint32_t rx_frame = 0x8b800000u, tx_frame = 0x8b802000u, file_buffer = 0x8b804000u;
static const uint32_t rx_chunk = 0x8b80c000u, rx_chunk_bytes = 0x800u; // CDC reads (Test 038: was 256 B on the stack)
// Test 038: a 4 KiB READ_FILE reply hung b (the 1.6 KB STATUS reply never
// has); ranged reads return at most 1 KiB until that is understood.
static const uint32_t read_range_max = 1024;
// SCREEN (Test 053): read-only view of b's display framebuffer (pointer at the
// stock word 0x8803dc58, as key_ui; layout in ui_gfx.hpp: 480 columns stored
// right-to-left, 256 RGB565 pixels each). Only inside [fb, fb + screen_bytes).
static const uint32_t screen_pointer = 0x8803dc58u, screen_bytes = 0x3c000u;
// PSoC power status (stock 88a1c8fc reads it; 88a1cc38 stores it): 0x16 = USB power.
// Recorded only: it read 0x10 on charging-path boots and fast power cycles alike
// (Test 039 reports 031-033 / 038), so it cannot detect USB.
static const uint32_t power_status_address = 0x88a1cdb4u, power_status_usb = 0x16;
// Reboot marker (Test 040): REBOOT writes {magic, ~magic, count} here and flushes
// it before the processor reset; SDRAM survives the reset (not a power-off). The
// next cold entry sees it, clears it and runs the service even though the stock
// bootloader did not start USB. Above the staging/read-back buffers; no LDR
// record of an XY Forever build or the stock OS loads it.
static const uint32_t reboot_marker = 0x8bfff000u, reboot_magic = 0x52465859u; // "YXFR"
// Marker words: magic, ~magic, reason, crash restarts. Reason active = the service
// was running (set once it starts, cleared on every clean exit): a reset of b
// therefore comes back into the service, at most max_crash_restarts times
// in a row, then the boot is normal.
static const uint32_t marker_reboot = 1, marker_active = 2, max_crash_restarts = 3;
// Test 057's USB probe (b started USB itself and waited probe_ms for the stock
// host bus-reset flag at host_flag/host_stamp) was removed after Test 060; its
// constants stay for report decoding. present = 4 meant "probe found a host".
static const uint32_t probe_ms = 1500, probe_present = 4;
static const uint32_t play_present = 5; // Test 063: service entered with PLAY at power-on
static const uint32_t host_flag = 0x88a35929u, host_stamp = 0x88a3592cu;
// HOLD (Test 041; v3: home_pump): payload u32 1 keeps home (the menu), 0 leaves it
// to the menu's own rules; the marker reason flag carries it across REBOOT.
static const uint32_t marker_held = 0x100u;
// Reason bit 0x200 (the removed watchdog guard) is retired: never set, ignored.
// Test 064 (project rule): REBOOT payload u32 target: 0 (or none) = back into the
// USB service (as before), 1 = straight to the OS (no marker), 2 = the boot menu
// with USB (marker_menu; like PLAY at power-on). Also from the menu over USB.
static const uint32_t marker_menu = 0x400u;
// A good INSTALL came before this REBOOT: the menu it opens says so once (start_note). Older builds ignore it.
static const uint32_t marker_installed = 0x1000u;
static const uint32_t reboot_service = 0, reboot_os = 1, reboot_menu = 2;
// #349: the marker "OS started" (reason marker_os alone; word 12: the address of the OS's greet flag, below). As B
// starts a stock OS it knows, it leaves this marker. The next start opens the menu only if the flag is 1 (a host sent
// TE's greet before the OS's reboot, `xyf menu`); otherwise it clears the marker and boots as after a power-on.
static const uint32_t marker_os = 0x800u;
// The stock OS's greet (TE SysEx command 1, F0 00 20 76 21 40 40 00 01 F7; OS 1.2.1 dispatcher 8d57aa2c, op 1 at
// 8d57abb8) sets a byte flag to 1 ("enable secret MTP mode until disconnect": it picks the vendor MTP descriptor at the
// next enumeration). The OS image's own data sets it to 0 at every OS load, so after the OS's reboot (a soft reset:
// SDRAM kept) it says whether a host greeted. One site per OS family: the store's code bytes and the flag. 1.2.1 and
// the Open-XY builds made on it: 8d57abc4 R0 = R6, 8d57abc6 B[0x840068ac] = R7 (R7 = 1). 1.2.5 is not confirmed.
struct GreetSite {
    uint32_t code;
    uint8_t bytes[10];
    uint32_t flag;
};
static const GreetSite greet_sites[] = {
    {0x8d57abc4u, {0x06, 0x30, 0x00, 0xd8, 0x00, 0x84, 0xac, 0x68, 0x07, 0x0a}, 0x840068acu}};
// Result.greet: the "OS started" marker's flag as this start found it (none: no such marker).
enum Greet : uint32_t { greet_none = 0, greet_unset, greet_set, greet_refused };
// config.boots_next with prepare (Test 048): b waits up to this long for a's state write of the default to finish.
static const uint32_t write_patience_ms = 60000;
// config.boots_next with prepare, for the request gates (busy, the USB line): a storage change, where the pick alone
// is none. Not a protocol type (above 0xff).
static const uint32_t t_prepare = 0x100u | xyf::usbp::t_boots_next;
static const uint32_t image = 0x8b820000u, image_capacity = 0x700000u; // staging (b)
static const uint32_t readback_buffer = 0x8bf20000u, readback_sectors = 128; // 64 KiB, end of staging
// Install log (Test 035, version 3): while the stock writer runs, b's stock log
// level [0x11b00074] is raised to 3 and the four stock log sinks (0x8803d06c,
// muted by the peer session) hold only log_sink; each line goes to the host as
// an unsolicited t_log frame (seq 0) built in log_frame. Restored before any
// session step (poll() requires muted sinks). Never sent from an interrupt
// (IPEND) and never after the first line the host did not take.
static const uint32_t log_frame = 0x8b80e000u, log_text_max = 200;
static const uint32_t log_level_address = 0x11b00074u, log_sinks = 0x8803d06cu, log_level = 3;
static const uint32_t log_time_bytes = 4; // 11a01d96 line prefix (binary)
static const uint32_t descriptor_magic = 0x584c4348u; // cold descriptor "HCLX" (xyf_build.py)
enum Exit : uint32_t {
    exit_none = 0,
    exit_not_present,
    exit_identity,
    exit_not_configured,
    exit_no_hello,
    exit_continue,
    exit_idle,
    exit_cap,
    exit_reboot,
    exit_link
};
struct Result {
    uint32_t magic, version, role, present;
    uint32_t identity, exit, configured_ms, hello_at_ms;
    uint32_t frames, bad_crc, dropped, replies;
    uint32_t write_errors, reads, read_bytes, last_type;
    uint32_t last_status, put_size, put_received, put_crc;
    uint32_t put_ok, install_status, install_written, install_ms;
    uint32_t verify_partition, verify_sectors, verify_mismatch, capacity;
    uint32_t heap_before, heap_after, start_cycles, end_ms;
    // a (role 0): install-mode counters (storage_server serve_install); a_selected: the confirmed
    // partition | 1 << 8 while a boot-partition select was attempted
    uint32_t a_identity, a_install_enabled, a_selects, a_trims;
    uint32_t a_reads, a_writes, a_refused, a_selected;
    uint32_t a_last_refused, a_reboot, stack_used, a_state_write; // status | result << 8 | step << 16 | seq << 24
    // Version 2 (Test 031 found 0 bytes received after the host opened the
    // port): CDC receive counters and read-only USB snapshots (diag_layout).
    uint32_t rx_events, rx_bytes, diag_count,
        stock_callback; // CDC receive callback found at start (cleared while serving)
    uint32_t stage2[8]; // stage-2 load record (s2w_* words below; was diag[0][0..7])
    // Version 5 (#107), in the first unused diag words: the build identity (usb_service_identity.ipp).
    // release: XYF_VERSION_CODE; image: the first 4 bytes of the running image's SHA-256 (hello image=);
    // image_state: ImageState (0 not started: no menu this boot); image_ms: menu start to known (ms);
    // image_kcycles: the hashing's own time, CYCLES / 1024.
    uint32_t release, image, image_state, image_ms, image_kcycles;
    // Version 6 (#314), the next unused diag words: replies that could not be written into the CDC (send's bound
    // passed; each one also counts in write_errors). reply_outages: outages this boot (a failed reply after one that
    // got out); reply_out_ms: now() | 1 when the current one began (0: replies get out; the reply that ends an outage was
    // composed while it ran, so it still shows it); reply_outage_max_ms: the longest that ended.
    uint32_t reply_outages, reply_out_ms, reply_outage_max_ms;
    // Version 7 (#349): boot_marker: the marker's reason word this start found (0: none; marker_os, marker_reboot |
    // marker_menu, marker_active | ...); greet: Greet, what the "OS started" marker's flag said.
    uint32_t boot_marker, greet;
    uint32_t diag[54]; // unused since Test 041 (diag_count 0)
    // Version 3 (Test 034 INSTALL gave no reply): install log forwarding.
    uint32_t log_lines, log_sent, log_skipped, log_level_before;
    uint32_t log_sink_before, install_step, install_step_ms, session_cap;
    // Version 4 (Test 038: REBOOT / fast power cycle skipped the service):
    // present = 1 stock USB running, 2 USB power only (service started anyway).
    uint32_t power_status, boot_reason, crash_restarts,
        retired_kicks; // present: presence() | held << 4; retired_kicks: always 0 (was the removed guard's count)
};
static_assert(sizeof(Result) == 132 * 4, "Result layout");
// stage2[] (usb_service.cpp stage2_load): words, and the status word's values. detail: the
// file client's status (missing, link, read), the xyf::stage2::Check (check), or stage 2's answer
// (init, hook). reads: stage-2 file reads this boot (a plain boot: none).
enum Stage2Word : uint32_t {
    s2w_status = 0,
    s2w_detail,
    s2w_version,
    s2w_bytes,
    s2w_load_ms,
    s2w_trace_code,
    s2w_trace_value,
    s2w_reads
};
enum Stage2Status : uint32_t {
    s2_none = 0,
    s2_loaded,
    s2_missing,
    s2_link,
    s2_read,
    s2_check,
    s2_copy,
    s2_init,
    s2_hook
};
// install_step: last step INSTALL reached (also sent as a log line).
enum InstallStep : uint32_t {
    step_none = 0,
    step_checked,
    step_a_install,
    step_capacity,
    step_writer,
    step_writer_done,
    step_verify_done
};
// One snapshot (all reads are side-effect free: no MUSB interrupt-status or
// FIFO registers, which clear or pop on read):
//  [0] ms since start   [1] SEC SCTL 0x4d  [2] SEC SSTAT 0x4d  [3] SCTL 0x4e  [4] SSTAT 0x4e
//  [5] FRAME | POWER << 16 | FADDR << 24   [6] INTRTXE | INTRRXE << 16
//  [7] INTRUSBE | DEVCTL << 8 | INDEX << 16
//  [8 + 2k] EP(k+1) RXCSR | RXCOUNT << 16, [9 + 2k] TXCSR | RXMAXP << 16 (k = 0..2)
//  [14 + j] DMA channel 2j CTL | channel 2j+1 CTL << 16 (j = 0..3)
//  [18] CDC port 0 pointer [0x880734bc]  [19] port +4 (line state open)
//  [20] RX ring pointer (port +0x18)  [21..23] ring +0, +8, +0xc
extern Result result;
// Both roles: CRC of every span in usb_spans.hpp (bit i set = span i differs,
// folded into 32 bits). 0 = identical to the authenticated bootloader.
uint32_t identity();
#if defined(__bfin__)
uint32_t presence(); // 0 none, 1 stock USB running, 3 after an XY Forever REBOOT
// Role 0: set the library default to the entry whose id hashes to hash (the
// only write; xyf::state_write + cold_storage write_state_slot). Records
// result.a_state_write. Uses the file server's read-only mount (one per boot).
#if defined(XYF_USB_SET_DEFAULT)
void a_set_default(cold_storage::Stock121ReadOnlySession& storage, const xyf::library::Library& library, uint32_t hash);
#endif
// Dry-run boot (Test 045, product build): CONTINUE with payload u32 1. b tells
// a (dry_run_item); both run the whole file/library boot (scan, transfer,
// admit, commit, hand-off copy) and then, instead of starting the OS, b saves
// its file_boot result at dry_run_area {magic, bytes, block} and both reset;
// b's reboot marker brings the service back and STATUS returns the block.
// No OS runs and nothing is written to storage.
static const uint32_t dry_run_item = 9, dry_run_area = 0x8bffe000u, dry_run_magic = 0x59524458u; // "XDRY"
static const uint32_t dry_run_max_bytes = 0x800u;
bool dry_run_requested();
void a_dry_run(); // role 0: b sent dry_run_item
// Saves block (b only), sets b's reboot marker, resets. Never returns.
void dry_run_finish(const void* block, uint32_t bytes);
// Test 058 (b): the menu has USB (menu_start_usb); menu_release() stops USB before any boot.
bool menu_requested();
void menu_release();
// Test 062 (b): progress lines on the service screen (drawn only if a host said HELLO this boot).
void progress(const char* a, const char* b);
#if defined(XYF_USB_SERVICE)
void stack_watch(uint32_t painted_begin); // b's painted stack floor; STATUS reports stack_used live
#else
inline void stack_watch(uint32_t) {}        // no USB status in builds without the service
#endif
#if defined(XYF_ONE_SESSION)
// Test 065 (b): one link session; the menu is home and answers every USB command.
void rpc_reset(uint32_t item);
bool home_active();
bool home_begin();
// #356: what home_begin found, for the menu log: the reboot marker's reason in words (0: no marker).
const char* home_why();
void home_start();
// b, right before a file boot starts the OS (image: its LDR, bytes long, at the RAM-boot source). dev
// (xyf_boot::choose_dev): the marker as "menu" (marker_reboot | marker_menu, 0 crash restarts), so the OS's own restart
// (its reboot SysEx, `xyf menu`, #345) opens the menu again. Otherwise "OS started" (marker_os) when the image holds a
// known greet site (#349), else cleared. A power-off clears SDRAM: a plain power-on is unchanged.
void home_os_start(bool dev, const uint8_t* image, uint32_t bytes);
// #349: the greet flag's address when the image holds a known greet site with the flag 0 at load, else 0.
uint32_t greet_flag(const uint8_t* image, uint32_t bytes);
uint32_t home_pump();
// #144: the menu loop's pause after a pass (us): 5 ms, shorter while MTP traffic is active; #416: 0 while a job works. drawn(start): a redraw
// that began at start (cycles), counted in MTP's timing while that traffic is active.
uint32_t menu_pause_us();
#if defined(XYF_FRAME_LOG)
// #415: the menu log's clock (ms since this boot's service began), for key_ui's frame log (measuring builds).
uint32_t clock_ms();
#endif
// A valid request (any, hello and diag.status too) came within host_activity_ms: the screen saver counts it as activity
// (key_ui), so it never spends the menu loop's time on frames while a host talks to the device.
bool host_requested();
void drawn(uint64_t start);
// b: the menu has USB on. A lost link then keeps the menu: USB still answers (commands
// that need a get link) until a power cycle; b never resets itself on it.
bool home_usb();
// b: what the menu shows of the host (key_ui draw_screen). host_seen: a valid frame arrived within
// host_seen_ms (the USB mark: steady under scripts/keepalive.sh, one status call about every 2.5 s, and out
// within 5 s of the host's last frame). host_activity: while a job started over USB runs ("USB: building
// Open-XY", "USB: changing content"), or within host_activity_ms of a request that changes something
// ("USB: installing XY Forever", "USB: setting the default", ...; #413: never a file write), that line; else
// null. After a good install its line stays until the restart, another change or host_seen_ms without the host.
// First of all (#314), while replies cannot be written (Result reply_out_ms): "USB: replies are not getting out. Reconnect the cable.", so a USB link that stopped answering while the menu runs is never silent.
// version_label: "v" and the release version HELLO reports (XYF_VERSION), the home page's corner.
// image_label: "image " and the image HELLO reports (8 hex digits; "..." until known; "unknown"); another
// pointer once the hash settles (image_step, about 0.5 s after the menu starts), so a drawn Info page can tell.
static const uint32_t host_seen_ms = 5000, host_activity_ms = 2000;
bool host_seen();
#if defined(XYF_MTP_USB)
// The screen's MTP mark: the composite is up and a transfer runs, or an MTP command arrived or an operation ended within
// mtp_seen_ms (5 s).
bool mtp_seen();
#endif
// 188: the marks the screen shows: bit 0 host_seen (USB), bit 1 mtp_seen (MTP; 0 without the composite), bit 2 the USB
// mark hollow, bit 3 the MTP mark hollow while a transfer runs (the same pulse rule) (xyf_usb_pulse.hpp: it turns while a host's write advances, and stays hollow when one is stuck).
uint32_t host_marks();
// #456: from the boot's key to the OS start, nothing new over USB. boot_claim: the menu left for a boot (on), or opened
// again (off: a choice that could not boot); boot_running: that, or a plan that ends in a boot runs (mods_io booting).
// Meanwhile every serial request answers booting (#470; busy before) but those that read RAM only, from a computer
// already trusted (a host that started the boot follows it: status, job.status, menu.converge's report, the menu log,
// the screen; a key for STOP), and every MTP operation but GetDeviceInfo answers Device_Busy, an open session ending
// (the responder's refuse).
// The boot itself waits for a transfer already running (menu_busy, page_busy), so the plan and a host never write
// at once. The progress screen draws no USB mark.
void boot_claim(bool on);
bool boot_running();
const char* host_activity();
// b: what the menu's first screen says of this start, once (key_ui: home's passing line), or null.
const char* start_note();
const char* version_label();
const char* image_label();
#if defined(XYF_USB_FILE_WRITE)
// b: the menu's Mods page (xyf_mods_io.cpp). mods_start: the start mods.apply runs (the same
// request bytes, SHA-256 included; status, job id, missing input; missing = mods_ids_taken with
// status state when both mods ids are the default and the boot-once entry). job_view: the running or last
// job as job.status sees it (state 0 none, 1 running, 2 ended; the library commit is phase finish,
// commit = 1 while it runs, done of 3; a failed commit is failed). job_stop (#291): the build paused, its output kept
// for the next start of the same request (phase cancelled; s_ok; s_state in the commit, which goes on to its end;
// s_not_found: no job runs; a content switch is shown with its own id, commit 0, and job_stop never stops it:
// s_not_found). mods_start's build is resumable (usb_service_mods_apply.ipp). page_serving: is A XY Forever's file
// engine (s_ok, else s_link; one request). page_mount: B's op-8 state, for the page's reads. page_busy:
// a job owns the slot (mods.apply or a content switch) or its write window is closing: the page
// sends no storage request then (no request; A's handles are gone after the window). It only asks (#379: the menu
// polls it every frame); page_claim asks as work about to use storage does, and first stops the idle blob collector.
static const uint32_t mods_ids_taken = 5;
struct JobView {
    uint32_t state, id, phase, done, total, error, status, debris, commit;
};
uint32_t mods_start(const uint8_t* payload, uint32_t length, uint32_t& job, uint32_t& missing);
void job_view(JobView& view);
uint32_t job_stop();
// #291: the boot plan is unfinished (xyf_converge.hpp plan_running_text in the fingerprint's place; one read).
bool plan_running();
uint32_t page_serving();
volatile uint32_t& page_mount();
bool page_busy();
bool page_claim();
// #418: page_busy only for work that ends by itself, which a boot can wait for: a record write (the config job: a
// setting or a pack saved at its quiet moment) or a write window closing. A build, a content switch, an adoption, an
// import, a host's transfer: not.
bool page_finishing();
// One turn of scratch for the Mods metadata reader, after page_busy() clears.
void* mods_metadata_work();
static const uint32_t mods_metadata_bytes = 0x10000u;
// the menu's Continue, Discard, Boot once and Set default while a job owns the write
// window: this line instead of the action (null: none runs; injected keys see it too).
inline const char* menu_busy() { return page_claim() ? "Busy: a build or content change is running." : nullptr; }
#endif
#if defined(XYF_USB_FILE_WRITE) && defined(XYF_USB_SET_DEFAULT) && defined(XYF_ONE_SESSION)
// b: the content switch (xyf_content_job.hpp), a job of B's menu loop. content_line: the menu's status line
// while a switch runs and once it ended; 0 when unchanged (kind: line_progress while it runs, line_stays its end: blank
// after a success, the menu showing the result itself, else a failure, or an offer). content_offer: that line offers to undo a change whose
// source is missing (the journal's previous entry); content_undo: the menu's PLAY on the first row then, the
// switch back to it, the default written when it succeeds (the status line: started, or why not; 0: no offer).
#define XYF_CONTENT_SWITCH 1
// #356: the menu's log (xyf_menu_log.hpp; usb_service_menu_log*.ipp), readable live (diag.menu_log) and durable in
// /yaffs2/xy-forever/log/menu.txt. menu_log_begin: this boot's lines start (role1_menu_boot, before its decision's
// line). menu_log_event: a line (the boot decision, a job, a restart). menu_log_shown: a line the screen shows, at most
// once per text and 30 s (the first part is the text; digits do not count). menu_log_leave: before a boot into a
// firmware (its RAM is lost), its line, then the file written and A's window closed (bounded; best effort).
// menu_log_restart: before a restart into the menu, its line only: the RAM log survives the reset (SDRAM) and the next
// boot carries it on (menu_log_begin), so a restart adds no storage write.
#define XYF_MENU_LOG 1
void menu_log_begin();
void menu_log_event(const char* a, const char* b = "", const char* c = "", const char* d = "");
void menu_log_shown(const char* a, const char* b = "", const char* c = "", const char* d = "");
void menu_log_leave(const char* a, const char* b = "");
void menu_log_restart(const char* a, const char* b = "");
enum LineKind : uint32_t { line_progress = 0, line_stays };
const char* content_line(uint32_t& kind);
bool content_offer();
const char* content_undo();
// b: the save sequence's storage steps (xyf_mods_io; xyf_config.hpp). content_switch: the switch to
// library entry id as a job, without writing the default (status as content_undo's start: s_ok started,
// s_busy, s_link, s_bad_request). config_store: the config job (job_view: phase 0 running, 8 done, 9 failed;
// error as a switch's): the record written (replaced by renames), A's window closed, then the default set to
// default_id unless it is that already ("" or 0: not changed). job_target: the entry the last mod job
// committed into ("mods-a" / "mods-b").
uint32_t content_switch(const char* id);
// #204: content_switch whose journal ends when it succeeds, with no default written: the switch before a boot once of
// id, and the switch back to the default when no setup is saved (nothing writes a record to end it).
uint32_t content_switch_once(const char* id);
// A content journal is open (job.json: a switch to finish or undo) or not read yet: a boot once waits for the menu's own
// replay (or its Continue) first.
bool content_unfinished();
// #178: library entry id from the stock updater's own os.ldr (usb_service_adopt.ipp; mode adopt_default: it is there,
// only the default), then id as the default; a job (job_view; error as a switch's; status as content_switch's start).
// #183, mode adopt_content: OS 1.2.1 entry id's content set (firmware.version, content.sha256) from the live
// /yaffs2/content/ as found (#407: its official paths, whatever their bytes; an op1_factory.json Open-XY added to put
// back, else as found); the default unchanged; nothing removed. Errors (status s_refused): e_info (9) id is not an
// OS 1.2.1 entry, e_content (15) the content is not in the official state (mods' content installed or a switch
// unfinished). Done at once when the entry has its content.sha256.
// #407, mode adopt_previous: library entry id ("previous") from /yaffs2/previous-os.ldr, the os.ldr the device ran
// before XY Forever (the install page moved it there), with the files of /yaffs2/content/ that are not official
// content and op1_factory.json as its own content (files.sha256's content/ lines), then id as the default. error 4: no
// such file, 9: the stock 1.2.1 image or an XY Forever image (no entry), else as the adoption's.
// #407, mode adopt_found: the first start's content: adopt_content's set for the OS 1.2.1 entry (when there is one), and
// when the previous entry is there, its content as installed: content-official/ (the set, the official op1_factory.json
// put back or as found), content-state.json installed for it; xy-forever/found.json (whether the set differs from official).
// adopt_uninstall_tidy: Open-XY's leftovers removed before an uninstall (#334): always recheck, refuse incomplete or
// managed content; writes no note.
// #417, mode adopt_upgrade: library entry id ("upgrade") from upgrade/'s os.ldr when it is not stock 1.2.1 (copied, upgrade/
// left as it is): "OP-XY <version>" from upgrade/'s os.version, else "Official firmware"; no content set (as any base but
// OS 1.2.1); never the default. error 4: no such file, 9: stock 1.2.1 or an XY Forever image (no entry), else as the
// adoption's.
enum AdoptMode : uint32_t {
    adopt_default = 0,
    adopt_copy = 1,
    adopt_content = 2,
    adopt_previous = 3,
    adopt_uninstall_tidy = 4,
    adopt_found = 5,
    adopt_upgrade = 6,
    adopt_check = 7 // #417: the uninstall's OS, checked as the uninstall checks it; nothing written (uninstall_check)
};
uint32_t adopt_start(const char* id, uint32_t mode);
// #291: STOP while adopt_content reads the content (nothing written yet): it ends now, error 19 (status s_cancelled);
// s_state past the reading (its writes go on to their end); s_not_found: no content set runs.
uint32_t adopt_stop();
// #183: can a mod build have base id's content set? s_ok: it has one, or the live content looks official (the official
// state, the 1.2.1 catalog) so the build's adopt_content can make it; s_refused with why (a sentence); else the status
// (busy, link, storage). Reads only.
uint32_t content_set_check(const char* id, const char*& why);
// #507: XY Forever's official copy (content-official/op1_factory.json) is missing and the content state is official,
// so adopt_content saves it from the stock set (when the live catalog is its list's). Reads only; false when unsure.
bool official_copy_due();
// The save-time log (xyf_save_log.hpp). save_log_begin: the Save key (the times start; the build, the
// switch and the record add theirs; the record's job writes the line); save_log_selection: what was asked;
// save_log_lap: the part from now (xyf::save_log::Part); save_log_drop: the Save failed (no line).
void save_log_begin();
void save_log_selection(uint32_t mods, bool expanded, uint32_t added, uint32_t removed);
void save_log_lap(uint32_t part);
void save_log_drop();
uint32_t config_store(const char* text, uint32_t length, const char* default_id);
// #197: the fingerprint (xyf_converge.hpp mark_path) replaced as config.json is, by the config job (no default change).
uint32_t mark_store(const char* text, uint32_t length);
// #293: the applied record (xyf_converge.hpp applied_path) replaced as config.json is (the config job, no default change).
uint32_t applied_store(const char* text, uint32_t length);
// #289: the first start's setup record (xyf_converge.hpp setup_path): "state=running", or with done "state=done",
// replaced as config.json is (the config job, no default change; status as config_store).
uint32_t setup_store(bool done);
// #508: per-firmware workspace swapping (usb_service_workspace.ipp). workspace_swap starts the swap job for target;
// workspace_needs_swap checks if workspaces is enabled and workspace-state.json does not match id.
uint32_t workspace_swap(const char* target);
bool workspace_needs_swap(const char* id);
// #290: the boot plan (xyf_mods_io's converge sequence). plan_progress: its step (1-based) of steps and the step's
// label, which every job.status reply carries (0, 0, "": no plan runs). The pack steps (xyf_pack_plan.hpp;
// usb_service_pack_plan.ipp): pack_scan reads the packs on the device into a (s_ok, or the failed request's status;
// #416: s_busy until it is read, a step a call: call again with the same a; pack_scan_now: all of it at once);
// pack_job_start starts one step (op of pack p; link: an import then links it): s_ok, s_busy (ask again) or why not;
// pack_job_view follows it (state 1 running, 2 ended; error 0 or a switch's e_content with status its cause; done,
// total: the import's files; folder: the pack's folder, an import's once it is published).
void plan_progress(uint32_t step, uint32_t steps, const char* label);
#if defined(XYF_TFW_CHECK)
struct PackJobView {
    uint32_t state, id, error, status, done, total, members; // members: an import's, extracted this run
    const char* folder;
};
// #418: pack p's name as the Content page shows it into out (room bytes): an imported pack's manifest name, a .tfw's
// from its kept peek (inbox-packs.json). False: not known (out "").
bool pack_title(const xyf::packs::Pack& p, char* out, uint32_t room);
// #418: a .tfw pack's size in bytes (its import's expected time), 0 when not known (or not a .tfw).
uint32_t pack_bytes(const xyf::packs::Pack& p);
// #418: an imported pack's files (its record's "files": deleting it or turning it on or off), 0 when not known.
uint32_t pack_files(const xyf::packs::Pack& p);
uint32_t pack_scan(xyf::packs::Actual& a);
uint32_t pack_scan_now(xyf::packs::Actual& a);
uint32_t pack_job_start(uint32_t op, const xyf::packs::Pack& p, uint32_t link);
void pack_job_view(PackJobView& v);
// #291: STOP in a pack step: an import pauses (what is extracted stays, the next import of it resumes), a delete's
// tree removal or a collection ends now (the step's status s_cancelled): s_ok. s_state: a one-request step, which ends
// at its next pass; s_not_found: no step runs.
uint32_t pack_job_stop();
#endif
// #293: the Content page's reading (usb_service_pack_list.ipp), off the page too: the packs on the device (0 until read;
// names: each one's name as the page shows it, by its index) and why the next boot's imports do not fit (0: they fit,
// or the sizes are not known yet).
const xyf::packs::Actual* content_packs(const char* const*& names);
const char* disk_refusal();
// The packs read again at the next chance (a host's config.set save may name a .tfw it put in the inbox after
// the last reading; its change and Home's pending state follow once read).
void content_stale();
// A file put in the inbox (an MTP copy, a streamed write; path: its full path): a delete mark on its name goes (the
// new copy is not the one marked).
void inbox_put(const char* path);
void inbox_put_name(const char* name); // (its name in the inbox)
const char* job_target();
// settings.json (xyf_settings.hpp). settings_load: once A serves, one bounded read (settings.json, else
// settings.json.old; absent or unreadable: the defaults); true when done (call each menu pass until then).
// settings: the record (the defaults until loaded). settings_store: the record replaced as config.json is (the
// config job with settings' paths, no default change; status as config_store).
#define XYF_SETTINGS 1
bool settings_load();
xyf::settings::Record& settings();
uint32_t settings_store();
// #187: settings_set, a value's knob on the Settings pages: B's copy takes value at once (#191), or the line why not
// (0: done; still reading, a newer record: never changed). #516: settings.set calls it too (usb_service_settings_cmd.ipp).
// settings_view, each menu pass: settings_load, the settings' values into the menu state; a change's write of the
// whole record (settings_store) at a quiet moment, xyf_settings.hpp quiet_ms after the last change (quick changes:
// one write), or the pass after the pages are left; the line about its end in line (0: none). True: draw again. A
// failed write is tried again on the next change, or on leaving. A power cut before the write loses only that change.
// serial_off, mtp_off (#191): USB mode as set (the composite always carries both): "mtp" turns serial off (every
// request but hello answers serial_off; hello serial=off), "serial" turns MTP off.
const char* settings_set(uint32_t row, uint32_t value);
// #318: the Uninstall page's confirmed hold (menu_uninstall: the line, the same job as boot.uninstall_start); while that
// job runs or its end shows, uninstall_key takes every key (m1, PLAY or STOP dismisses the end) and uninstall_message is the
// line on screen (0: none).
const char* menu_uninstall();
// #417: what the Uninstall page says it restores, checked as the uninstall checks it (an adopt_check job, nothing
// written), each menu pass with shown: the page is open (the check starts once a visit, when no other job runs; it
// ends when the page closes). xyf::menu::State::uninstall_os's values: 0 not known, 1 checking, 2 stock OS 1.2.1,
// 3 the previous entry, 4 none, 5 the upgrade entry.
uint32_t uninstall_check(bool shown);
bool uninstall_key(uint32_t key, bool pressed);
const char* uninstall_message();
// #418: the uninstall's progress screen while it runs (its end: uninstall_message alone): its step of uninstall_steps
// (checking the official OS, restoring official content, restoring the root OS file, writing the boot partition,
// removing XY Forever's files; 0: none runs), the step's part (part of parts done before the current one) and its
// count, done of total (0: not known yet) in unit: 2 bytes (the OS file the part reads or writes, the content checked),
// 1 files (the content restored, XY Forever's files removed), 0 none (a moment between: the bar holds).
static const uint32_t uninstall_steps = 5;
uint32_t uninstall_progress(uint32_t& part, uint32_t& parts, uint32_t& done, uint32_t& total, uint32_t& unit);
bool settings_view(xyf::menu::State& state, const char*& line);
// #455: a change not saved yet, its write still waiting for its quiet moment: a boot asks for it now (settings_now: the
// next menu pass starts it, as when the page is left) and waits for it (page_finishing), so it is part of that boot.
bool settings_waiting();
void settings_now();
// #289: the setup ended (xyf_mods_io setup_ended): its record "done" (setup_store) once no job runs. Until then the menu
// opens at every start and the setup runs again. #407: no question: power-on stays as settings.json says (absent:
// PLAY held for the menu).
void setup_end();
bool serial_off();
bool mtp_off();
// A key event (key_ui on_key; injected: the host's KEY command). While the #65 question is open it takes every key
// (true: not for the menu); only a real PLAY / STOP answers it (xyf_settings.hpp gate_key).
bool confirm_key(uint32_t key, uint32_t pressed, bool injected);
// #65 (usb_service_trust.ipp): the device asks "Allow this computer to control your OP-XY?" (key_ui draws it in
// place of the page). confirm_on: Ask before USB control as settings.json holds it (settings_load first; 1 until it
// is read): HELLO confirm=. trust_word: HELLO trust= (none, asking, allowed, refused).
bool trust_prompt();
uint32_t confirm_on();
const char* trust_word();
#endif
#endif
#if defined(XYF_SERVICE_ON_MARKER_ONLY)
// Test 060: the menu starts USB itself.
void menu_start_usb();
// 097: why menu_start_usb left USB off (stock code check failed), or 0.
const char* usb_notice();
#endif
// Both roles: stock processor reset (RCU), never returns.
void reset_self();
#endif
// Pure helpers (host-tested).
// Finds the cold descriptor magic followed by version 1 (4-byte aligned).
bool has_descriptor(const uint8_t* data, uint32_t size);
// UNINSTALL: the stock 1.2.1 os.ldr (the dev-menu restore image,
// private/xy-forever/recovery/stock-1.2.1/os.ldr), identified only by
// its exact size and SHA-256; the image itself is never embedded. It is
// written exactly as dev-menu Track 5 writes it (88a1f24a: 88a06a7e(buf,
// size, 0)). The real 1.2.1 SPI bootloader is not touched either way.
static const uint32_t stock_os_bytes = 2373336u;
static const uint8_t stock_os_sha256[32] = {0x60, 0x35, 0x8a, 0xfd, 0xaa, 0x9b, 0x58, 0xed, 0x40, 0x41, 0x16,
                                            0x02, 0xf6, 0xd5, 0xd4, 0xe1, 0xe3, 0xe0, 0x25, 0x53, 0xff, 0x2d,
                                            0xa7, 0xe2, 0x50, 0x38, 0xe7, 0x1d, 0xd0, 0x02, 0xb5, 0x2f};
// The official 1.2.1 content set (#183): the SHA-256 of its content.sha256 (the list form of docs/storage/packages.md:
// the 839 files of /yaffs2/content/, dlc/ and user/ aside) and of its op1_factory.json, and its firmware.version
// bytes. Facts about teenage engineering's files, never the files: a library entry's content set is written on the
// device only when its live content hashes to exactly this list (usb_service_adopt.ipp, the content set's mode).
static const uint8_t official_list_sha256[32] = {0x93, 0xcc, 0xa0, 0x70, 0x27, 0xe1, 0xf6, 0x19, 0xfb, 0x00, 0xed,
                                                 0x96, 0x47, 0x5f, 0xd6, 0x2b, 0x5e, 0xc0, 0x90, 0x36, 0x63, 0xe4,
                                                 0xae, 0x2c, 0x1b, 0x8c, 0x4a, 0x7e, 0x6c, 0xb5, 0x48, 0xff};
static const uint8_t official_catalog_sha256[32] = {0x36, 0xd1, 0x44, 0x44, 0xdc, 0xc1, 0x2c, 0xac, 0x8f, 0x33, 0x78,
                                                    0x4c, 0x4d, 0x0e, 0x96, 0x07, 0x9c, 0xfa, 0x0b, 0x50, 0x42, 0xac,
                                                    0x9e, 0xdf, 0xe3, 0x1d, 0x34, 0xcc, 0x9b, 0x30, 0x3f, 0xf0};
static const char official_version[] = "1.2.1+0\n";
// Image acceptance before anything is written. INSTALL: the XY Forever cold
// descriptor must be present (unchanged). UNINSTALL: size and SHA-256 (of the
// staged, PUT_END-verified image) must equal the stock constants exactly; no
// other descriptor-less image is ever accepted. Both then pass the native LDR
// structure check on the device.
bool accept_image(bool uninstall, bool descriptor, uint32_t size, const uint8_t* sha256);
// Boot partition sector-0 header written by 88a06a7e: version >= 2,
// logical bytes, CRC-32 of the logical bytes, valid byte, encrypted byte.
// Encrypted is 0 or 1: with the OTP key present the writer encrypts the source
// buffer IN PLACE (11a02170(buf, buf, ...)) and sets it, so the staged image
// is ciphertext afterwards (read-back compares ciphertext; no second INSTALL
// of the same staging).
bool header_matches(const uint8_t* sector, uint32_t size, uint32_t crc);
// boot.install's progress (1.37, #283): 88a06a7e is one blocking call with no progress of its own, but it logs each
// 128-sector write as "write sectors: FIRST-LAST" (mmc_tools[117]). The LAST sector of such a line, else 0.
uint32_t writer_sectors(const char* line);
}}
#endif
