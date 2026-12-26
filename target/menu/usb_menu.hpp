#ifndef XYF_USB_MENU_HPP
#define XYF_USB_MENU_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "usb/usb_proto.hpp"
#include "boot/cold_storage.hpp"
#include "records/settings.hpp"
#include "content/open_xy_mods.hpp"
#include "content/pack_plan.hpp"
namespace xyf { namespace library {
struct Library;
}}
namespace xyf { namespace menu {
struct State;
}}   // menu.hpp (settings_view)
// XY Forever USB service (processor b). Lets the
// host tool (xyf_host.py) read status/files, stage a build, install it into
// the NAND boot partition and reboot, without the dev menu or key presses.
//
// Entry (boot model v3): the menu is home. b's file boot opens the menu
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
namespace xy_forever { namespace usb_menu {
static const uint32_t magic = 0x31425355u;          // "USB1"
// b SDRAM (hold-mode b never uses its session scratch 0x8b800000..0x8b810000
// except the remote-read tail): frame buffers, file buffer, read-back buffer.
static const uint32_t rx_frame = 0x8b800000u, tx_frame = 0x8b802000u, file_buffer = 0x8b804000u;
// a 4 KiB READ_FILE reply hung b (the 1.6 KB STATUS reply never
// has); ranged reads return at most 1 KiB until that is understood.
static const uint32_t read_range_max = 1024;
// SCREEN: read-only view of b's display framebuffer (pointer at the
// stock word 0x8803dc58, as key_ui; layout in gfx.hpp: 480 columns stored
// right-to-left, 256 RGB565 pixels each). Only inside [fb, fb + screen_bytes).
static const uint32_t screen_pointer = 0x8803dc58u, screen_bytes = 0x3c000u;
// PSoC power status (stock 88a1c8fc reads it; 88a1cc38 stores it): 0x16 = USB power.
// Recorded only: it read 0x10 on charging-path boots and fast power cycles alike,
// so it cannot detect USB.
static const uint32_t power_status_address = 0x88a1cdb4u, power_status_usb = 0x16;
// Reboot marker: REBOOT writes {magic, ~magic, count} here and flushes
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
// HOLD (v3: home_pump): payload u32 1 keeps home (the menu), 0 leaves it
// to the menu's own rules; the marker reason flag carries it across REBOOT.
static const uint32_t marker_held = 0x100u;
// REBOOT payload u32 target: 0 (or none) = back into the
// USB service (as before), 1 = straight to the OS (no marker), 2 = the boot menu
// with USB (marker_menu; like PLAY at power-on). Also from the menu over USB.
static const uint32_t marker_menu = 0x400u;
// A good INSTALL came before this REBOOT: the menu it opens says so once (start_note). Older builds ignore it.
static const uint32_t marker_installed = 0x1000u;
// Or one that failed with the version before intact (marker_uninstall: an uninstall): that menu says so until a key.
static const uint32_t marker_failed = 0x2000u, marker_uninstall = 0x4000u;
static const uint32_t reboot_service = 0, reboot_os = 1, reboot_menu = 2;
// the marker "OS started" (reason marker_os alone; word 12: the address of the OS's greet flag, below). As B
// starts a stock OS it knows, it leaves this marker. The next start opens the menu only if the flag is 1 (a host sent
// TE's greet before the OS's reboot, `xyf menu`); otherwise it clears the marker and boots as after a power-on.
static const uint32_t marker_os = 0x800u;
// The stock OS's greet (TE SysEx command 1, F0 00 20 76 21 40 40 00 01 F7; OS 1.2.1 dispatcher 8d57aa2c, op 1 at
// 8d57abb8) sets a byte flag to 1 ("enable secret MTP mode until disconnect": it picks the vendor MTP descriptor at the
// next enumeration). The OS image's own data sets it to 0 at every OS load, so after the OS's reboot (a soft reset:
// SDRAM kept) it says whether a host greeted. One site per OS family: the store's code bytes and the flag. 1.2.1 and
// the Open-XY builds made on it: 8d57abc4 R0 = R6, 8d57abc6 B[0x840068ac] = R7 (R7 = 1). Open-XY's full memory moves
// both (docs/abi-1.2.1.md there: 8d4d0380 to 8229c000, 84000000 to 80100000). 1.2.5 is not confirmed.
struct GreetSite {
    uint32_t code;
    uint8_t bytes[10];
    uint32_t flag;
};
XYF_SHARED_CONST GreetSite greet_sites[] = {
    {0x8d57abc4u, {0x06, 0x30, 0x00, 0xd8, 0x00, 0x84, 0xac, 0x68, 0x07, 0x0a}, 0x840068acu},
    {0x82346844u, {0x06, 0x30, 0x00, 0xd8, 0x10, 0x80, 0xac, 0x68, 0x07, 0x0a}, 0x801068acu}};
// Result.greet: the "OS started" marker's flag as this start found it (none: no such marker).
enum Greet : uint32_t { greet_none = 0, greet_unset, greet_set, greet_refused };
// config.startup with prepare: b waits up to this long for a's state write of the default to finish.
static const uint32_t write_patience_ms = 60000;
// config.startup with prepare, for the request gates (busy, the USB line): a storage change, where the pick alone
// is none. Not a protocol type (above 0xff).
static const uint32_t t_prepare = 0x100u | xyf::usbp::t_startup;
static const uint32_t image = 0x8b820000u, image_capacity = 0x700000u; // staging (b)
static const uint32_t readback_buffer = 0x8bf20000u, readback_sectors = 128; // 64 KiB, end of staging
// The stock 1.2.1 writer: the header it writes last, the IV of its encryption.
static const uint32_t writer_header = 0x11802920u, writer_iv = 0x11802908u;
// Install log (version 3): while the stock writer runs, b's stock log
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
    // CDC receive counters (whether bytes arrive after the host opens the port).
    uint32_t rx_events, rx_bytes,
        stock_callback; // CDC receive callback found at start (cleared while serving)
    uint32_t stage2[8]; // stage-2 load record (s2w_* words below)
    // the build identity (usb_menu_transport.cpp). release: XYF_VERSION_CODE; image: the first 4 bytes of the
    // running image's SHA-256 (hello image=); image_state: ImageState (0 not started: no menu this boot); image_ms:
    // menu start to known (ms); image_kcycles: the hashing's own time, CYCLES / 1024.
    uint32_t release, image, image_state, image_ms, image_kcycles;
    // replies that could not be written into the CDC (send's bound passed; each one also counts in
    // write_errors). reply_outages: outages this boot (a failed reply after one that got out); reply_out_ms: now() | 1
    // when the current one began (0: replies get out; the reply that ends an outage was composed while it ran, so it
    // still shows it); reply_outage_max_ms: the longest that ended.
    uint32_t reply_outages, reply_out_ms, reply_outage_max_ms;
    // boot_marker: the marker's reason word this start found (0: none; marker_os, marker_reboot | marker_menu,
    // marker_active | ...); greet: Greet, what the "OS started" marker's flag said.
    uint32_t boot_marker, greet;
    // Install log forwarding.
    uint32_t log_lines, log_sent, log_skipped, log_level_before;
    uint32_t log_sink_before, install_step, install_step_ms, session_cap;
    // Why the service started (REBOOT and a fast power cycle skip it otherwise): present = 1 stock USB running, 2 USB power only
    // (service started anyway).
    uint32_t power_status, boot_reason, crash_restarts; // present: presence() | held << 4
};
static_assert(sizeof(Result) == 76 * 4, "Result layout"); // version 8 (xyf_dev/host/census_usb.py)
// stage2[] (usb_menu_stage2.cpp stage2_load): words, and the status word's values. detail: the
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
// Pure helpers (host-tested).
// Finds the cold descriptor magic followed by version 1 (4-byte aligned).
bool has_descriptor(const uint8_t* data, uint32_t size);
// UNINSTALL: the stock 1.2.1 os.ldr (the dev-menu restore image,
// private/xy-forever/recovery/stock-1.2.1/os.ldr), identified only by
// its exact size and SHA-256; the image itself is never embedded. It is
// written exactly as dev-menu Track 5 writes it (88a1f24a: 88a06a7e(buf,
// size, 0)). The real 1.2.1 SPI bootloader is not touched either way.
static const uint32_t stock_os_bytes = 2373336u;
XYF_SHARED_CONST uint8_t stock_os_sha256[32] = {0x60, 0x35, 0x8a, 0xfd, 0xaa, 0x9b, 0x58, 0xed, 0x40, 0x41, 0x16,
                                                0x02, 0xf6, 0xd5, 0xd4, 0xe1, 0xe3, 0xe0, 0x25, 0x53, 0xff, 0x2d,
                                                0xa7, 0xe2, 0x50, 0x38, 0xe7, 0x1d, 0xd0, 0x02, 0xb5, 0x2f};
// The official 1.2.1 content set: the SHA-256 of its content.sha256 (the list form of docs/storage/packages.md:
// the 839 files of /yaffs2/content/, dlc/ and user/ aside) and of its op1_factory.json, and its firmware.version
// bytes. Facts about teenage engineering's files, never the files: a library entry's content set is written on the
// device only when its live content hashes to exactly this list (usb_menu_adopt.cpp, the content set's mode).
XYF_SHARED_CONST uint8_t official_list_sha256[32] = {0x93, 0xcc, 0xa0, 0x70, 0x27, 0xe1, 0xf6, 0x19, 0xfb, 0x00, 0xed,
                                                     0x96, 0x47, 0x5f, 0xd6, 0x2b, 0x5e, 0xc0, 0x90, 0x36, 0x63, 0xe4,
                                                     0xae, 0x2c, 0x1b, 0x8c, 0x4a, 0x7e, 0x6c, 0xb5, 0x48, 0xff};
XYF_SHARED_CONST uint8_t official_catalog_sha256[32] = {
    0x36, 0xd1, 0x44, 0x44, 0xdc, 0xc1, 0x2c, 0xac, 0x8f, 0x33, 0x78, 0x4c, 0x4d, 0x0e, 0x96, 0x07,
    0x9c, 0xfa, 0x0b, 0x50, 0x42, 0xac, 0x9e, 0xdf, 0xe3, 0x1d, 0x34, 0xcc, 0x9b, 0x30, 0x3f, 0xf0};
XYF_SHARED_CONST char official_version[] = "1.2.1+0\n";
static const uint32_t official_files_bytes = 125790852; // those 839 files' sizes, summed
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
// boot.install's progress: 88a06a7e is one blocking call with no progress of its own, but it logs each
// 128-sector write as "write sectors: FIRST-LAST" (mmc_tools[117]). The LAST sector of such a line, else 0.
uint32_t writer_sectors(const char* line);
// The line it logs after its own read-back, before the header that makes the new image the active one.
bool writer_commits(const char* line);
// Its line before it reads the body back.
bool writer_reads_back(const char* line);
// A byte it read back differs. Always before the other partition is erased (88a0719e, 88a07178; 88a070fc).
bool writer_mismatch(const char* line);
}}
#include "menu/usb_menu_service.hpp" // the service's calls (device and simulator)
#endif
