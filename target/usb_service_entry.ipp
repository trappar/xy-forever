// Part of usb_service.cpp, included there at this point: not compiled alone.
#if defined(XYF_CONTENT_SWITCH)
const char* menu_uninstall() {
    const U32 code = uninstall_begin();
    return code == P::s_ok   ? "Checking the OS to restore..." :
           code == P::s_busy ? "Busy: try again." :
                               "Uninstall can't start: check storage.";
}
// #417: the page's check: 0 not started this visit, else what the page says (1 while its job, id, runs)
U32 check_state __attribute__((section(".data"))) = 0, check_id __attribute__((section(".data"))) = 0;
uint32_t uninstall_check(bool shown) {
    U32 &state = check_state, &id = check_id;
    AdoptSlot& a = aslot();
    const bool mine = job_kind == 3 && a.copy == adopt_check && a.id == id;
    if (!shown) {
        if (state == 1 && mine) check_stop();
        return state = 0;
    }
    if (state == 0) {
        if (job_running() || uninstall_active() || closing XYF_OR_MTP_BUSY || uploading() || !a_serving()) return 1;
        if (adopt_begin("uninstall", adopt_check) != P::s_ok) return 1;
        id = a.id;
        return state = 1;
    }
    if (state == 1 && !mine) state = 0; // another job took the slot: checked again once it ends
    else if (state == 1 && job_state != job_busy)
        state = a.error ? 4u : a.from == xa::check_upgrade ? 5u : a.from == xa::check_previous ? 3u : 2u;
    return state ? state : 1u;
}
bool uninstall_key(uint32_t key, bool pressed) {
    if (uninstall_active()) return true;
    if (!uninstall_owned() || uninstall_job.dismissed) return false;
    if (pressed && (key == xyf::menu::key_track1 || key == xyf::menu::key_stop ||
                    xyf::menu::as_play(key) == xyf::menu::key_play)) // #187: m1 back, as PLAY and STOP did
        uninstall_job.dismissed = true;
    return true;
}
const char* uninstall_message() {
    return uninstall_owned() && !uninstall_job.dismissed ? uninstall_job.detail : nullptr;
}
uint32_t uninstall_progress(uint32_t& part, uint32_t& parts, uint32_t& done, uint32_t& total, uint32_t& unit) {
    const auto& u = uninstall_job;
    if (!uninstall_active()) return 0;
    const bool bytes = u.step == un_read || u.step == un_root_read || u.step == un_copy || u.step == un_back ||
                       u.step == un_hash_stage || u.step == un_flash;
    done = bytes && u.step != un_flash ? u.at : 0; // (the boot partition's write: one call, its bytes known after it)
    total = bytes && (u.stock || u.step != un_read) ? u.bytes : 0; // #417: a previous image's size: known once read
    unit = bytes ? 2u : 0u;
    if (u.step == un_switching) { // the content restored: its files
        const ContentSlot& c = cslot();
        done = c.job.done;
        total = c.job.total;
        unit = 1;
    } else if (u.step == un_tidying) { // the official content checked: its bytes
        JobView v;
        adopt_view(v);
        done = v.done;
        total = v.total;
        unit = 2;
    } else if (u.step == un_count || u.step == un_remove) { // XY Forever's files: listed, then removed
        done = u.step == un_remove ? u.removed : 0;
        total = u.step == un_remove ? u.walk.files : 0;
        unit = 1;
    }
    part = 0;
    parts = 1;
    switch (u.step) {
    case un_root:
    case un_tmp:
    case un_source:
    case un_read: return 1;
    case un_restore:
    case un_switching: parts = 2; return 2;
    case un_tidy:
    case un_tidying:
    case un_workspace:
    case un_workspacing: part = 1, parts = 2; return 2;
    case un_root_check:
    case un_root_read: parts = 3; return 3;
    case un_make:
    case un_copy: part = 1, parts = 3; return 3;
    case un_back: part = 2, parts = 3; return 3;
    case un_publish: part = parts = 3; return 3;
    case un_close:
    case un_hash_stage: parts = 2; return 4;
    case un_flash: part = 1, parts = 2; return 4;
    case un_count:
    case un_remove: return 5;
    default: part = 1; return 5; // the close, the restart
    }
}
uint32_t workspace_swap(const char* target) { return workspace_begin(target, false); }
bool workspace_needs_swap(const char* id) { return ws_needs_swap(id); }
#endif
uint32_t presence() {
    // 1: the stock bootloader started USB (MSC). It does so only on its "wait
    // for battery" path (88a1dbae: 88a1c8fc -> 88a35044(0x40)), i.e. powered on
    // from the USB-powered off state (Tests 017 run 2 / 021 vs 017 run 1 / 023).
    // 2: not started, but the PSoC power status says USB power (stock 88a1c8fc:
    // [0x88a1cdb4] == 0x16): fast power cycle or software reset (Test 038:
    // REBOOT and a quick off/on both skipped the service).
    if (byte(0x88a35934u) == 1 && (word(0x88a3593cu) & 0x40u)) return 1;
    // 3: our own REBOOT left the marker (usb_service.hpp). The PSoC power status
    // is not used: it read 0x10 with and without USB.
    if (word(reboot_marker) == reboot_magic && word(reboot_marker + 4) == ~reboot_magic) return 3;
    return 0;
}

