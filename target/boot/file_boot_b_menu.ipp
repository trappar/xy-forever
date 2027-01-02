// Part of file_boot.cpp: B's menu boot (the checks and catalog requests, stage 2's load, role1_menu_boot),
// included in place (in file_boot's anonymous namespace).
// b: menu-on-failure state and helpers.
volatile U32 b_failed XYF_DATA = 0;   // a check failed: the menu waits (no idle timeout)
volatile U32 b_power_on XYF_DATA = 0;   // Menu at power-on "always" opened it
volatile U32 b_onboard XYF_DATA = 0;    // A found the first start's setup due
volatile U32 b_doubt XYF_DATA = 0;      // A's doubt at power-on: converge first
volatile U32 b_doubt_taken XYF_DATA = 0;
char b_notice[96] XYF_BOOT_ZERO = {0};
U32 b_note_reason XYF_DATA = 0, b_note_startup XYF_DATA = 0; // b_note's, for b_note_write
const xyf_boot::CheckStatus& b_status() { return *XYF_PTR(const xyf_boot::CheckStatus*, xyf_boot::b_status_buffer); }

const char* reason_text(U32 reason) {
    return reason == reason_no_library     ? "it's not in the library" :
           reason == reason_open           ? "its file is missing" :
           reason == reason_size           ? "its file has a wrong size" :
           reason == reason_read           ? "its file can't be read" :
           reason == reason_mismatch       ? "its file is damaged" :
           reason == reason_policy         ? "the OP-XY can't run it" :
           reason == reason_unmount        ? "storage error" :
           reason == reason_storage        ? "storage error" :
           reason == reason_content        ? "its content isn't installed" :
           reason == reason_content_repair ? "its content needs repair" :
                                             "";
}
void b_append(U32& n, const char* s) {
    while (*s && n + 1 < sizeof(b_notice)) b_notice[n++] = *s++;
    b_notice[n] = 0;
}
// "OP-XY 1.2.5 can't start: its file is missing": the firmware by the name the menu shows once the
// catalog is read (status() writes it again each pass), its id until then.
void b_note_write() {
    U32 n = 0;
    const char* id = b_status().magic == xyf_boot::check_magic && b_status().id[0] ? b_status().id :
                     b_note_startup                                                ? "The startup firmware" :
                                                                                     "The firmware";
    char safe[80];
    U32 k = 0;
    for (; k != 31 && id[k]; ++k) safe[k] = id[k];
    safe[k] = 0;
    const xyf::catalog::Catalog* c = b_catalog_ok ? &b_catalog() : 0;
    for (U32 i = 0; c && i != c->count; ++i) {
        const char* e = c->items[i].id;
        U32 j = 0;
        while (j != 31 && safe[j] && e[j] == safe[j]) ++j;
        if (!safe[j] && !e[j]) {
            xyf::menu::firmware_name(safe, sizeof(safe), c->items[i]);
            break;
        }
    }
    b_append(n, safe);
    b_append(n, " can't start");
    const char* why = reason_text(b_note_reason);
    if (*why) b_append(n, ": ");
    b_append(n, why);
}
void b_note(bool is_default, U32 reason) {
    b_note_startup = is_default;
    b_note_reason = reason;
    b_note_write();
}

// CHECK item: a answers a CheckStatus blob. Returns its reason (reason_storage and
// b_lost on a link failure, reason_read for a malformed answer).
U32 b_check(Stock121PeerSession& session, U32 item) {
    const U32 check_start = now();
    result.timing.valid = 0;                         // a failed new CHECK must not show old timings
    Byte* status = XYF_PTR(Byte*, xyf_boot::b_status_buffer);
    for (U32 i = 0; i != sizeof(xyf_boot::CheckStatus); ++i) status[i] = 0;
    if (!b_send(session, item) ||
        session.transfer(status, xyf_boot::b_status_capacity, true) != SessionResult::waiting) {
        b_lost = 1;
        return reason_storage;
    }
    const key_ui::Where where(xyf::where::check_blob);
    const U32 start = now();
    while (!session.blob_done() && now() - start < xyf_boot::check_ms && b_step(session)) {
        where.wait();
        if (key_ui::checking_shows()) key_ui::checking_wait(now() - check_start); // the storage check's screen goes on
    }
    if (!session.blob_done()) {
        b_lost = 1;
        return reason_storage;
    }
    if (session.image_size() < sizeof(xyf_boot::CheckStatus) || b_status().magic != xyf_boot::check_magic)
        return reason_read;
    if (b_status().timing.magic == xyf_boot::timing_magic && b_status().timing.version == 1)
        result.timing = b_status().timing;
    result.timing.b_check_ms = now() - check_start;
    result.timing.valid |= xyf_boot::timing_check;
    return b_status().reason;
}

