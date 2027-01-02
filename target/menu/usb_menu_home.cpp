// XY Forever USB service (usb_menu.hpp): The home loop and its request dispatch.
#include "menu/usb_menu_home.hpp"
#include "menu/usb_menu_recovery.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_stage2.hpp"
#include "menu/usb_menu_menu_log.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_pack_members.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_settings.hpp"
#include "menu/usb_menu_reports.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_uninstall.hpp"
#include "menu/usb_menu_entry.hpp"
#include "menu/usb_menu_composite.hpp"
#include "boot/hand_over.hpp"
#include "ui/ble_blocked.hpp"
namespace xy_forever { namespace usb_menu {
#if defined(XYF_MTP_USB)
// The MTP mark turns hollow and solid like the USB mark (usb_pulse.hpp, the same rule) while a transfer runs, by what
// the responder moved (bytes and steps); solid while the session only idles.
xyf::usb_pulse::Pulse mtp_pulse XYF_BOOT_ZERO = {};
bool mtp_hollow() {
    const ms::Session& m = mslot();
    return xyf::usb_pulse::step(mtp_pulse, mtp_busy() || mtp_traffic(), m.bytes_in + m.bytes_out + m.steps, now());
}
// The MTP mark: a transfer runs or a command came within mtp_seen_ms (an open session alone does not light it).
bool mtp_seen() { return composite_on && (mtp_busy() || (last_commands && now() - mtp_ms < mtp_seen_ms)); }
// the menu loop around MTP traffic (mtp_traffic): its pause after a pass is mtp_pause_us, not 5 ms (a host's
// next command waited for it: about 4 ms of each small file's 15). loop_from: nonzero when home_pump's pass ended
// while MTP traffic was active.
const U32 mtp_pause_us = 500;
uint64_t loop_from XYF_DATA = 0;
#endif
// Serial requests one after another (a transfer, a screenshot) were each answered one menu-loop pass later: the pass's
// 5 ms pause was the whole of a request's ~5.2 ms on the device (2026-11-24, N = 500: hello 5.16 ms, a 1 KiB file.read
// 5.75 ms). While transfer requests come (serial_traffic: a file transfer's or screen.read, one within
// serial_recent_ms) the pause is serial_pause_us, as mtp_pause_us around MTP traffic. Every pass still runs its turns.
const U32 serial_recent_ms = 300, serial_pause_us = 500;
bool transfer_type(U32 type) {
    return type == P::t_read_file || type == P::t_read_stream || type == P::t_hash_file || type == P::t_put_data ||
           type == P::t_write_begin || type == P::t_write_data || type == P::t_write_end;
}
bool serial_traffic() { return serial_ms && now() - (serial_ms & ~1u) <= serial_recent_ms; }
bool host_requested() { return host_framed && now() - host_frame_ms < host_activity_ms; }
volatile U32 host_used_ms XYF_DATA = 0; // the end of the last request usb_quiet counts, | 1 (0: none)
bool usb_quiet() {
    const U32 t = now();
#if defined(XYF_MTP_USB)
    if (last_commands && t - mtp_ms < host_quiet_ms) return false;
#endif
    if ((host_used_ms && t - (host_used_ms & ~1u) < host_quiet_ms) ||
        (mtp_files_ms && t - (mtp_files_ms & ~1u) < host_quiet_ms))
        return false;
    return !page_busy() && !job_running() && !uploading() && !uninstall_active() && !host_installs && !pack_taking &&
           !writes_due && !window_held() && !content_holds() && !settings_waiting() && !startup_busy() &&
           !xy_forever::mods_io::converging() && !boot_running() && !trust_prompt();
}
#if defined(XYF_FRAME_LOG)
uint32_t clock_ms() { return now(); }
#endif
uint32_t menu_pause_us() {
#if defined(XYF_MTP_USB)
    if (loop_from) return mtp_pause_us;
#endif
    if (serial_traffic()) return serial_pause_us;
    // while a job works (an import, a build, a content switch, a record, a plan's pack step), no pause: its slices
    // and the frames are the pass (the pause was a fifth of a 20 ms slice's time).
    if (job_running_not_gc()) return 0u;
    if (hash_active) return 0u; // a file.hash's slices too
    if (pack_job_running() || pack_import_active) return 0u; // (the Sound packs page's peek too)
    if (cleanup_works()) return serial_pause_us;
    return idle_pause_us;
}
bool host_greeted() { return home_greeted != 0; }
bool host_seen() { return host_framed && now() - host_frame_ms < host_seen_ms; }
// A host's write: a package transaction (its listing, hashing and renames too), a streamed file with its read-back, a
// build being staged or installed.
xyf::usb_pulse::Pulse host_pulse XYF_BOOT_ZERO = {};
// The storage requests a host's own requests made (home_receive: all of a host's writes run there), never the
// device's own (the home page's content scan): those must not turn a stuck upload's mark.
volatile U32 host_answers XYF_DATA = 0;
volatile U32 answers_from XYF_DATA = 0;
volatile U32 host_serving XYF_DATA = 0;
U32 host_answered() {
    if (host_serving) {
        const U32 answers = file_client::answered();
        host_answers = host_answers + (answers - answers_from);
        answers_from = answers;
    }
    return host_answers;
}
bool host_hollow() {
    const bool work = package_active || stream_ending || uploading() || host_installs;
    return xyf::usb_pulse::step(host_pulse, work, host_answered() + result.put_received + install_moves, now());
}
volatile U32 boot_claimed XYF_DATA = 0;
void boot_claim(bool on) { boot_claimed = on ? 1u : 0u; }
bool boot_running() {
    if (xy_forever::mods_io::booting()) return true;
    return boot_claimed != 0;
}
// (usb_menu.hpp boot_claim): a serial request refused while a boot runs (answered booting); the busy rule's
// (protocol/v1.json while_busy: answers, the request answered whatever the OP-XY is busy with).
bool boot_refuses(U32 type, bool answers) {
    if (!boot_running()) return false;
    if (type == t_mtp_tunnel) return false; // MTP, as on its own interface: the responder answers Device_Busy
    trust_check();
    if (confirm_on() && trust_state != trust_allowed) return true; // no question over the progress screen
    return !answers;
}
bool files_moving() {
#if defined(XYF_MTP_USB)
    if (mtp_traffic()) return true;
#endif
    return serial_traffic() || package_active || stream_ending || uploading();
}
uint32_t host_marks() {
    uint32_t marks = host_seen() ? 1u : 0u;
#if defined(XYF_MTP_USB)
    if (mtp_seen()) marks |= mtp_hollow() ? 10u : 2u; // bit 3: the MTP mark hollow
#endif
    return host_hollow() ? marks | 4u : marks;
}
static const char usb_stuck[] = "USB is stuck: reconnect the cable.";
const char* host_activity() {
    if (const char* message = uninstall_message()) return message;
    const bool changing = host_change && now() - host_change_ms < host_activity_ms;
    if (must_repeat() && !host_installs &&
        !(changing && (host_change == line_install || host_change == line_uninstall)))
        return again_text(); // (while a host repeats it: that)
    if (result.reply_out_ms) return usb_stuck; // never silent
    if (install_line && !host_seen()) install_line = 0; // for good: a later request does not bring it back
    if (install_line) return host_line(line_install);
    if (job_state == job_busy && job_usb)
        return host_line(job_kind == 1 ? line_content :
                         job_kind == 2 ? line_save :
                         job_kind == 3 ? line_files :
                                         line_work);
    return changing ? host_line(host_change) : nullptr;
}
bool host_alarm(const char* activity) { return activity && (activity == again_text() || activity == usb_stuck); }
const char* version_label() { return "v" XYF_VERSION; }
// A separate text until the hash settles: the pointer changes when it does, and the About page redraws.
const char* image_label() {
    return result.image_state == image_known || result.image_state == image_unknown ? image_text : "image ...";
}

// the flag the "OS started" marker names: only a known site's address is ever read (B's SDRAM, a plain load).
static U32 greet_state(U32 flag) {
    for (const GreetSite& site : greet_sites)
        if (site.flag == flag) return byte(flag) == 1u ? greet_set : greet_unset;
    return greet_refused;
}

// The flag's address in an "OS started" marker; 0: device.reboot wrote it, a computer asked for the startup firmware.
static U32 os_flag XYF_DATA = 0;
// b, at the start of the file boot: a valid marker (our REBOOT, a dry-run return, or a reset
// while home) makes this boot go home; at most max_crash_restarts such resets in a row.
const char* home_why() {
    const Result& r = result;
    const U32 reason = r.boot_marker;
    if (!reason) return 0;
    if (reason == marker_os)
        return r.greet == greet_set   ? "the OS restarted after a host's greet (xyf menu)" :
               !os_flag               ? "no menu: a computer asked for the firmware" :
               r.greet == greet_unset ? "no menu: the OS restarted without a host's greet (as a power-on)" :
                                        "no menu: the OS restarted; its greet flag unreadable (as a power-on)";
    if ((reason & 0xffu) == marker_active)
        return r.crash_restarts >= max_crash_restarts ? "no menu: the menu restarted too often in a row" :
                                                        "the menu restarted while it ran (reboot marker)";
    // "a restart into the menu (reboot marker 0x401)": the value as STATUS boot_marker shows it.
    static char text[48] XYF_BOOT_ZERO = {};
    U32 n = 0;
    for (const char* s = "a restart into the menu (reboot marker 0x"; *s; ++s) text[n++] = *s;
    bool digits = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const U32 d = (reason >> shift) & 0xfu;
        if (!d && !digits && shift) continue;
        digits = true;
        text[n++] = char(d < 10 ? '0' + d : 'a' + d - 10);
    }
    text[n++] = ')';
    text[n] = 0;
    return text;
}
static const char* failed_line(bool uninstall) {
    return uninstall ? "Uninstall failed: XY Forever is still installed." :
                       "Install failed: the old version is still installed.";
}
const char* install_note() {
    const U32 failed = install_failed;
    install_failed = 0;
    return failed ? failed_line(failed == 2) : nullptr;
}
const char* start_note(bool& passes) {
    static bool told XYF_DATA = false;
    const U32 marker = (result.boot_marker & 0xffu) == marker_reboot ? result.boot_marker : 0u;
    passes = (marker & marker_installed) != 0;
    if (told || !(marker & (marker_installed | marker_failed))) return nullptr;
    told = true;
    return passes ? "XY Forever installed." : failed_line((marker & marker_uninstall) != 0);
}
bool home_begin() {
    Result& r = result;
    r.version = 8;
    r.role = 1;
    r.start_cycles = cycles_div1024();
    start_ms = xyf::clock::ms();
    r.power_status = word(power_status_address);
    r.boot_reason = half(0x88a35938u);
    r.present = presence() == 3 ? 3u : 0u;
    if (!r.present) return false;
    const U32 reason = word(reboot_marker + 8);
    r.boot_marker = reason;
    r.crash_restarts = (reason & 0xffu) == marker_active ? word(reboot_marker + 12) + 1 : 0;
    if (reason == marker_os) {
        r.greet = greet_state(word(reboot_marker + 12));
        os_flag = word(reboot_marker + 12);
        if (!os_flag) key_ui::host_starts();
    }
    marker_clear();
    // the OS started and restarted; a host's greet before its reboot asks for the menu, anything else boots as
    // after a power-on.
    if (reason == marker_os && r.greet != greet_set) {
        r.present = 0;
        return false;
    }
    // No reset loop: at most max_crash_restarts in a row.
    if (r.crash_restarts >= max_crash_restarts) {
        r.present = 0;
        return false;
    }
    home = 1;
    held = 1;
    r.present |= 1u << 4;
    return true;
}

// b, right before the menu loop (home, PLAY or a failed default): USB on.
void home_start() {
    menu_start_usb();
    if (home) marker_write(marker_active | marker_menu | flags(), result.crash_restarts);
}

uint32_t greet_flag(const uint8_t* image, uint32_t bytes) {
    for (const GreetSite& site : greet_sites) {
        uint8_t code[sizeof site.bytes], flag = 0xff;
        if (xyf_core::peek(image, bytes, site.code, code, sizeof code) != xyf_core::Error::ok ||
            xyf_core::peek(image, bytes, site.flag, &flag, 1) != xyf_core::Error::ok || flag != 0)
            continue;
        U32 same = 0;
        while (same != sizeof code && code[same] == site.bytes[same]) ++same;
        if (same == sizeof code) return site.flag;
    }
    return 0;
}

void home_os_start(bool dev, const uint8_t* image, uint32_t bytes) {
    if (dev) marker_write(marker_reboot | marker_menu, 0);
    else if (const U32 flag = greet_flag(image, bytes)) marker_write(marker_os, flag);
    else marker_clear();
}

// REBOOT from home: a resets on the reboot item, b 100 ms later; target OS = no marker,
// or for a computer's request (asked) one that says so, anything else = home again (held carried). Only once a has answered: alone, b would wait for a's bootloader for ever
// (docs/SAFETY.md). An a that is still busy (its first mount, a file) is waited for, until the link counts as lost (boot.hpp
// start_ms, lost_ms). Back here: not restarted, the link is lost, and home says so.
static void restart(U32 target, bool asked) {
    if (must_repeat()) return say(again_text());
    say("Restarting...");
    bool answered = false;
    while (!answered && menu_link::usb_link_up()) {
        answered = menu_link::usb_command(storage_server::reboot_item);
        if (!answered) menu_link::tick();
    }
    const U32 t = now();
    while (answered && now() - t < 100u) {}
    const U32 failed = !install_failed ? 0u : marker_failed | (install_failed == 2 ? marker_uninstall : 0u);
    const U32 carry = flags() | (installed ? marker_installed : failed);
    if (!answered || !b_link_closed(true)) // (say would leave a second one out)
        return menu_log_event("Not restarted: internal link lost.", power_cycle_text());
    menu_release();
    if (target == reboot_os && asked) marker_write(marker_os, 0);
    else if (target == reboot_os) marker_clear();
    else marker_write(marker_reboot | marker_menu | carry, 0);
    reset_self();
}
void home_reboot(U32 target) { restart(target, false); }

#if defined(XYF_MTP_USB)
// one home_pump pass: its end marked while MTP traffic is active (menu_pause_us).
struct LoopMark {
    LoopMark() { loop_from = 0; }
    ~LoopMark() { loop_from = mtp_traffic() ? xyf::clock::cycles() | 1u : 0u; }
};
#endif
// Every pass of the menu loop: 0 = stay home, 1 = leave home and boot the default, 2 + i = leave
// home and boot catalog entry i once (library.boot).
static U32 home_receive();
// The start after a hand-over, once: what a restart would have set up is there. Else that restart, which is no hand-over.
static void new_start() {
    namespace ho = hand_over;
    static U32 step XYF_DATA = 0; // 0 nothing looked at, 1 USB may start, 2 storage answered too
    if (step == 2) return;
    const U32 storage = xyf_boot::storage_start.phase; // 2 mounted, 3 A's mount failed, 4 no link: no restart helps
    const U32 reason = !menu_usb                ? ho::r_usb :
                       !step && !ho::timer_ok() ? ho::r_timer :
                       storage == 3             ? ho::r_storage :
                                                  ho::fine;
    step = reason || storage == 2 || storage == 4 ? 2 : 1;
    if (!reason) return;
    installed = (result.boot_marker & marker_installed) != 0; // its line comes after the restart
    ho::refuse(reason);
    home_reboot(reboot_menu);
    if (reason == ho::r_timer) menu_usb = 0; // refused, home stays: no USB start that waits for that timer
}
uint32_t home_pump() {
#if defined(XYF_MTP_USB)
    const LoopMark loop; // the pause after this pass
#endif
    XYF_LAP(lap_keys);
    image_step(); // the image's hash, a slice per pass
    XYF_LAP(lap_image);
    if (hand_over::arrived()) new_start();
    if (!menu_usb) return 0;
#if defined(XYF_MTP_USB)
    // the settings first (USB mode, the trust question: settings.json through A, which serves within a pass or two); a
    // slow storage start (a full scan) or no answer: the defaults after usb_settings_ms. USB starts the same either way.
    if (usb_deferred && !settings_load() && now() - usb_deferred_ms < usb_settings_ms) return 0;
    if (usb_deferred) {
        usb_deferred = 0;
        usb_begin();
        return 0;
    } // the flag, then the boot's only start
#endif
#if defined(XYF_SIM)
    if (xyf_sim::ble_uncertain()) return home_receive(); // no storage jobs until a cold power cycle
#endif
    if (!pack_import_active && !uninstall_active()) stage2_turn();
    XYF_LAP(lap_stage2);
    if (!menu_log_saving()) { // else the jobs wait: A refuses a link while the log's file is open
        pack_import_pump();
        XYF_LAP(lap_pack_import);
        pack_job_pump(); // a boot plan's pack step
        XYF_LAP(lap_pack_job);
        recovery_turn();
        report_turn();
        package_turn();
        XYF_LAP(lap_turns);
        job_pump(); // a slice of the running job
        XYF_LAP(lap_job);
        if (uninstall_turn()) home_reboot(uninstall_restart);
        XYF_LAP(lap_uninstall);
    }
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    bluetooth_turn(); // the stock updater's Bluetooth file, once
#endif
    boot_sweep_turn(); // leftover tmp/ folders, a step per pass
    XYF_LAP(lap_sweep);
    stream_turn(); // a streamed write left without data
    read_stream_turn(); // a read stream left without requests
    hash_turn(); // a file.hash's reads, a slice per pass
    list_turn(); // a listing left without its next page
    XYF_LAP(lap_streams);
    settle_turn(); // a window close still out
    XYF_LAP(lap_settle);
    menu_log_turn(); // jobs' lines; the log's file read or written once quiet
    XYF_LAP(lap_menu_log);
    if (writes_due && !job_running() XYF_AND_NOT_MTP_BUSY && now() - writes_ms > storage_server::window_settle_ms)
        settle_writes();
    XYF_LAP(lap_close);
#if defined(XYF_MTP_USB)
    composite_turn(); // the driver's pass
#endif
    mtp_pump(); // responder steps for a slice (one file request each)
#if defined(XYF_MTP_USB)
    mtp_burst(); // speed: more passes of both while MTP traffic is active
#endif
    XYF_LAP(lap_mtp);
    trust_turn(); // the question's answer (the keys came this pass)
    XYF_LAP(lap_trust);
    return home_receive();
}
// A pass takes up to rx_chunks_per_pass steps (rx_step_bytes each) of what the receive ring already holds (it never waits for
// more): a 4 KiB request (pipe=) whole, and the requests a tool sent ahead of their replies, each answered in this pass.
const U32 rx_chunks_per_pass = 4, rx_step_bytes = 0x1000;
// a serial burst. While transfer requests come (serial_traffic) the pass goes on taking them past
// rx_chunks_per_pass, as mtp_burst around MTP traffic: on our composite the driver's pass between reads (mu::pump),
// since the serial OUT urbs held while the 8 KiB receive ring was full go back to the host only there, so a pass took
// at most two 4 KiB write pieces and four read requests, and waited a whole pass for the next. The burst ends after
// serial_quiet_ms without a byte, or after serial_burst_ms. Moving screens also get turns inside a burst. Not on
// the stock serial fallback (pipe=1: one request at a time).
const U32 serial_burst_ms = 40, serial_quiet_ms = 3;
bool serial_burst_on() { return pipe_depth() > 1 && serial_traffic(); } // the composite's (or the simulator's) serial
static U32 home_receive_chunk();
// Legacy uninstall can continue a check already in progress.
static bool busy_for(U32 type, U32 gate, const uint8_t* payload, U32 length) {
    if (type == P::t_uninstall_start && uninstall_check_yield(payload, length)) return false;
    return busy_refuses(gate, P::saved_later(type, payload, length));
}
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
// What the host sent while the Bluetooth page worked is read only afterwards, late for the host too. Until the input has
// been quiet, or for a second under a host that never pauses, only what answers while busy is carried out. No key either,
// but the release of one that was pressed before: the press that started the work ends as any other.
static const U32 ble_late_ms = 100, ble_late_most_ms = 1000;
static U32 key_down XYF_DATA = ~0u; // the host's last press that was carried out, until its release
static bool key_ends(U32 type, const uint8_t* payload, U32 length) {
    return type == P::t_key && length == 8 && !P::get32(payload + 4) && P::get32(payload) == key_down;
}
static volatile U32 ble_ran_ms XYF_DATA = 0; // now() | 1 at the work's end; 0: nothing late is left
void bluetooth_ran() { ble_ran_ms = now() | 1u; }
static void ble_late_end() {
    if (!ble_ran_ms) return;
    const U32 t = now(), since = t - ble_ran_ms;
    if (cdc_available() || parser.have || since < ble_late_ms) return;
    if (t - rx_quiet_from >= ble_late_ms || since >= ble_late_most_ms) ble_ran_ms = 0;
}
#endif
static U32 home_receive() {
    answers_from = file_client::answered();
    host_serving = 1;
    U32 leave = 0;
    for (U32 k = 0; k != rx_chunks_per_pass && !leave; ++k) {
        leave = home_receive_chunk();
        if (!cdc_available()) break;
    }
    for (U32 start = now(), moved = start; !leave && serial_burst_on() && now() - start < serial_burst_ms;) {
        key_ui::burst_frame(); // a burst can outlast two display ticks
#if defined(XYF_MTP_USB)
        if (composite_on) mu::pump(); // held OUT urbs back to the host as the ring has room
#endif
        if (cdc_available()) {
            leave = home_receive_chunk();
            moved = now();
        } else if (now() - moved >= serial_quiet_ms) break;
    }
    stream_settle(); // never left out past the serial requests
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
    ble_late_end();
#endif
    host_answered();
    host_serving = 0;
    return leave;
}
// INSTALL or UNINSTALL; a good INSTALL's line is held (host_activity).
void host_install(uint8_t seq, const uint8_t* payload, U32 length, bool uninstall) {
    install_line = !uninstall;
    install(seq, payload, length, uninstall);
    install_line = installed = !uninstall && result.install_status == P::s_ok;
    if (result.install_status != P::s_ok) {
        host_change = 0; // nothing installs any more
        if (!must_repeat()) install_failed = uninstall ? 2 : 1;
    }
    host_frame_ms = now(); // the host waited for the reply: its silence starts here
}
// ---- The request table: each protocol type, the gate it runs after (home_receive_chunk) and its handler ----------
// Set by a request that leaves the menu (library.boot, menu.continue): home_receive's return.
static U32 home_leave XYF_DATA = 0;
static void key(uint8_t seq, const uint8_t* payload, U32 length) {
    const bool ok = length == 8 && P::get32(payload) < 64u && P::get32(payload + 4) <= 1u;
    if (ok) {
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
        key_down = P::get32(payload + 4) ? P::get32(payload) : ~0u;
#endif
        key_ui::inject_key(P::get32(payload), P::get32(payload + 4));
    }
    status_only(P::t_key, seq, ok ? P::s_ok : P::s_bad_request);
}
static void boot_once(uint8_t seq, const uint8_t* payload, U32 length) { // boot a named entry once; the default stays
    const U32 chosen = library_boot(seq, payload, length);
    if (chosen) {
        menu_log_leave("leave: boot once (library.boot):", xyf_boot::catalog()->items[chosen - 1].id);
        dry_run = 0;
        carried_flags = flags();
        held = 0;
        home_leave = 1 + chosen;
    }
}
static void menu_continue(uint8_t seq, const uint8_t* payload,
                          U32 length) { // payload u32: 0 boot the default, 1 dry run
    if (const U32 again = must_repeat()) {
        status_only(P::t_continue, seq, again);
        return;
    }
    const U32 mode = length == 4 ? P::get32(payload) : 0;
    bool ok = length == 0 || (length == 4 && mode <= 1);
    if (ok && !menu_link::usb_link_up()) ok = false; // no boot over a lost link (menu stays)
    if (ok) settle_writes(false); // A's window closed before the boot
    U32 code = ok ? P::s_ok : P::s_link;
    if (ok && mode == 0) // the saved plan first, as m4 (menu.converge mode 1); key_ui boots
        code = xy_forever::mods_io::converge_request(1, 0, false), key_ui::host_starts();
    else if (ok) {
        settings_flush();
        menu_log_restart("restart: dry run (menu.continue)");
        ok = menu_link::usb_command(storage_server::dry_run_item);
        code = ok ? P::s_ok : P::s_link;
        if (ok) {
            dry_run = mode;
            carried_flags = flags();
            held = 0;
            home_leave = 1;
        }
    }
    status_only(P::t_continue, seq, code);
}
static void hold(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 on = length == 4 ? P::get32(payload) : 2;
    if (on <= 1) {
        held = on;
        home = on;
        if (home) marker_write(marker_active | marker_menu | flags(), result.crash_restarts);
    }
    status_only(P::t_hold, seq, on <= 1 ? P::s_ok : P::s_bad_request);
}
static void reboot(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 target = length == 4 ? P::get32(payload) : reboot_menu;
    if (target > reboot_menu) status_only(P::t_reboot, seq, P::s_bad_request);
    else if (const U32 again = must_repeat()) status_only(P::t_reboot, seq, again);
    else {
        status_only(P::t_reboot, seq, P::s_ok);
        settings_flush();
        if (target == reboot_os) menu_log_leave("restart: device.reboot", "to the startup firmware");
        else menu_log_restart("restart: device.reboot", "to the menu");
        settle_writes(false);
        const U32 t = now();
        // CHECK leaves USB running. Count it towards the 50 ms for the reply to get out, even if it refuses.
        const bool hand = target != reboot_os && installed && xyf_boot::hand_over_ready();
        while (now() - t < 50u) {}
        if (hand) home_leave = leave_hand_over;
        else restart(target, true);
    }
}
static void install_request(uint8_t seq, const uint8_t* payload, U32 length) {
    host_install(seq, payload, length, false);
}
static void uninstall_request(uint8_t seq, const uint8_t* payload, U32 length) {
    host_install(seq, payload, length, true);
}
static void status_request(uint8_t seq, const uint8_t*, U32) { status(seq); }
static void put_end_request(uint8_t seq, const uint8_t*, U32) { put_end(seq); }
static void write_end_request(uint8_t seq, const uint8_t*, U32) { write_end(seq); }
static void delete_file(uint8_t seq, const uint8_t* payload, U32 length) {
    file_change(P::t_delete_file, seq, payload, length);
}
static void remove_dir(uint8_t seq, const uint8_t* payload, U32 length) {
    file_change(P::t_remove_dir, seq, payload, length);
}
static void make_dir(uint8_t seq, const uint8_t* payload, U32 length) {
    file_change(P::t_make_dir, seq, payload, length);
}
struct Command {
    uint8_t type;
    void (*run)(uint8_t seq, const uint8_t* payload, U32 length);
};
static const Command commands[] = {
#if defined(XYF_CRASH_TRIGGER)
    {t_crash, crash_command}, // a fault on purpose (test build only)
#endif
#if defined(XYF_HAND_OVER_FAULTS)
    {t_hand_over_fault, hand_over_fault}, // (test build only)
#endif
    {P::t_uninstall_start, uninstall_command},
    {P::t_recovery, recovery_command},
    {P::t_restore_status, restore_command},
    {t_mtp_tunnel, mtp_tunnel}, // the test transport
    {P::t_package_session, package_session},
    {P::t_package_list, package_list},
    {P::t_state_get, state_get},
    {P::t_storage_space, storage_space},
    {P::t_battery_get, battery_get},
    {P::t_menu_tutorial, menu_tutorial},
    {P::t_job_status, job_status},
    {P::t_job_cancel, job_cancel},
    {P::t_config_get, config_get},
    {P::t_config_set, config_set},
    {P::t_startup, startup},
    {P::t_settings_get, settings_get},
    {P::t_settings_set, settings_put},
    {P::t_menu_converge, menu_converge},
    {P::t_status, status_request},
    {P::t_read_file, read_file},
    {P::t_screen, screen},
    {P::t_peek, peek},
    {P::t_put_begin, put_begin},
    {P::t_put_data, put_data},
    {P::t_put_end, put_end_request},
    {P::t_install, install_request},
    {P::t_uninstall, uninstall_request},
    {P::t_file_write, file_write},
    {P::t_list_dir, list_dir},
    {P::t_delete_file, delete_file},
    {P::t_remove_dir, remove_dir},
    {P::t_make_dir, make_dir},
    {P::t_rename_file, file_rename},
    {P::t_copy_file, file_copy},
    {P::t_write_begin, write_begin},
    {P::t_write_data, write_data},
    {P::t_write_end, write_end_request},
    {P::t_hash_file, hash_file},
    {P::t_read_stream, read_stream},
    {P::t_tfw_check, tfw_check},
    {P::t_tfw_plan, tfw_plan},
    {P::t_menu_log, menu_log_read},
    {P::t_key, key},
    {P::t_library_boot, boot_once},
    {P::t_continue, menu_continue},
    {P::t_hold, hold},
    {P::t_reboot, reboot},
};
// A test build's own types, outside the busy rule: each checks for itself (MTP's responder answers Device_Busy, as on
// its own interface).
static bool test_type(U32 type) {
#if defined(XYF_CRASH_TRIGGER)
    if (type == t_crash) return true;
#endif
    return type == t_mtp_tunnel;
}
static const Command* command(uint8_t type) {
    for (const Command& c : commands)
        if (c.type == type) return &c;
    return nullptr;
}
#if defined(XYF_BLE_GATED)
// While blocked only a restart into this menu is safe. write_staged refuses both install and uninstall.
static bool ble_refuses(U32 type, const uint8_t* payload, U32 length) {
#if defined(XYF_SIM)
    if (xyf_sim::ble_uncertain()) return type != P::t_status && type != P::t_screen && type != P::t_battery_get;
#endif
    if (!xyf::ble_sender::no_start()) return false;
    if (type == P::t_reboot) return length == 4 && P::get32(payload) == reboot_os;
    return type == P::t_continue || type == P::t_library_boot || type == P::t_menu_converge ||
           type == P::t_uninstall_start; // (t_uninstall: write_staged)
}
#endif
static U32 home_receive_chunk() {
    Result& r = result;
    const U32 avail = cdc_available();
    if (!avail && (!parser.have || P::room(parser))) { // (none: what a damaged frame left is looked at first)
        // A partial frame followed by idle_reset_ms of silence (nothing left in the receive
        // ring) is dropped, so it cannot swallow the start of the next request.
        if (parser.have && now() - rx_quiet_from > P::idle_reset_ms) {
            parser.dropped += parser.have;
            parser.have = 0;
            r.dropped = parser.dropped;
        }
        return 0;
    }
    ++r.rx_events;
    // Straight from the receive ring into the frame, as many bytes as it still lacks.
    for (U32 left = avail < rx_step_bytes ? avail : rx_step_bytes;;) {
        const U32 room = P::room(parser), most = room < left ? room : left;
        const U32 got = most ? cdc_read(parser.buffer + parser.have, most) : 0;
        if (room && !got) break;
        left -= got;
        r.rx_bytes += got;
        const bool whole = P::filled(parser, got);
        XYF_LAP(lap_receive);
        if (!whole) continue;
        const uint8_t type = P::frame_type(parser), seq = P::frame_seq(parser);
        const uint8_t* payload = P::frame_payload(parser);
        const U32 length = P::frame_length(parser);
        const U32 gate = request_gate(type, payload, length);
        ++r.frames;
        r.last_type = type;
        if (type !=
            P::t_menu_tutorial) { // (it asks nothing of A, ten times a second, also in the middle of a transfer)
            if (type != P::t_write_data) stream_settle(); // a streamed write's piece left out on A, collected first
            if (type != P::t_read_stream) read_stream_forget(); // a read stream's file closed before anything else
            if (type != P::t_list_dir) list_end(); // a listing's folder too
        }
        // The battery's reading and the tutorial's state are no activity: no USB mark, the screen saver stays.
        if (type != P::t_battery_get && type != P::t_menu_tutorial) {
            host_framed = 1;
            host_frame_ms = now(); // the USB mark
        }
        if (transfer_type(type) || type == P::t_screen) serial_ms = host_frame_ms | 1u; // the short pause
        bool off = false; // USB mode MTP refuses it
        off = type != P::t_hello && serial_refuses(type);
        if (starts_change(gate)) install_line = 0; // the host goes on to something else
        if (const U32 line = off ? 0u : change_line(gate)) {
            host_change = line;
            host_change_ms = host_frame_ms;
            if (mtp_on) mslot().responder.invalidate(); // speed: MTP's cached object facts (mtp_responder.hpp)
        }
        key_ui::take_clicks(); // they came before this request: it reads them, and the last change counts
        key_ui::host_view(); // drawn before a long request runs
        // The busy rule (protocol/v1.json, rule busy): whatever the OP-XY is busy with (busy_refuses), a request is
        // answered, taken (saved later) or answers busy (booting during a boot) by its while_busy.
        const Command* const c = command(type);
        const bool answers = P::answers_while_busy(type, payload, length) || test_type(type);
        if (type == P::t_hello) {
            if (!home_greeted) {
                home_greeted = 1;
                if (!r.hello_at_ms) r.hello_at_ms = now();
            }
            if (!pack_import_active && !uninstall_active())
                if (!s2_tried) stage2_load(); // once per boot, before the reply
            hello(seq);
        } else if (!home_greeted) status_only(type, seq, P::s_state);
#if defined(XYF_BLE_GATED)
        else if (ble_refuses(type, payload, length)) status_only(type, seq, P::s_refused);
#endif
        else if (off) status_only(type, seq, P::s_serial_off); // answered at once, nothing done
        else if (!c && !stage2_loaded()) status_only(type, seq, P::s_unsupported); // busy or not
        else if (boot_refuses(type, answers)) status_only(type, seq, P::s_booting); // a boot runs
        else if (const U32 refused = trust_refuses(type)) status_only(type, seq, refused); // asks, or not allowed
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
        else if (ble_ran_ms && (!answers || type == P::t_key) && !key_ends(type, payload, length))
            status_only(type, seq, P::s_busy);
#endif
        else if (!answers && busy_for(type, gate, payload, length)) status_only(type, seq, P::s_busy);
        else if (c) {
            if (serial_change(gate) && gate != P::t_config_set && gate != t_prepare)
                recovery_checked = recovery_os = recovery_content = 0;
            if (serial_change(gate)) package_closed = 0; // a change after the window takes its save back
            c->run(seq, payload, length);
        } else if (stage2_command(type, seq, payload, length)) {
        } // stage 2's types (stage2.info)
        else
            status_only(type, seq, P::s_unsupported);
        if (type != P::t_battery_get && type != P::t_menu_tutorial && type != P::t_config_get &&
            type != P::t_settings_get)
            host_used_ms = now() | 1u; // (usb_quiet)
        const U32 leave = home_leave;
        home_leave = 0;
        if (package_file) {
            package_ms = now();
            package_file = 0;
        }
        XYF_LAP_COMMAND(type);
        P::next(parser);
        if (leave) {
            r.exit = exit_continue;
            return leave;
        }
    }
    r.bad_crc = parser.bad_crc;
    r.dropped = parser.dropped;
    rx_quiet_from = now(); // after any command: its run time is not silence
    return 0;
}
void menu_release() {
    if (!menu_usb) return;
    menu_usb = 0;
#if defined(XYF_MTP_USB)
    if (usb_deferred) {
        usb_deferred = 0;
        return;
    } // USB never started this boot: nothing to stop
    if (composite_on) { // our driver leaves (stop(0), unregister, frees)
        composite_on = 0;
        mu::leave();
    } // then stop(1) as every boot (teardown skipped: flag 0)
#endif
    usb_stop();
    set_cdc_callback(result.stock_callback);
}

void hand_over_marker() { marker_write(marker_reboot | marker_menu | flags() | marker_installed, 0); }
bool hand_over_closed() { return b_link_closed(false); }

void reset_self() {
    key_ui::crash_disarm(); // the stock exception vector, before the reset
    stock<0x11a03518u, void>(U32(*XYF_PTR(volatile uint16_t*, 0x88a35938u)), 0u); // stock "6. reset"
    for (;;) {}
}
}}
namespace usb_service {
void pack_import_usb_turn() { xy_forever::usb_menu::home_receive(); }
}
