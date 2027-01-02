// XY Forever USB service (usb_menu.hpp): The public entry points; Ask before USB control; diag.crash (test build only).
#include "menu/usb_menu_entry.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_content.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_settings.hpp"
#include "menu/usb_menu_uninstall.hpp"
#include "menu/usb_menu_install.hpp"
#include "boot/hand_over.hpp"
#include "ui/ble_blocked.hpp"
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
#include "menu/usb_menu_pack_import.hpp"
#include "ui/battery.hpp"
#include "platform/decimal.hpp"
#include "ui/ble_sender.hpp"
#include "link/ble_journal.hpp"
#endif
namespace xy_forever { namespace usb_menu {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
namespace {
// Nothing else works with files or a job, and the import scratch is ours until this page's work ends.
const char* bluetooth_busy() {
    if (menu_busy() || settings_waiting() || startup_busy() || pack_import_busy() || writes_due)
        return "Busy: try again.";
    pack_scan_end();
    return pack_import_free() ? "Bluetooth files unavailable" : nullptr;
}
bool bluetooth_close_window(bool wrote) {
    if (mounted == file_client::mounted_stale && !a_serving()) return false;
    const auto r = file_client::unmount();
    mounted = r.outcome ? file_client::mounted_stale : 0;
    return !r.outcome && r.value == (wrote ? 3 : 1);
}
}
#if defined(XYF_SIM)
#include "menu/usb_menu_bluetooth.ipp"
#endif
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
#include "menu/usb_menu_bluetooth_sender.ipp"
#endif
#endif
uint32_t must_repeat() {
    return boot_whole ? 0u : uninstall_last ? U32(P::s_uninstall_again) : U32(P::s_install_again);
}
const char* again_text(bool titled) {
    if (titled) return uninstall_last ? "Do not turn off, uninstall again." : "Do not turn off, install again.";
    return uninstall_last ? "Uninstall failed: do not turn off, uninstall again." :
                            "Install failed: do not turn off, install again.";
}
const char* power_cycle_text() {
    return boot_whole ? "Turn the OP-XY off and on." : "To recover, hold COM at power-on.";
}
U32 check_id XYF_DATA = 0;
const char* menu_uninstall() {
    const U32 code = check_id ? uninstall_begin(false, check_id) : U32(P::s_refused);
#if defined(XYF_BLE_GATED)
    if (code == P::s_refused && xyf::ble_sender::no_start()) return xyf::ble_sender::no_start();
#if defined(XYF_SIM)
    if (xyf_sim::ble_sender())
#endif
        if (code == P::s_refused && xyf::ble_sender::chip().now != xyf_core::ble::App::v101)
            return xyf::ble_sender::chip().answered ? "Install Bluetooth 1.0.1 first." : xyf::ble_sender::power_cycle;
#endif
    if (code == P::s_ok) {
        uninstall_job.page = true;
        check_id = uninstall_job.id;
    }
    return code == P::s_ok   ? "Checking the files to restore..." :
           code == P::s_busy ? "Busy: try again." :
                               "Open this page again to check again.";
}
uint32_t uninstall_check(bool shown) {
    if (!shown) {
        if (check_id) uninstall_check_close(check_id);
        return check_id = 0;
    }
    if (check_id) {
        if (check_id == uninstall_job.id && uninstall_active()) return 1;
        const U32 state = uninstall_choice(check_id);
        return state ? state : 7u; // a web check replaced it: reopen to check again
    }
    if (job_running() || uninstall_active() || closing XYF_OR_MTP_BUSY || uploading() || !a_serving()) return 1;
    const U32 code = uninstall_begin(true, 0, true);
    if (code == P::s_ok) check_id = uninstall_job.id;
    return code == P::s_ok || code == P::s_busy ? 1u : 7u;
}
const char* uninstall_check_note() {
    return check_id && uninstall_reoffered(check_id) ? "Damaged files found, nothing changed." : nullptr;
}
const char* uninstall_check_end(const char*& next) {
    const auto& u = uninstall_job;
    if (!u.preview || u.id != check_id || u.step != un_failed) return nullptr;
    next = u.said_next;
    return u.said_end;
}
bool uninstall_end(const char*& title, const char*& end, const char*& next) {
    const auto& u = uninstall_job;
    if (u.preview || u.step != un_failed) return false;
    title = u.said_title;
    end = u.said_end;
    next = u.said_next;
    return true;
}
bool uninstall_key(uint32_t key, bool pressed) {
    if (uninstall_job.preview) return false;
    if (uninstall_active()) return true;
    if (!uninstall_owned() || uninstall_job.dismissed) return false;
    if (pressed && (key == xyf::menu::key_track1 || key == xyf::menu::key_stop ||
                    xyf::menu::as_play(key) == xyf::menu::key_play)) // m1 back, as PLAY and STOP did
        uninstall_job.dismissed = true;
    return true;
}
const char* uninstall_message() {
    return !uninstall_job.preview && uninstall_owned() && !uninstall_job.dismissed ? uninstall_job.detail : nullptr;
}
uint32_t uninstall_progress(uint32_t& done, uint32_t& total, uint32_t& unit) {
    return uninstall_job.preview || !uninstall_active() ? 0u : uninstall_at(done, total, unit);
}
uint32_t workspace_swap(const char* target) { return workspace_begin(target, false); }
bool workspace_needs_swap(const char* id) { return ws_needs_swap(id); }
uint32_t presence() {
    // 1: the stock bootloader started USB (MSC). It does so only on its "wait
    // for battery" path (88a1dbae: 88a1c8fc -> 88a35044(0x40)), i.e. powered on
    // from the USB-powered off state.
    // 2: not started, but the PSoC power status says USB power (stock 88a1c8fc:
    // [0x88a1cdb4] == 0x16): fast power cycle or software reset
    // (REBOOT and a quick off/on both skipped the service).
    if (byte(0x88a35934u) == 1 && (word(0x88a3593cu) & 0x40u)) return 1;
    // 3: our own REBOOT left the marker (usb_menu.hpp). The PSoC power status
    // is not used: it read 0x10 with and without USB.
    if (word(reboot_marker) == reboot_magic && word(reboot_marker + 4) == ~reboot_magic) return 3;
    return 0;
}

void a_set_default(cold_storage::Stock121ReadOnlySession& storage, const xyf::library::Library& library,
                   uint32_t hash) {
    using namespace xyf;
    U32 status = state_write::status_not_mounted, seq = 0, written = 0;
    services::U32 step = 0;
    if (storage_server::ensure_mounted(storage) && storage.direct_ready() && !storage_server::held_files()) {
        const library::Entry* entry = nullptr;
        bool ambiguous = false;
        for (U32 i = 0; i != library.count; ++i) {
            const library::Entry& candidate = library.entries[i];
            if (state_write::id_hash(candidate.id) != hash) continue;
            if (entry) {
                ambiguous = true;
                break;
            }
            entry = &candidate;
        }
        if (!entry || ambiguous) status = state_write::status_hash;
        else if (!entry->usable) status = state_write::status_unusable;
        else {
            state::Choice choice;
            for (U32 i = 0; i != sizeof(choice); ++i) reinterpret_cast<char*>(&choice)[i] = 0;
            uint8_t* text = XYF_PTR(uint8_t*, state_write::a_scan);
            for (U32 k = 0; k != 2; ++k) {
                services::U32 length = 0;
                if (library::detail::read_text(storage, k ? state_write::slot_b_path : state_write::slot_a_path, text,
                                               store::max_text, length))
                    state::consider(choice, k ? state::source_b : state::source_a, reinterpret_cast<char*>(text),
                                    length);
            }
            state_write::Plan& plan = *XYF_PTR(state_write::Plan*, state_write::a_plan);
            if (!state_write::plan_default_id(choice, entry->id, plan)) status = state_write::status_plan;
            else {
                seq = plan.seq;
                const cold_storage::Result w =
                    storage.write_state_slot(plan.path, reinterpret_cast<const uint8_t*>(plan.text), plan.length,
                                             XYF_PTR(uint8_t*, state_write::a_readback), step);
                written = U32(w);
                status = w == cold_storage::Result::ok ? state_write::status_ok : state_write::status_storage;
            }
        }
    }
    result.a_state_write = status | (written & 0xffu) << 8 | (step & 0xffu) << 16 | (seq & 0xffu) << 24;
}

bool dry_run_requested() { return dry_run != 0; }
void a_dry_run() { dry_run = 1; }
void dry_run_finish(const void* block, uint32_t bytes) {
    if (result.role == 1) {
        // The session already ended; a link not shown closed halts b (never the OS).
        if (!b_link_closed(false)) {
            say("Internal link lost.", "Turn the OP-XY off and on.");
            for (;;) {}
        }
        menu_release(); // USB off (already off after the boot's release)
        const U32 n = bytes < dry_run_max_bytes ? bytes : dry_run_max_bytes;
        const uint8_t* from = static_cast<const uint8_t*>(block);
        for (U32 i = 0; i != n; ++i) byte(dry_run_area + 8 + i) = from[i];
        word(dry_run_area + 4) = n;
        word(dry_run_area) = dry_run_magic;
        cache_lines(dry_run_area, 8 + n, false);
        marker_write(marker_reboot | carried_flags, 0);
    }
    reset_self();
}

// the XY Forever menu keeps USB (key_ui opens the menu without PLAY).
bool menu_requested() { return menu_usb == 1u || menu_usb == 2u; } // 3: USB kept, no menu asked
// PLAY at power-on: the menu starts USB itself so the host can attach.
volatile U32 usb_off XYF_DATA = 0; // 097: why the menu has no USB (0 = none)
#if defined(XYF_MTP_USB)
volatile U32 usb_deferred XYF_DATA = 0; // menu_usb 2, USB not started yet
volatile U32 usb_deferred_ms XYF_DATA = 0;
#endif
void menu_start_usb() {
    if (menu_usb == 3u) {
        menu_usb = 1;
        return;
    } // USB kept from the service
    if (menu_usb) return;
    usb_off = identity() ? 1u : file_client::identity() ? 2u : 0u;
    if (usb_off) {
        menu_log_event("usb: off: stock code differs:", usb_off == 1u ? "USB" : "storage");
        return;
    }
    P::reset(parser, rx);
    result.stock_callback = cdc_callback();
#if defined(XYF_MTP_USB)
    usb_deferred = 1;
    usb_deferred_ms = now(); // home_pump starts USB in its first pass
#else
    set_cdc_callback(0);
    usb_start();
#endif
    menu_usb = 2; // 2: started by the menu (1: kept from the service)
}
const char* usb_notice() {
    return usb_off ? "USB is off: this bootloader version isn't supported." : 0; // (which code: the menu log)
}
// file-boot progress, to the log.
void progress(const char* a, const char* b) { say(a, b); }
// ---- one link session; the menu is home and answers every USB command ----
void rpc_reset(uint32_t item) { // a left RPC mode (a transfer item was sent)
    read_enabled = 0;
    file_client::rpc_left(); // the next file request asks A back first
}
void stack_watch(uint32_t painted_begin) { stack_paint_begin = painted_begin; }
bool home_active() { return home != 0; }
bool home_usb() { return menu_usb != 0; }
// The menu's USB mark and activity line (usb_menu.hpp).
volatile U32 host_framed XYF_DATA = 0; // a valid frame arrived this boot
volatile U32 host_frame_ms XYF_DATA = 0; // now() at the last one
// now() | 1 at the last file transfer request or screen.read (serial_traffic); 0: none this boot.
volatile U32 serial_ms XYF_DATA = 0;
volatile U32 host_change XYF_DATA = 0; // the last changing request's line
volatile U32 host_change_ms XYF_DATA = 0;
// A host's INSTALL runs, or ended well: its line stays until the restart (the host's next request), another change or the
// host's silence (host_seen). A failed one clears it.
volatile U32 install_line XYF_DATA = 0;
volatile U32 installed XYF_DATA = 0;
const char* host_line(U32 line) {
    return line == line_install   ? "USB: installing XY Forever" :
           line == line_uninstall ? "USB: uninstalling XY Forever" :
           line == line_default   ? "USB: setting the startup firmware" :
           line == line_content   ? "USB: changing content" :
           line == line_save      ? "USB: saving changes" :
           line == line_work      ? "USB: working" :
           line == line_files     ? "USB: checking files" :
                                    nullptr;
}
// The requests that change something, and their line. A file the host stages or writes has none (the USB mark
// says a host works; its line and bar cost the transfer's pace, and say nothing the mark does not).
// What the request gates (busy, the USB line) see: a prepared pick as the storage change it is (t_prepare).
U32 request_gate(uint8_t type, const uint8_t* payload, U32 length) {
    return type == P::t_startup && length >= 8 && P::get32(payload + 4) ? t_prepare : type;
}
U32 change_line(U32 type) {
    if (type == P::t_install) return line_install;
    if (type == P::t_uninstall) return line_uninstall;
    if (type == t_prepare) return line_default;
    if (type == P::t_config_set) return line_save;
    return line_none;
}
bool starts_change(U32 type) {
    return change_line(type) || type == P::t_put_begin || type == P::t_write_begin || type == P::t_package_session;
}

#if defined(XYF_CRASH_TRIGGER)
void crash_command(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 kind = length == 1 ? payload[0] : 0;
    U32 code = P::s_ok;
    if (kind < 1 || kind == 2 || kind > 4) code = P::s_unsupported;
    else if (writes_due || closing || mounted == file_client::mounted_stale || job_running() XYF_OR_MTP_BUSY ||
             uploading())
        code = P::s_busy;
    else if (!key_ui::crash_armed_now()) code = P::s_state;
    status_only(t_crash, seq, code);
    if (code != P::s_ok) return;
    const U32 t = now();
    while (now() - t < 50u) {}
    key_ui::crash_fault(kind);
}
#endif
#if defined(XYF_HAND_OVER_FAULTS)
void hand_over_fault(uint8_t seq, const uint8_t* payload, U32 length) {
    namespace ho = xy_forever::hand_over;
    const U32 which = length == 1 ? payload[0] : U32(ho::faults);
    U32 code = which < ho::faults ? P::s_ok : P::s_unsupported;
    if (code == P::s_ok && !menu_link::usb_command(ho::item_fault + which)) code = P::s_link;
    if (code == P::s_ok) ho::record().fault = which; // each side looks for its own
    status_only(t_hand_over_fault, seq, code);
}
#endif

U32 trust_state XYF_DATA = trust_none;
U32 trust_bus XYF_DATA = 0; // usb_connection() when trust_state was set
// The USB bus resets so far: on the composite (every USB mode), our driver's count (mtp_usb.cpp on_event 4);
// the simulator models it (control "unplug"). The stock serial service (the composite's fallback) tells us none:
// there an answer lasts until the device restarts.
U32 usb_connection() {
#if defined(XYF_MTP_USB)
    if (composite_on) return xyf::mtp_usb::stats().resets_bus;
#endif
#if defined(XYF_SIM) // the simulator (host/sim/stock.cpp, log)
    return ::xyf_sim::usb_bus_resets();
#else
    return 0;
#endif
}
uint32_t usb_resets() { return usb_connection(); }
// The setting as settings.json holds it; in the simulator Off unless it runs with --ask (tests answer no question).
uint32_t confirm_on() {
    settings_load();
#if defined(XYF_SIM)
    if (!::xyf_sim::ask()) return 0;
#endif
    return stored_confirm;
}
// whether the setting is known: settings.json read (in the simulator without --ask: Off, known at once).
bool confirm_known() {
#if defined(XYF_SIM)
    if (!::xyf_sim::ask()) return true;
#endif
    return settings_load();
}
bool trust_prompt() { return trust_state == trust_asking; }
// hello trust=: none (not asked on this connection), asking, allowed, refused.
const char* trust_word() {
    static const char* const words[] = {"none", "asking", "allowed", "refused"};
    return words[trust_state & 3u];
}
// A new connection (a bus reset since the answer): asked again. Each pass and before each request.
void trust_check() {
    const U32 bus = usb_connection();
    if (bus == trust_bus) return;
    trust_bus = bus;
    if (trust_state == trust_none) return;
#if defined(XYF_SIM)
    ::xyf_sim::log("trust: a new connection: %s ends", trust_word());
#endif
    trust_state = trust_none;
    trust_first = 0;
    xs::gate_clear(confirm_gate);
}
// A request but hello: the status that refuses it (not_ready, waiting, declined), or 0 to answer it. Until
// settings.json is read (a slow storage start or a repair; on the device USB starts after usb_settings_ms without it)
// every request is not_ready: the rule is unknown, so neither asked nor answered.
U32 trust_refuses(U32 type) {
    if (type == t_mtp_tunnel) return 0; // MTP, as on its own interface
    if (!confirm_known()) return P::s_not_ready;
    trust_check();
    if (trust_first && trust_state != trust_allowed && trust_state != trust_refused) { // the first start
        const bool asking = trust_state == trust_asking;
        trust_state = trust_allowed;
        xs::gate_clear(confirm_gate);
#if defined(XYF_SIM)
        ::xyf_sim::log("trust: the first start: allowed");
#endif
        if (asking) key_ui::host_view(); // the page again
        (void)asking;
    }
    if (!confirm_on() || trust_state == trust_allowed) return 0;
    if (trust_state == trust_refused) return P::s_declined;
    if (trust_state == trust_none) {
        trust_state = trust_asking;
        xs::gate_open(confirm_gate);
#if defined(XYF_SIM)
        ::xyf_sim::log("trust: asks");
#endif
        key_ui::host_view(); // its picture at once
    }
    return P::s_waiting;
}
// Each pass: the question's answer (the keys came this pass).
void trust_turn() {
    trust_check();
    if (trust_state != trust_asking || (confirm_gate.state != xs::yes && confirm_gate.state != xs::no)) return;
    trust_state = confirm_gate.state == xs::yes ? trust_allowed : trust_refused;
    xs::gate_clear(confirm_gate);
#if defined(XYF_SIM)
    ::xyf_sim::log("trust: answer %s", trust_word());
#endif
    key_ui::host_view(); // the page again, at once
}
// USB mode MTP (serial_off): every request but hello is refused (serial_off), the MTP tunnel aside (diag.mtp: MTP,
// as on its own interface). Checked per request, so a pick applies to the next one.
bool serial_refuses(U32 type) {
    if (type == t_mtp_tunnel) return false;
    return serial_off();
}
}}
