// A owns the file boot session and its staging scratch. Included by file_boot.cpp.
// role0_menu_boot first, then its steps in the order it runs them: the mount and first scan; each poll's work before
// it; B's command (the link mode, the catalog, CHECK, BOOT).
bool a_mount_scan(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage,
                  xyf::library::Library& lib, U32& catalog_bytes);
void a_before_poll(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
                   xyf::library::Library& lib, U32& catalog_bytes);
void a_command(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
               xyf::library::Library& lib, U32& catalog_bytes, U32 command, U32& bytes, U32& crc);

bool role0_menu_boot(U32& bytes, U32& crc) {
    Result& r = result;
    Stock121PeerSession session(r.diagnostic);         // zeroes the diagnostic
    session.stage(product_role0_idle_ms, handshake_ms);
    // Test 065: one link session per boot. The storage server answers b's file requests in
    // this session (RPC mode) on the same storage session the library scan and boot use.
    cold_storage::Stock121ReadOnlySession storage(r.storage);
    storage_server::install(session, storage);
    SessionResult status = session.begin(services::Phase::cold_after_teardown, XYF_PTR(Byte*, scratch), scratch_bytes,
                                         0, 0, now(), xyf_boot::role0_cap_ms);
    r.begin_result = U32(status);
    bool mounted = false;
    xyf::library::Library& lib = *XYF_PTR(xyf::library::Library*, xyf_boot::library_buffer);
    xyf::library::detail::reset(lib);
    U32 catalog_bytes = 0;
    if (running(status)) mounted = a_mount_scan(session, storage, lib, catalog_bytes);
    U32 handled = 0;
    while (running(status)) {
        a_before_poll(session, storage, mounted, lib, catalog_bytes);
        status = session.poll(now());
        ++r.polls;
        if (!r.link_ms && r.diagnostic.link_initialized) r.link_ms = now();
        if (!running(status) || session.commands_seen() == handled) continue;
        handled = session.commands_seen();
        const U32 command = session.last_command();
        r.menu.commands_seen = handled;
        r.menu.last_command = command;
        a_command(session, storage, mounted, lib, catalog_bytes, command, bytes, crc);
    }
#if defined(XYF_A_STAGE)
    storage_server::discard_install_stage(); // session end, including failed/unmounted storage
#endif
    if (mounted) {
        a_close_files(storage);
        r.storage_end = U32(storage.end());
        mounted = false;
    }
    r.poll_result = U32(status);
    if (status != SessionResult::ready) r.end_result = U32(session.end());
    r.declined = session.declined();
    r.menu.blobs = session.blobs();
    return session.committed();
}

// The mount, the library scan and the catalog B fetches first, with their timing. True: mounted.
bool a_mount_scan(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage,
                  xyf::library::Library& lib, U32& catalog_bytes) {
    Result& r = result;
    r.timing.a_mount_start_ms = now();
    const U32 mount_start = now();
    r.storage_begin = U32(storage.begin_fresh(services::Phase::cold_after_teardown));
    r.timing.a_mount_ms = now() - r.timing.a_mount_start_ms;
    r.timing.valid |= xyf_boot::timing_mount;
    const U32 scan_start = now();
    const bool mounted = r.storage_begin == U32(cold_storage::Result::ok);
    // Test 065: the server shares this mount. 191: also when it failed (op 8 answers a failure
    // until a retry mounts; never a second begin_fresh of its own).
    storage_server::adopt();
    a_note_mount(storage, r.storage_begin, now() - mount_start);
    const bool ready = mounted && storage.direct_ready();
    if (ready) {
        const xyf::library::Error error =
            xyf::library::scan_direct(storage, lib, XYF_PTR(Byte*, xyf_boot::scan_buffer), xyf_boot::scan_capacity);
        r.menu.scan_error = U32(error);
        if (error != xyf::library::Error::ok) xyf::library::detail::reset(lib);
    } else r.menu.scan_error = 0xffu;
    r.library.count = lib.count;
    r.library.skipped = lib.skipped;
    catalog_bytes = xyf::catalog::encode(lib, XYF_PTR(Byte*, xyf_boot::catalog_buffer), xyf_boot::catalog_capacity,
                                         XYF_A_STORAGE_WORD);
    r.menu.catalog_bytes = catalog_bytes;
    r.storage_ms = now();
    r.timing.a_scan_ms = now() - scan_start;
    r.timing.a_ready_ms = r.storage_ms;
    r.timing.valid |= xyf_boot::timing_scan;
    session.touch(now());
    return mounted;
}