#if defined(XYF_USB_SET_DEFAULT)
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
            uint8_t* text = reinterpret_cast<uint8_t*>(state_write::a_scan);
            for (U32 k = 0; k != 2; ++k) {
                services::U32 length = 0;
                if (library::detail::read_text(storage, k ? state_write::slot_b_path : state_write::slot_a_path, text,
                                               store::max_text, length))
                    state::consider(choice, k ? state::source_b : state::source_a, reinterpret_cast<char*>(text),
                                    length);
            }
            state_write::Plan& plan = *reinterpret_cast<state_write::Plan*>(state_write::a_plan);
            if (!state_write::plan_default_id(choice, entry->id, plan)) status = state_write::status_plan;
            else {
                seq = plan.seq;
                const cold_storage::Result w =
                    storage.write_state_slot(plan.path, reinterpret_cast<const uint8_t*>(plan.text), plan.length,
                                             reinterpret_cast<uint8_t*>(state_write::a_readback), step);
                written = U32(w);
                status = w == cold_storage::Result::ok ? state_write::status_ok : state_write::status_storage;
            }
        }
    }
    result.a_state_write = status | (written & 0xffu) << 8 | (step & 0xffu) << 16 | (seq & 0xffu) << 24;
}
#endif

bool dry_run_requested() { return dry_run != 0; }
void a_dry_run() { dry_run = 1; }
void dry_run_finish(const void* block, uint32_t bytes) {
    if (result.role == 1) {
        // The session already ended; a link not shown closed halts b (never the OS).
        if (!b_link_closed(false)) {
            say("Internal link lost.", "Turn the OP-XY off and on.");
            for (;;) {}
        }
        menu_release();                                // USB off (already off after the boot's release)
        const U32 n = bytes < dry_run_max_bytes ? bytes : dry_run_max_bytes;
        const uint8_t* from = static_cast<const uint8_t*>(block);
        for (U32 i = 0; i != n; ++i) byte(dry_run_area + 8 + i) = from[i];
        word(dry_run_area + 4) = n;
        word(dry_run_area) = dry_run_magic;
        lines(dry_run_area, 8 + n, false);
        marker_write(marker_reboot | carried_flags, 0);
    }
    reset_self();
}