// b: decode the catalog blob that arrived.
bool b_take_catalog(Stock121PeerSession& session) {
    Result& r = result;
    r.menu.catalog_bytes = session.image_size();
#if defined(XYF_BLE_PROBE) || defined(XYF_SIM)
    const U32 size = xyf::ble_cache::take(XYF_PTR(const Byte*, xyf_boot::catalog_buffer), session.image_size());
    r.menu.catalog_bytes = size;
    b_catalog_ok = xyf::catalog::decode(XYF_PTR(const Byte*, xyf_boot::catalog_buffer), size, b_catalog());
#else
    b_catalog_ok =
        xyf::catalog::decode(XYF_PTR(const Byte*, xyf_boot::catalog_buffer), session.image_size(), b_catalog());
#endif
    r.menu.catalog_ok = b_catalog_ok;
    r.menu.catalog_entries = b_catalog_ok ? b_catalog().count : 0;
    r.menu.catalog_ms = now();
    return b_catalog_ok != 0;
}
bool b_fetch_catalog(Stock121PeerSession& session) {
    Result& r = result;
    if (!b_send(session, xyf_boot::item_catalog) ||
        session.transfer(XYF_PTR(Byte*, xyf_boot::catalog_buffer), xyf_boot::catalog_capacity, true) !=
            SessionResult::waiting) {
        b_lost = 1;
        return false;
    }
    const key_ui::Where where(xyf::where::catalog_blob);
    const U32 start = now();
    while (!session.blob_done() && now() - start < xyf_boot::blob_ms && b_step(session)) where.wait();
    if (!session.blob_done()) {
        b_lost = 1;
        return false;
    }
    return b_take_catalog(session);
}
// the catalog request without blocking the menu while A mounts (tick): asked, A answers after
// its first mount; then the blob in one loop (a retry's mount inside it), start_ms in all. The storage word tells B whether A's mount worked.
void b_fetch_begin(Stock121PeerSession& session) {
    xyf_boot::StorageStart& st = xyf_boot::storage_start;
    if (!b_settle(session)) return;
    usb_menu::rpc_reset(xyf_boot::item_catalog);
    b_fetch_echoes = session.echoes();
    if (session.ask(peer_services::command_value(xyf_boot::item_catalog, ++b_sequence)) != SessionResult::waiting) {
        b_lost = 1;
        st.phase = 4;
        return;
    }
    ++result.menu.commands;
    ++st.asks;
    b_fetching = 1;
    b_fetch_at = b_last_send = now();
    if (st.phase != 3) st.phase = 1;
}
// One step of it; true when it ended (b_catalog_ok, storage_start tell how).
bool b_fetch_step(Stock121PeerSession& session) {
    xyf_boot::StorageStart& st = xyf_boot::storage_start;
    const bool alive = b_step(session);
    const U32 t = now(), waited = t - b_fetch_at;
    st.waited_ms = waited;
    if (waited > st.longest_ms) st.longest_ms = waited;
    if (alive && b_fetching == 1 && !session.busy()) {
        if (session.echoes() != b_fetch_echoes + 1 ||
            session.transfer(XYF_PTR(Byte*, xyf_boot::catalog_buffer), xyf_boot::catalog_capacity, true) !=
                SessionResult::waiting)
            b_lost = 1;
        else {
            // The blob in one bounded loop, as b_fetch_catalog (sim: polls spread over the menu loop
            // could end it with a protocol error). A retry's mount runs inside it (A answered first).
            b_fetching = 2;
            const key_ui::Where where(xyf::where::catalog_blob);
            while (!session.blob_done() && now() - b_fetch_at <= xyf_boot::start_ms && b_step(session)) where.wait();
        }
    }
    if (alive && !b_lost && b_fetching == 2 && session.blob_done()) {
        b_fetching = 0;
        st.waited_ms = 0;
        b_last_send = t;
        if (!result.storage_ms) result.storage_ms = t;
        if (!st.answered_ms) st.answered_ms = t;
        b_take_catalog(session);
        const U32 word = b_catalog_ok ? xyf::catalog::reserved(XYF_PTR(const Byte*, xyf_boot::catalog_buffer)) : 0u;
        st.a_word = word;
        const bool failed = !b_catalog_ok || xyf_boot::storage_failed(word);
        const U32 repair = xyf_boot::storage_repair(word);
        if (failed && (st.phase != 3 || repair == xyf_boot::repair_failed)) // once, not at every try
            usb_menu::menu_log_event(repair == xyf_boot::repair_pending ?
                                         "storage: repairing it after an unclean shutdown" :
                                     repair == xyf_boot::repair_failed ? "storage: the repair failed" :
                                                                         "storage: can't open it, trying again");
        st.phase = failed ? 3 : 2;
        // a failed repair is final this boot (A mounts no more): B stops asking.
        b_failed_at = failed && repair != xyf_boot::repair_failed ? (t ? t : 1u) : 0u;
        // A repairs now: ask again at once, so nothing else reaches A meanwhile (as at its first mount).
        if (failed && repair == xyf_boot::repair_pending) b_fetch_begin(session);
        return true;
    }
    if (b_lost || waited > xyf_boot::start_ms) {
        b_lost = 1;
        b_fetching = 0;
        st.phase = 4;
        return true;
    }
    return false;
}