// Before each poll: follow b's bootloader, the storage repair B asked for, the write window's idle close (and the
// library it changed), and the unmount once the session agreed.
void a_before_poll(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
                   xyf::library::Library& lib, U32& catalog_bytes) {
    Result& r = result;
    if (session.follow_now(now())) a_follow(storage);   // F1: b's bootloader asks
    // 192: B took the catalog whose word says "repair pending" and asks again at once: repair
    // before that ask is answered, so B waits for it as for the first mount (its menu runs).
    if (a_repair == xyf_boot::repair_pending && a_failure_served && !mounted && !session.blob_pending()) {
        a_failure_served = 0;
        mounted = a_repair_mount(storage);
        catalog_bytes = a_rescan(storage, mounted, lib);
        session.touch(now());
    }
    // The write window closes after its idle time; a library it changed is scanned again
    // (b fetches the new catalog after it closed the window itself, or at its next catalog item).
    storage_server::tick(storage, now());
    if (storage_server::library_changed()) {
        catalog_bytes = a_rescan(storage, mounted, lib);
        session.touch(now());
    }
    if (session.agreed()) {                         // unmount first, then let it close
        if (mounted) {
            a_close_files(storage);
            r.storage_end = U32(storage.end());
            mounted = false;
        }
        session.allow_close();
    }
}

bool a_file_access(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
                   xyf::library::Library& lib, U32& catalog_bytes, U32 item);
void a_catalog(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
               xyf::library::Library& lib, U32& catalog_bytes);
void a_check_or_boot(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
                     xyf::library::Library& lib, U32 item, U32& bytes, U32& crc);

// B's command (one per poll): the link mode its item needs, then its work: reboot, dry run, a new default, the
// catalog, CHECK or BOOT.
void a_command(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
               xyf::library::Library& lib, U32& catalog_bytes, U32 command, U32& bytes, U32& crc) {
    Result& r = result;
    const U32 item = (command >> 8) & 0xffu;
#if defined(XYF_A_STAGE)
    // A staging can never become a normal BOOT/default prepared image. Every new
    // command revokes its ownership before any rescan, default plan or engine use.
    if (storage_server::discard_install_stage()) return; // refuse this competing command, too
#endif
    if (a_file_access(session, storage, mounted, lib, catalog_bytes, item)) return;
    // b reboots (target chosen by b's marker).
    if (item == storage_server::reboot_item) {
        a_answer_out(session);
        storage_server::finish(storage);
        if (mounted) {
            a_close_files(storage);
            r.storage_end = U32(storage.end());
            mounted = false;
        }
        usb_menu::reset_self(); // never returns (the stock reset)
    }
    if (item == storage_server::dry_run_item) {
        usb_menu::a_dry_run();
        return;
    }
    if (xyf::state_write::collect(a_collector, command)) {
        a_prepared = 0xffffffffu;
        usb_menu::a_set_default(storage, lib, a_collector.hash);
        // Refresh even after a failed write: the newer slot may have reached
        // storage before a later verification/remount failure was reported.
        xyf::library::detail::reset(lib);
        r.menu.scan_error = 0xffu;
        if (mounted && storage.direct_ready()) {
            const xyf::library::Error error =
                xyf::library::scan_direct(storage, lib, XYF_PTR(Byte*, xyf_boot::scan_buffer), xyf_boot::scan_capacity);
            r.menu.scan_error = U32(error);
            if (error != xyf::library::Error::ok) xyf::library::detail::reset(lib);
        }
        r.library.count = lib.count;
        r.library.skipped = lib.skipped;
        catalog_bytes = xyf::catalog::encode(lib, XYF_PTR(Byte*, xyf_boot::catalog_buffer), xyf_boot::catalog_capacity,
                                             XYF_A_STORAGE_WORD);
        r.menu.catalog_bytes = catalog_bytes;
        session.touch(now());
        return;
    }
    if (item == storage_server::usb_mode_item) return;
    if (item == xyf_boot::item_catalog) {
        a_catalog(session, storage, mounted, lib, catalog_bytes);
        return;
    }
    a_check_or_boot(session, storage, mounted, lib, item, bytes, crc);
}