// Test 058: the XY Forever menu keeps USB (key_ui opens the menu without PLAY).
bool menu_requested() { return menu_usb == 1u || menu_usb == 2u; }   // 3: USB kept, no menu asked
#if defined(XYF_SERVICE_ON_MARKER_ONLY)
// Test 060: PLAY at power-on: the menu starts USB itself so the host can attach.
volatile U32 usb_off __attribute__((section(".data"))) = 0;   // 097: why the menu has no USB (0 = none)
#if defined(XYF_MTP_USB)
volatile U32 usb_deferred __attribute__((section(".data"))) = 0;   // menu_usb 2, USB not started yet
volatile U32 usb_deferred_ms __attribute__((section(".data"))) = 0;   // #21: since when (USB mode read first)
const U32 usb_settings_ms = 3000;
#endif
void menu_start_usb() {
    if (menu_usb == 3u) {
        menu_usb = 1;
        return;
    }      // Test 062: USB kept from the service
    if (menu_usb) return;
    usb_off = identity() ? 1u : file_client::identity() ? 2u : 0u;
    if (usb_off) return;
    P::reset(parser, rx);
    result.stock_callback = cdc_callback();
#if defined(XYF_MTP_USB)
    usb_deferred = 1;
    usb_deferred_ms = now();         // home_pump reads USB mode and the flag, then starts USB
#else
    set_cdc_callback(0);
    usb_start();
#endif
    menu_usb = 2;                                      // 2: started by the menu (1: kept from the service)
}
const char* usb_notice() {
    return usb_off == 1u ? "USB off: stock USB code changed (1)." :
           usb_off == 2u ? "USB off: stock storage code changed (2)." :
                           0;
}
#endif
// Test 062: file-boot progress on the service screen (only after a HELLO this boot).
void progress(const char* a, const char* b) { say(a, b); }
// ---- Test 065: one link session; the menu is home and answers every USB command ----
void rpc_reset(uint32_t item) {                      // a left RPC mode (a transfer item was sent)
    read_enabled = 0;
    file_client::rpc_left();                           // #281: the next file request asks A back first
    file_client::log_note(file_client::log_transfer, item);   // #195 diagnostic: B's log
}
void stack_watch(uint32_t painted_begin) { stack_paint_begin = painted_begin; }
bool home_active() { return home != 0; }
bool home_usb() { return menu_usb != 0; }
// The menu's USB mark and activity line (usb_service.hpp).
volatile U32 host_framed __attribute__((section(".data"))) = 0;          // a valid frame arrived this boot
volatile U32 host_frame_ms __attribute__((section(".data"))) = 0;        // now() at the last one
// now() | 1 at the last file transfer request or screen.read (serial_traffic); 0: none this boot.
volatile U32 serial_ms __attribute__((section(".data"))) = 0;
volatile U32 host_change __attribute__((section(".data"))) = 0;          // the last changing request's line
volatile U32 host_change_ms __attribute__((section(".data"))) = 0;
// A host's INSTALL runs, or ended well: its line stays until the restart (the host's next request), another change or the
// host's silence (host_seen). A failed one clears it.
volatile U32 install_line __attribute__((section(".data"))) = 0;
volatile U32 installed __attribute__((section(".data"))) = 0; // this boot's last INSTALL ended well (home_reboot)
enum HostLine : U32 {
    line_none = 0,
    line_install,
    line_uninstall,
    line_default,
    line_build,
    line_content,
    line_save,
    line_work,
    line_files
};
const char* host_line(U32 line) {
    return line == line_install   ? "USB: installing XY Forever" :
           line == line_uninstall ? "USB: uninstalling XY Forever" :
           line == line_default   ? "USB: setting the default" :
           line == line_build     ? "USB: building Open-XY" :
           line == line_content   ? "USB: changing content" :
           line == line_save      ? "USB: saving changes" :
           line == line_work      ? "USB: working" :
           line == line_files     ? "USB: checking files" :
                                    nullptr;
}
// The requests that change something, and their line. #413: a file the host stages or writes has none (the USB mark
// says a host works; its line and bar cost the transfer's pace, and say nothing the mark does not).
// What the request gates (busy, the USB line) see: a prepared pick as the storage change it is (t_prepare).
U32 request_gate(uint8_t type, const uint8_t* payload, U32 length) {
    return type == P::t_boots_next && length >= 8 && P::get32(payload + 4) ? t_prepare : type;
}
U32 change_line(U32 type) {
    if (type == P::t_install) return line_install;
    if (type == P::t_uninstall) return line_uninstall;
    if (type == t_prepare) return line_default;
    if (type == P::t_mods_apply) return line_build;
    if (type == P::t_config_set) return line_save;
    return line_none;
}
bool starts_change(U32 type) {
    return change_line(type) || type == P::t_put_begin || type == P::t_write_begin || type == P::t_package_session;
}

#if defined(XYF_SIM)
uint32_t idle_gc_state() {
#if defined(XYF_USB_FILE_WRITE)
    return blob_collecting ?
               1u | (slot().garbage.fd >= 0 || slot().garbage.dir ? 2u : 0u) | (slot().garbage.refs.count << 16) :
               0u;
#else
    return 0;
#endif
}
#endif