// b (role 1). Returns the commit decision; bytes is the received image size.
bool role1_menu_boot(U32& bytes) {
    Result& r = result;
    const U32 frame = 0x8807ce7eu; // stock key status reply
#if defined(XYF_EMMC_PROBE) || defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
    const bool observe = emmc_chord(frame);
#endif
    r.menu.play = byte(frame + 2) == 0x42 && byte(frame + 3) == 0x0a && (byte(frame + 4 + 51 / 8) >> (51 % 8) & 1u);
#if defined(XYF_BLE_PROBE) || defined(XYF_SIM)
    // Only the stock snapshot, before any software menu override or injected key. PLAY + SHIFT.
#if defined(XYF_SIM)
    if (!emmc_mode())
#endif
        if (!ho::arrived() && r.menu.play && (byte(frame + 4 + 55 / 8) & (1u << (55 % 8)))) xyf::ble_uart::arm();
#endif
    const char* why = r.menu.play ? "PLAY held at power-on" : 0; // the boot decision's reason, logged
    if (usb_menu::menu_requested()) { // the host asked for the menu
        r.menu.play = 1;
        why = "the host asked for it";
    }
    if (usb_menu::home_begin()) { // our REBOOT / dry-run return: home; the OS's greet
        r.menu.play = 1;
        why = usb_menu::home_why();
    }
    usb_menu::menu_log_begin(); // this boot's lines start here
    if (why) usb_menu::menu_log_event("boot: the menu:", why);
    else if (const char* marker = usb_menu::home_why()) usb_menu::menu_log_event("boot:", marker);
    if (const char* how = ho::told()) usb_menu::menu_log_event("boot:", how);
    if (ho::arrived()) ho_wait(ho_b_wait_ms);
    if (!r.menu.play) key_ui::start_picture(""); // before the link opens: B waits half a second for A there anyway
    Stock121PeerSession session(r.diagnostic);
    session.stage(role0_idle_ms, handshake_ms);
    SessionResult status = session.begin(services::Phase::cold_after_teardown, XYF_PTR(Byte*, scratch), scratch_bytes,
                                         XYF_PTR(Byte*, staging), staging_bytes, now(),
                                         xyf_boot::role1_menu_cap_ms); // a failed default opens the menu
    r.begin_result = U32(status);
    b_lost = running(status) ? 0 : 1;
    {
        const key_ui::Where where(xyf::where::handshake);
        while (!b_lost && !session.link_ready()) {
            b_step(session);
            where.wait();
        } // bounded by handshake_ms
    }
    if (!b_lost) r.link_ms = now();
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
    if (observe && status_mode()) {
        b_status_once(session);
        session.end();
        return false;
    }
#endif
#if defined(XYF_EMMC_PROBE) || defined(XYF_SIM)
    if (observe) {
        b_emmc(session);
        return false;
    }
#endif
#if defined(XYF_BLE_GATED)
    // Before any startup decision. Only the adapter needs the live file service. The catalog waits
    // for A's first mount with the boot timeout, before B starts sending short-deadline requests.
#if defined(XYF_SIM)
    const bool files = xyf_sim::ble_adapter();
#else
    const bool files = true;
#endif
    if (!b_lost && files) {
        b_session = &session;
        b_last_send = now();
        b_fetch_begin(session);
        while (b_fetching && !b_lost) b_fetch_step(session);
#if defined(XYF_SIM)
        if (!b_lost) xyf_sim::ble_startup();
#else
        if (!b_lost) xyf::ble_sender::startup();
#endif
        b_session = 0;
    }
#if defined(XYF_SIM)
    else if (!b_lost)
        xyf_sim::ble_startup();
#endif
    if (xyf::ble_sender::no_start()) {
        r.menu.play = 1;
        b_failed = 1;
    }
#endif
    // check the default first; if it can't boot, open the menu (like a
    // BIOS) with the reason; every menu choice is checked before it boots, and a
    // failed choice returns to the menu with a message. Only a checked image boots.
    U32 boot_item = 0;
    if (!b_lost && !r.menu.play) {
        usb_menu::progress("Checking storage and the startup firmware...", "");
        const U32 reason = b_check(session, xyf_boot::item_check_default);
        // Menu at power-on (A read settings.json with the check): always opens the menu; PLAY held (the
        // default, and anything else) boots the checked default.
        // A doubts the saved inputs are applied (a fingerprint not matching or missing, the journal, a switch
        // unfinished, no default): the menu converges on the progress screen first, then boots the default.
        const U32 doubt = !b_lost && b_status().magic == xyf_boot::check_magic ? b_status().converge : 0u;
        // also when only the default's content is missing (an entry booted once): the menu, whose first row
        // converges it back; a plain power-on (no Start at menu) converges first.
        // the first start's setup (a fresh install, or a setup a power cut stopped): the menu, which runs it
        // whatever power-on says, and never the OS before it has asked.
        if (doubt & xyf::converge::doubt_onboard) {
            b_onboard = 1;
            r.menu.play = 1;
        } else if ((reason == reason_ok || reason == reason_content) &&
                   b_status().power_on == xyf::settings::power_always) {
            b_power_on = 1;
            r.menu.play = 1;
        } else if (doubt) b_doubt = doubt;
        else if (reason == reason_ok) boot_item = xyf_boot::item_boot_default;
        else if (!b_lost) {
            b_failed = 1;
            b_note(true, reason);
            r.menu.play = 1;
        }
        usb_menu::progress(reason == reason_ok ? "Startup firmware checked." :
                           b_lost              ? "Storage link lost." :
                                                 b_notice,
                           boot_item ? "Booting it..." : "Opening XY Forever...");
        r.menu.refused = reason | b_status().index << 8 | (reason == reason_ok ? 0u : 0x10000u);
        usb_menu::menu_log_event(b_lost     ? "boot: storage link lost" :
                                 b_onboard  ? "boot: the menu: the first start's setup is due" :
                                 b_power_on ? "boot: the menu: Menu at power-on is Always" :
                                 b_doubt & xyf::converge::doubt_catalog ?
                                              "boot: another tool changed op1_factory.json: the menu converges first" :
                                 b_doubt   ? "boot: the saved setup is not applied: the menu converges first" :
                                 boot_item ? "boot: the startup firmware checked: booting it" :
                                             "boot: the menu: the startup firmware cannot boot:",
                                 b_failed ? b_notice : "");
        key_ui::checking_done();
    }
    if (!b_lost && !boot_item) { // home (USB on, marker)
        b_session = &session; // home_start: USB on, the marker written
        usb_menu::home_start();
        b_session = 0;
    }
    while (!b_lost && !boot_item) {
        if (!b_catalog_ok && !b_fetching) b_fetch_begin(session); // the menu opens at once (tick)
        if (b_lost) break;
        b_session = &session;
        b_last_send = now();
        b_choice = 0;
        xy_forever_key_ui(); // XY Forever menu; ticks keepalives
        b_session = 0;
        r.menu.menu_ms = now();
        if (b_lost || !b_choice) break; // link lost, or the menu ended without a choice
#if defined(XYF_BLE_GATED)
        if (xyf::ble_sender::no_start()) continue; // last gate for all menu selections, including host boots
#endif
        if (b_choice == 3) return b_hand_over(session);
        while (b_fetching && !b_lost) b_fetch_step(session); // a choice before A answered: its answer first
        // (and the repair's, when that answer asked again)
        if (b_lost) break;
        r.menu.choice = b_choice;
        r.menu.choice_entry = b_entry;
        const U32 reason =
            b_check(session, b_choice == 2 ? xyf_boot::item_check_entry + b_entry : xyf_boot::item_check_default);
        if (reason == reason_ok)
            boot_item = b_choice == 2 ? xyf_boot::item_boot_entry + b_entry : xyf_boot::item_boot_default;
        else if (!b_lost) {
            b_failed = 1;
            b_note(b_choice != 2, reason);
            usb_menu::menu_log_event("boot: the choice cannot boot:", b_notice); // back to the menu
        }
    }
    usb_menu::menu_release(); // USB off before any boot
    if (!b_lost && boot_item) {
        if (b_send(session, boot_item) &&
            session.transfer(XYF_PTR(Byte*, staging), staging_bytes, false) == SessionResult::waiting) {
            status = SessionResult::waiting;
            r.menu.boot_ms = now();
            key_ui::start_picture(b_status().firmware); // while A unmounts and hashes the image
            xyf_boot::TimingDetail& d = r.detail;
            U32 poll_start = r.menu.boot_ms, admitted_at = 0;
            const key_ui::Where where(xyf::where::boot_image);
            while ((status == SessionResult::waiting || status == SessionResult::choose_image ||
                    status == SessionResult::admit_image) &&
                   now() - r.menu.boot_ms < xyf_boot::boot_transfer_ms) { // own bound
                if (!d.b_metadata_ms && session.image_size()) d.b_metadata_ms = now() - r.menu.boot_ms;
                if (status == SessionResult::admit_image) {
                    r.received_bytes = session.image_size();
                    r.image_crc = session.received_crc(); // checked over the received bytes
                    r.admit_ms = now();
                    d.b_data_ms = poll_start - r.menu.boot_ms;
                    d.b_last_poll_ms = r.admit_ms - poll_start;
                    r.timing.b_receive_ms = r.admit_ms - r.menu.boot_ms;
                    r.timing.valid |= xyf_boot::timing_receive;
                    r.admit_reason = admit(XYF_PTR(Byte*, staging), r.received_bytes);
                    d.b_policy_ms = now() - r.admit_ms;
                    if (r.admit_reason != reason_ok) break; // not admitted: never release
                    const U32 hash_start = now();
                    if (session.admit() != SessionResult::ok) break;
                    admitted_at = now();
                    d.b_admit_hash_ms = admitted_at - hash_start;
                    r.timing.b_admit_ms = admitted_at - r.admit_ms;
                    r.timing.valid |= xyf_boot::timing_b_admit;
                }
                poll_start = now();
                status = session.poll(poll_start);
                ++r.polls;
                where.wait();
            }
            if (admitted_at) d.b_release_ms = now() - admitted_at;
            if (status == SessionResult::ready) key_ui::start_picture_stays();
        } else status = SessionResult::unavailable;
    } else status = SessionResult::unavailable;
    r.poll_result = U32(status);
    if (status != SessionResult::ready) r.end_result = U32(session.end());
    r.declined = session.declined();
    r.menu.blobs = session.blobs();
    bytes = session.image_size();
    return session.committed();
}