// The write window and the link mode for an item. True: a file-access item, which the storage server answers in RPC
// mode (nothing more here).
bool a_file_access(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
                   xyf::library::Library& lib, U32& catalog_bytes, U32 item) {
    // Every command item but reads, writes and the USB switch closes the write window
    // first (catalog, check, boot, set default, install, dry run, reboot).
    if (item != storage_server::command_item && item != storage_server::file_write_item &&
        item != storage_server::usb_mode_item) {
        storage_server::end_writes(storage);
        if (storage_server::library_changed()) catalog_bytes = a_rescan(storage, mounted, lib);
    }
    // Test 065: file-access items switch to RPC mode (the storage server latches its own
    // read / install / write modes from the same items); transfer items switch back.
    if (item == storage_server::file_write_item) a_prepared = 0xffffffffu;
    if (item == storage_server::command_item || item == storage_server::install_item ||
        item == storage_server::file_write_item) {
        session.set_rpc(true);
        return true;
    }
    if (item == xyf_boot::item_catalog || item == xyf_boot::item_check_default || item == xyf_boot::item_boot_default ||
        (item >= xyf_boot::item_check_entry && item < xyf_boot::item_check_entry + xyf::library::max_entries) ||
        (item >= xyf_boot::item_boot_entry && item < xyf_boot::item_boot_entry + xyf::library::max_entries))
        session.set_rpc(false);
    return false;
}

// The catalog item: B's ask after a failed mount retries it first (191); the catalog as a blob.
void a_catalog(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
               xyf::library::Library& lib, U32& catalog_bytes) {
    Result& r = result;
    if (!mounted && a_failure_served) {         // 191: B saw A's mount fail and asks again
        a_failure_served = 0;
        mounted = a_retry_mount(storage);
        catalog_bytes = a_rescan(storage, mounted, lib);
        session.touch(now());
    }
    if (session.freeze_blob(XYF_PTR(const Byte*, xyf_boot::catalog_buffer), catalog_bytes) == SessionResult::ok)
        r.menu.catalog_ok = 1;
    if (!mounted) a_failure_served = 1;
}

void a_check(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool mounted,
             xyf::library::Library& lib, U32 item, U32 index, U32& bytes, U32& crc);
void a_boot(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
            xyf::library::Library& lib, U32 index, U32& bytes, U32& crc);

// Test 059: CHECK (default or entry) reads, matches and admits the image while
// storage stays mounted, and answers with a status blob; the following BOOT of the
// same index unmounts and serves the staged image. A failed check leaves the
// session and the mount open, so b can show the menu and try another entry.
void a_check_or_boot(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
                     xyf::library::Library& lib, U32 item, U32& bytes, U32& crc) {
    const bool check =
        item == xyf_boot::item_check_default ||
        (item >= xyf_boot::item_check_entry && item < xyf_boot::item_check_entry + xyf::library::max_entries);
    const bool boot =
        item == xyf_boot::item_boot_default ||
        (item >= xyf_boot::item_boot_entry && item < xyf_boot::item_boot_entry + xyf::library::max_entries);
    if (!check && !boot) return;
    // Test 061: a blob (catalog / check status) still being restored must finish
    // before the next freeze (bounded; harmless when nothing is pending).
    {
        const U32 t = now();
        while (session.blob_pending() && now() - t < 2000u) session.poll(now());
    }
    U32 index = check ? item - xyf_boot::item_check_entry : item - xyf_boot::item_boot_entry;
    if (item == xyf_boot::item_check_default || item == xyf_boot::item_boot_default) index = a_default_index(lib);
    if (check) a_check(session, storage, mounted, lib, item, index, bytes, crc);
    else a_boot(session, storage, mounted, lib, index, bytes, crc);
}

// CHECK: the image prepared while mounted, and the status blob (why not, the power-on setting, the converge doubt).
void a_check(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool mounted,
             xyf::library::Library& lib, U32 item, U32 index, U32& bytes, U32& crc) {
    Result& r = result;
    U32 reason = a_prepare(storage, mounted, lib, index, bytes, crc);
    if (reason == reason_no_library) reason = a_content_reason(lib, index);   // the menu says why
    a_prepared = reason == reason_ok ? index : 0xffffffffu;
    // #21, #508: read settings.json once before the status is built (both use the scan scratch): power_on
    // (also when only the default's content is missing: #204) and workspaces (a_converge).
    xyf::settings::Record settings;
    xyf::settings::defaults(settings);
    if (item == xyf_boot::item_check_default) a_settings(storage, mounted, settings);
    const U32 power_on = item == xyf_boot::item_check_default && (reason == reason_ok || reason == reason_content) ?
                             settings.power_on :
                             0u;
    const U32 converge =
        item == xyf_boot::item_check_default ? a_converge(storage, mounted, lib, settings.workspaces != 0) : 0u;
    xyf_boot::CheckStatus& s = *XYF_PTR(xyf_boot::CheckStatus*, xyf_boot::status_buffer);
    for (U32 i = 0; i != sizeof(s); ++i) reinterpret_cast<volatile Byte*>(&s)[i] = 0;
    s.magic = xyf_boot::check_magic;
    s.reason = reason;
    s.index = index;
    s.load_reason = r.load_reason;
    s.admit_reason = r.admit_reason;
    s.timing = r.timing;
    s.power_on = power_on;
    s.converge = converge;
    if (index < lib.count)
        for (U32 i = 0; i != 31 && lib.entries[index].id[i]; ++i) s.id[i] = lib.entries[index].id[i];
    session.freeze_blob(XYF_PTR(const Byte*, xyf_boot::status_buffer), sizeof(s));
    session.touch(now());
}

// BOOT: the image (prepared by its CHECK, else now), the unmount, then the image frozen for B; refused if any failed.
void a_boot(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool& mounted,
            xyf::library::Library& lib, U32 index, U32& bytes, U32& crc) {
    Result& r = result;
    U32 reason = a_prepared == index ? U32(reason_ok) : a_prepare(storage, mounted, lib, index, bytes, crc);
    a_prepared = 0xffffffffu;
    if (mounted) {
        a_close_files(storage);
        r.storage_end = U32(storage.end());
        mounted = false;
    }
    r.storage_safe = storage.safe_to_handoff() && r.storage_end == U32(cold_storage::Result::ok);
    if (reason == reason_ok && !r.storage_safe) reason = reason_unmount;
    r.load_reason = reason == reason_ok ? r.load_reason : reason;
    xyf_core::hash::Digest digest;
    bool serve = false;
    if (reason == reason_ok) {
        // crc: a_prepare's CRC of exactly these staged bytes (checked against manifest.json).
        const U32 freeze_start = now();
        serve = session.freeze_image(XYF_PTR(const Byte*, staging), bytes, crc, digest) == SessionResult::ok;
        r.timing.a_freeze_ms = now() - freeze_start;
        r.timing.valid |= xyf_boot::timing_freeze;
        if (serve) {
            for (U32 i = 0; i != 8; ++i)
                r.digest[i] = digest.bytes[4 * i] | U32(digest.bytes[4 * i + 1]) << 8 |
                              U32(digest.bytes[4 * i + 2]) << 16 | U32(digest.bytes[4 * i + 3]) << 24;
            r.image_bytes = bytes;
            r.image_crc = crc;
        }
    }
    if (!serve) {
        session.refuse();
        r.menu.refused = 1;
    }
    r.hash_ms = now();
    session.touch(now());
}
