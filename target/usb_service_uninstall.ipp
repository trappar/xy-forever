// The confirmed Settings action and USB command share this job. B owns the staged bytes and
// pumps it without a host. Up to the verified stock boot write the boot partition is untouched
// and the manager tree remains available. Only after read-back may that tree be removed.
// #417: it restores the best OS there is: stock OS 1.2.1 (upgrade/'s copy, else the library's), else the library's
// `previous` entry (the OS the device ran when XY Forever was installed) with that entry's content, else the `upgrade`
// entry (upgrade/'s other OS; the content as it is). That image must
// hash as its manifest records and pass the same structure check; the official content's tidy is for OS 1.2.1 only.
enum UninstallStep : U32 {
    un_idle,
    un_root,
    un_tmp,
    un_source,
    un_read,
    un_restore,
    un_switching,
    un_tidy,
    un_tidying,
    un_workspace,
    un_workspacing,
    un_root_check,
    un_root_read,
    un_make,
    un_copy,
    un_back,
    un_publish,
    un_close,
    un_hash_stage,
    un_flash,
    un_fat_remove,
    un_count,
    un_remove,
    un_sync,
    un_done,
    un_failed
};
struct UninstallJob {
    UninstallStep step;
    U32 id, started, ended, at, crc, code, skip;
    U32 from, differs; // #417: the copy read (uninstall_sources); a stock copy was there and not stock 1.2.1
    U32 bytes;         // #417: the image restored: its bytes and SHA-256, stock (OS 1.2.1) or the previous entry
    bool stock;
    uint8_t sha[32];
    // #417, #418: the OS it restores as the Firmware page names it ("OP-XY 1.2.1", "Open-XY 0.0.8"), and the line on
    // screen that names it ("Restoring OP-XY 1.2.1 content"; named(): two in turn, so each new one is a new pointer
    // for the screen's change checks)
    char name[96], said[2][128];
    U32 said_at;
    U32 removed; // #418: XY Forever's files unlinked (of walk.files, counted first)
    int fd;
    bool manager, root_image, content, dismissed;
    const char* detail;
    char upload[file_engine::upload_bytes];
    Tree tree;
    Walk walk;
    ContentIo io;
};
UninstallJob uninstall_job __attribute__((section(".data"))) = {};
constexpr char root_image_path[] = "/yaffs2/os.ldr";
// #417: the OS's copies, in order (xa::check_sources: the Uninstall page's check takes the same): upgrade/'s, the
// library's OS 1.2.1 entry's (the first start adopted it hash-checked), for when upgrade/firmware/blackfin/bin/os.ldr is
// missing, then the previous entry's. The first that checks is written.
const char* const* const uninstall_sources = xa::check_sources;
const U32 uninstall_source_count = xa::check_count, uninstall_previous = xa::check_previous,
          uninstall_upgrade = xa::check_upgrade;
bool uninstall_active() { return uninstall_job.step != un_idle && uninstall_job.step != un_failed; }
bool uninstall_owned() { return uninstall_active() || (uninstall_job.step == un_failed && job_kind == uninstall_kind); }
void uninstall_stage(UninstallStep next, const char* detail) {
    uninstall_job.step = next;
    uninstall_job.detail = detail;
    uninstall_job.at = 0;
}
// #418: head, the OS's name, tail: the step's line (in u.said, until the one after the next).
const char* named(UninstallJob& u, const char* head, const char* tail = "") {
    const char* const parts[3] = {head, u.name, tail};
    char* out = u.said[u.said_at ^= 1u];
    U32 at = 0;
    for (const char* t : parts)
        for (; *t && at + 1 < sizeof(u.said[0]); ++t) out[at++] = *t;
    out[at] = 0;
    return out;
}
void uninstall_fail(U32 code, const char* detail) {
    auto& u = uninstall_job;
    if (u.fd >= 0 && !u.io.lost()) u.io.close(u.fd);
    u.fd = -1;
    u.code = code;
    u.ended = now();
    result.put_ok = put_expected = 0;
    settle_begin();
    job_state = job_ended;
    job_kind = uninstall_kind;
    uninstall_stage(un_failed, detail);
}
U32 uninstall_begin() {
    if (!menu_usb) return P::s_refused; // the stock service identity gate did not open
    stop_idle_gc();
    check_stop(); // #417: the Uninstall page's check: the uninstall checks again
    if (uninstall_active() || boot_probe_active() || rehearsal_active() || recovery_pending || job_running() ||
        closing || uploading() || file_client::left_out() XYF_OR_MTP_BUSY || xy_forever::mods_io::converging())
        return P::s_busy;
    if (!a_serving()) return P::s_link;
    const U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    auto& u = uninstall_job;
    u.id = ++job_counter;
    u.started = now();
    u.ended = u.code = u.crc = u.skip = u.io.link = u.from = u.differs = u.bytes = 0;
    u.stock = true;
    u.manager = u.root_image = u.content = u.dismissed = false;
    uninstall_close_failed = false;
    u.fd = -1;
    result.put_ok = put_expected = 0;
    job_kind = uninstall_kind;
    job_state = job_busy;
    job_usb = 0;
    uninstall_stage(un_root, "Checking device files");
    return P::s_ok;
}
void uninstall_command(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 code = length == 4 && P::get32(payload) == 1 ? uninstall_begin() : U32(P::s_bad_request);
    if (code) {
        status_only(P::t_uninstall_start, seq, code);
        return;
    }
    uint8_t p[24] = {};
    P::put32(p + 4, uninstall_job.id);
#if defined(XYF_MTP_SESSION)
    const char* serial = unit_serial();
    for (U32 i = 0; i < 16 && serial[i]; ++i) p[8 + i] = serial[i];
#endif
    send(P::t_uninstall_start, seq, p, sizeof(p));
}
void uninstall_view(JobView& v) {
    const auto& u = uninstall_job;
    v.id = u.id;
    v.phase = u.step == un_done        ? xc::phase_done :
              u.step == un_failed      ? xc::phase_failed :
              u.step < un_restore      ? xc::phase_inputs :
              u.step <= un_workspacing ? xc::phase_content :
                                         xc::phase_finish;
    v.total = (u.step == un_read && u.stock) || u.step == un_copy || u.step == un_back ||
                      (u.step == un_root_read || u.step == un_hash_stage) ?
                  u.bytes :
                  0;
    v.done = v.total ? u.at : 0;
    v.error = u.code ? (u.code == P::s_link ? xc::e_link : xc::e_verify) : 0u;
    v.status = u.code;
    v.state = u.step == un_done || u.step == un_failed ? job_ended : job_busy;
    v.debris = v.commit = 0;
}
void uninstall_status(uint8_t seq, U32 want) {
    const auto& u = uninstall_job;
    if (want && want != u.id) {
        status_only(P::t_job_status, seq, P::s_not_found);
        return;
    }
    JobView v;
    uninstall_view(v);
    uint8_t p[80] = {};
    const U32 fields[] = {v.id, v.phase, v.done, v.total, v.error, v.status, (u.ended ? u.ended : now()) - u.started};
    for (U32 i = 0; i < sizeof(fields) / sizeof(*fields); ++i) P::put32(p + 4 + 4 * i, fields[i]);
    for (U32 i = 0; i < 31 && u.detail[i]; ++i) p[48 + i] = u.detail[i];
    send(P::t_job_status, seq, p, sizeof(p));
}
bool uninstall_close() {
    auto& u = uninstall_job;
    const int fd = u.fd;
    u.fd = -1;
    return u.io.close(fd) == 0;
}
// Check directory-entry types (stat follows links) before opening any path for writing or
// walking the manager tree. An existing upload is unlinked before open so a hardlink is safe too.
void uninstall_list(UninstallJob& u) {
    char name[file_client::max_name + 1];
    uint32_t kind = 0;
    const bool root = u.step == un_root;
    const int found = u.io.list_one(root ? "/yaffs2" : xa::root, u.skip++, name, kind);
    if (found < 0) return uninstall_fail(P::s_storage, "Can't list device files");
    if (found) {
        if (root && same_text(name, "os.ldr")) {
            if (kind != 0) return uninstall_fail(P::s_refused, "Root OS is not a regular file");
            u.root_image = true;
        }
        if (root && same_text(name, "content")) {
            if (kind != 1) return uninstall_fail(P::s_refused, "Invalid content folder");
            u.content = true;
        }
        if (root && same_text(name, "xy-forever")) {
            if (kind != 1) return uninstall_fail(P::s_refused, "Invalid XY Forever folder");
            u.manager = true;
        }
        if (!root && same_text(name, "tmp") && kind != 1)
            return uninstall_fail(P::s_refused, "Invalid temporary folder");
        return;
    }
    if (root && !u.content) return uninstall_fail(P::s_not_found, "Missing content folder");
    u.skip = 0;
    u.step = root && u.manager ? un_tmp : un_source;
}
// The content switch restores the originally saved official files and journal. A clean install,
// or a retry after removing the library, may already have official content.
void uninstall_restore(UninstallJob& u) {
    uint32_t got = 0;
    U32 code = file_client::read_file(xc::record_path, 0, true, files, xc::head_bytes, got, mounted);
    xc::State state;
    bool official = false;
    if (code == P::s_ok) {
        xc::parse(files, got, state);
        official = state.kind == xc::official;
    } else if (code == P::s_not_found) {
        code = file_client::read_file(xc::record_old, 0, true, files, xc::head_bytes, got, mounted);
        official = code == P::s_not_found;
    }
    if (code != P::s_ok && code != P::s_not_found) return uninstall_fail(code, "Can't read content state");
    if (u.from == uninstall_upgrade) { // #417: the upgrade entry has no content of its own: the content stays as it is
        uninstall_stage(un_workspace, named(u, "Restoring ", " workspace"));
        return;
    }
    if (!u.stock) { // #417: the previous entry's content, as a switch to it puts it back
        if (code == P::s_ok && state.kind == xc::installed && same_text(state.entry, xa::previous_id) &&
            !journal_present) {
            uninstall_stage(un_workspace, named(u, "Restoring ", " workspace"));
            return;
        }
        job_state = job_ended;
        code = content_begin(xa::previous_id, true, true);
        if (code) return uninstall_fail(code, named(u, "Can't restore ", " content"));
        u.step = un_switching;
        return;
    }
    if (official && !journal_present) {
        u.step = un_tidy;
        return;
    }
    const char* ids[] = {"opxy-121", "opxy-121-stock"};
    for (const char* id : ids) {
        bool found = false;
        if (!official_121(id, found)) continue;
        job_state = job_ended; // only in this call, to hand the slot to the content job
        code = content_begin(id, true, true);
        if (code) return uninstall_fail(code, named(u, "Can't restore ", " content"));
        u.step = un_switching;
        return;
    }
    uninstall_fail(P::s_not_found, named(u, "No library entry for "));
}
#if defined(XYF_UNINSTALL_REHEARSAL)
// #417: the uninstall rehearsal (xyf-build --xyf-uninstall-rehearsal; the product's verifier refuses it): un_flash
// skips the stock boot write, and only it, with the staged stock OS checked as the write would have it. The tree is
// then removed and the restart (uninstall_restart) opens the menu: XY Forever, still in the boot partition, runs the
// first start there. Strictly less than the uninstall: no stock call of its own.
__attribute__((noinline)) void uninstall_rehearsal() {
#if defined(XYF_MENU_LOG)
    menu_log_event("uninstall: rehearsal:", "the stock boot write skipped");
#endif
#if defined(XYF_SIM) && defined(XYF_MTP_SESSION)
    ::xyf_sim::log("uninstall: rehearsal: the stock boot write skipped");
#endif
}
const U32 uninstall_restart = reboot_menu;
#else
const U32 uninstall_restart = reboot_os; // stock OS 1.2.1, from the boot partition just written
#endif
// #417: the next copy (un_source), after one missing or not stock 1.2.1. None left: the uninstall fails, saying there
// is no OS to restore (or that the stock copy there differs).
void uninstall_next_source(UninstallJob& u, bool differs) {
    u.differs |= differs;
    if (++u.from == uninstall_source_count)
        return uninstall_fail(u.differs ? P::s_sha : P::s_not_found,
                              u.differs ? "OS differs from OP-XY 1.2.1" : "No OS to restore");
    u.step = un_source;
}
// #418: u.name: library entry id's name as the Firmware page shows it (its catalog name and version), else fallback.
// False: no such entry.
bool uninstall_name(UninstallJob& u, const char* id, const char* fallback) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const xyf::catalog::Item* item = 0;
    for (U32 i = 0; c && i != c->count && !item; ++i)
        if (same_text(c->items[i].id, id)) item = &c->items[i];
    U32 at = 0;
    for (U32 i = 0; item && i != sizeof(item->name) && item->name[i] && at + 1 < sizeof(u.name); ++i)
        u.name[at++] = item->name[i];
    if (at && item->version[0] && at + 1 < sizeof(u.name)) u.name[at++] = ' ';
    for (U32 i = 0; at && i != sizeof(item->version) && item->version[i] && at + 1 < sizeof(u.name); ++i)
        u.name[at++] = item->version[i];
    if (!at)
        for (const char* p = fallback; *p && at + 1 < sizeof(u.name); ++p) u.name[at++] = *p;
    u.name[at] = 0;
    return item != 0;
}
// #417: the previous entry, when no stock copy checked: its name ("Open-XY 0.0.8"; "Previous OS" without one), its
// SHA-256 from its manifest. Not in the library: false, the next copy (none: nothing to restore).
bool uninstall_previous_entry(UninstallJob& u) {
    if (!uninstall_name(u, xa::check_ids[u.from - uninstall_previous], "Previous OS")) return false;
    return record_sha(xa::check_manifests[u.from - uninstall_previous], u.sha);
}
// #508: the library entry id whose workspace should be restored before uninstall wipes /yaffs2/xy-forever/.
const char* uninstall_workspace_id(const UninstallJob& u) {
    if (!u.stock) return xa::check_ids[u.from - uninstall_previous];
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const char* ids[] = {"opxy-121", "opxy-121-stock"};
    for (const char* id : ids)
        for (U32 i = 0; c && i != c->count; ++i)
            if (same_text(c->items[i].id, id)) return id;
    return "opxy-121";
}
void uninstall_step(UninstallJob& u) {
    switch (u.step) {
    case un_root:
    case un_tmp: return uninstall_list(u);
    case un_source:
        u.stock = u.from < uninstall_previous;
        if (u.stock) uninstall_name(u, "opxy-121", "OP-XY 1.2.1"); // (upgrade/'s copy: its hash says 1.2.1)
        else if (!uninstall_previous_entry(u)) return uninstall_next_source(u, false);
        u.fd = u.io.open(uninstall_sources[u.from], false);
        if (u.fd < 0 && u.fd != -2) return uninstall_fail(P::s_storage, "Can't read OS file");
        if (u.fd < 0) return uninstall_next_source(u, false);
        u.crc = 0;
        u.bytes = u.stock ? stock_os_bytes : image_capacity; // the previous image: as many bytes as it has, up to it
        if (u.stock)
            for (U32 i = 0; i != 32; ++i) u.sha[i] = stock_os_sha256[i];
        put_hash().reset();
        uninstall_stage(un_read, named(u, "Checking "));
        return;
    case un_read:
    case un_root_read:
    case un_back: {
        const bool source = u.step == un_read;
        if (source && !u.stock && u.at + file_client::piece_max > image_capacity) // #417: the staging's room
            return uninstall_fail(P::s_too_large, named(u, "", " is too large to restore"));
        uint8_t* piece = source ? staged + u.at : files;
        const auto r = file_client::read(u.fd, piece, file_client::piece_max);
        if (r.outcome) {
            u.io.fail(r);
            return uninstall_fail(P::s_link, "Lost storage link reading OS");
        }
        if (r.value < 0 || U32(r.value) > file_client::piece_max)
            return uninstall_fail(P::s_storage, "Can't read OS file");
        const U32 n = U32(r.value);
        bool match = n <= u.bytes - u.at;
        if (match && source) {
            put_hash().update(piece, n);
            u.crc = xyf::crc::update(u.crc, piece, n);
        } else if (match) {
            for (U32 i = 0; match && i < n; ++i) match = piece[i] == staged[u.at + i];
        }
        if (match && n) {
            u.at += n;
            return;
        }
        if (source && !u.stock) u.bytes = u.at; // #417: the previous image, all of it: its hash says if it is
        match = match && u.at == u.bytes;
        if (!uninstall_close()) return uninstall_fail(P::s_storage, "Can't close OS file");
        if (source) {
            xyf_core::hash::Digest d;
            const bool same = put_hash().finish(d) && match && sha_equal(d.bytes, u.sha);
            if (!same) return uninstall_next_source(u, true); // #417: the next copy (a library entry's too)
            for (U32 i = 0; i < 32; ++i) put_sha[i] = d.bytes[i];
            if (validate_image(u.bytes, true, u.stock ? nullptr : u.sha))
                return uninstall_fail(P::s_image, named(u, "", ": invalid image"));
            uninstall_stage(un_restore, named(u, "Restoring ", " content"));
        } else if (u.step == un_root_read) {
            uninstall_stage(match ? un_close : un_make, match ? "Preparing boot writer" : named(u, "Restoring "));
        } else {
            if (!match) return uninstall_fail(P::s_sha, "Root OS verification failed");
            uninstall_stage(un_publish, named(u, "Publishing "));
        }
        return;
    }
    case un_restore: return uninstall_restore(u);
    case un_switching:
        if (job_state == job_busy) return;
        if (uninstall_close_failed) return uninstall_fail(P::s_storage, "Storage close failed");
        if (cslot().job.stage != xc::st_done)
            return uninstall_fail(P::s_storage, named(u, "", " content: restore failed"));
        job_kind = uninstall_kind;
        job_state = job_busy;
        if (!u.stock) return uninstall_stage(un_workspace, named(u, "Restoring ", " workspace")); // #417, #508
        u.step = un_tidy;
        return;
    case un_tidy: {
        job_state = job_ended;
        const U32 code = adopt_begin("opxy-121", adopt_uninstall_tidy);
        if (code) return uninstall_fail(code, named(u, "Can't check ", " content"));
        uninstall_stage(un_tidying, named(u, "Checking ", " content"));
        return;
    }
    case un_tidying:
        if (job_state == job_busy) return;
        if (uninstall_close_failed) return uninstall_fail(P::s_storage, "Storage close failed");
        if (aslot().error)
            return uninstall_fail(aslot().code ? aslot().code : U32(P::s_storage),
                                  named(u, "", " content: check failed"));
        job_kind = uninstall_kind;
        job_state = job_busy;
        uninstall_stage(un_workspace, named(u, "Restoring ", " workspace"));
        return;
    case un_workspace: { // #508: restore u.from's workspace if workspace-state.json exists (even if workspaces is off)
        const char* target = uninstall_workspace_id(u);
        job_state = job_ended;
        const U32 code = workspace_begin(target, true);
        if (code) return uninstall_fail(code, named(u, "Can't restore ", " workspace"));
        u.step = un_workspacing;
        return;
    }
    case un_workspacing:
        if (job_state == job_busy) return;
        if (uninstall_close_failed) return uninstall_fail(P::s_storage, "Storage close failed");
        if (wslot().error)
            return uninstall_fail(wslot().code ? wslot().code : U32(P::s_storage),
                                  named(u, "", " workspace: restore failed"));
        job_kind = uninstall_kind;
        job_state = job_busy;
        uninstall_stage(un_root_check, named(u, "Checking os.ldr for "));
        return;
    case un_root_check:
        if (!u.root_image) {
            u.step = un_make;
            return;
        }
        if (!a_serving() || file_client::mount_ready(mounted) != P::s_ok ||
            (u.fd = u.io.open(root_image_path, false)) < 0)
            return uninstall_fail(P::s_storage, "Can't open root OS file");
        u.step = un_root_read;
        return;
    case un_make: {
        file_engine::upload_name(u.upload, u.bytes, u.crc);
        U32 code = enter_writes();
        if (!code) code = file_client::mount_ready(mounted);
        if (code) return uninstall_fail(code, "Can't open storage for writes");
        storage_used = writes_due = 1;
        writes_ms = now();
        if (file_client::make_folders(u.upload, mounted) != P::s_ok || u.io.unlink(u.upload) < 0 ||
            (u.fd = u.io.open(u.upload, true)) < 0)
            return uninstall_fail(P::s_storage, "Can't create temporary OS");
        u.manager = true;
        uninstall_stage(un_copy, named(u, "Restoring "));
        return;
    }
    case un_copy: {
        if (u.at < u.bytes) {
            const U32 n = u.bytes - u.at > file_client::chunk ? file_client::chunk : u.bytes - u.at;
            if (u.io.write(u.fd, staged + u.at, n) != int(n))
                return uninstall_fail(P::s_storage, "Root OS write failed");
            u.at += n;
            return;
        }
        if (!uninstall_close() || (u.fd = u.io.open(u.upload, false)) < 0)
            return uninstall_fail(P::s_storage, "Can't verify restored OS");
        uninstall_stage(un_back, named(u, "Verifying "));
        return;
    }
    case un_publish:
        if (u.io.rename(u.upload, root_image_path, true) < 0)
            return uninstall_fail(P::s_storage, "Can't publish root OS file");
        u.step = un_close;
        return;
    case un_close:
        // Close the filesystem before entering install mode. Keep the library until read-back.
        settle_begin();
        put_hash().reset();
        uninstall_stage(un_hash_stage, named(u, "Checking staged "));
        return;
    case un_hash_stage: {
        if (closing) return;
        if (uninstall_close_failed || mounted == file_client::mounted_stale)
            return uninstall_fail(P::s_storage, "Storage close failed");
        xyf_core::hash::Digest d;
        if (u.at < u.bytes) {
            const U32 n = u.bytes - u.at < 8192 ? u.bytes - u.at : 8192;
            put_hash().update(staged + u.at, n);
            u.at += n;
            return;
        }
        if (!put_hash().finish(d) || !sha_equal(d.bytes, u.sha))
            return uninstall_fail(P::s_sha, "Staged OS verification failed");
        uninstall_stage(un_flash, named(u, "Installing "));
        return;
    }
    case un_flash: {
#if defined(XYF_UNINSTALL_REHEARSAL)
        uninstall_rehearsal();
#else
        result.put_received = result.put_size = put_expected = u.bytes;
        result.put_crc = u.crc;
        result.put_ok = 1;
        const U32 code = write_staged(u.sha, 32, true, u.stock ? nullptr : u.sha);
        if (code || result.install_written != u.bytes || !result.verify_partition ||
            result.verify_sectors != u.bytes / 512 + 1)
            return uninstall_fail(code ? code : U32(P::s_install), named(u, "", ": boot partition check failed"));
#endif
        // The stock writer switches partitions; reopen the user filesystem afterwards.
        mounted = 0;
        if (!a_serving()) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
        uninstall_stage(un_fat_remove, "Removing XY Forever files");
        return;
    }
    case un_fat_remove: { // #508: remove /fat32/xy-forever/workspaces/ (and /fat32/xy-forever/ if empty) first
        if (u.at == 0) {
            if (!storage_server::workspace_rmdir_allowed(xw::parked_root)) {
                u.at = 3;
            } else {
                const U32 ready = file_client::mount_ready(mounted);
                if (ready == P::s_link) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
                if (ready != P::s_ok) {
                    u.at = 3;
                } else {
                    uint8_t record[file_client::record_bytes];
                    const file_client::Reply st = file_client::stat(xw::parked_root, record);
                    if (st.outcome) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
                    if (st.value == 0) {
                        join(u.tree.path, xw::parked_root, "");
                        u.tree.root = text_bytes(xw::parked_root);
                        u.at = 1;
                        return;
                    }
                    u.at = 2;
                }
            }
        }
        if (u.at == 1) {
            const U32 step = tree_step(u.tree, files, true);
            if (step == tree_failed) return uninstall_fail(P::s_storage, named(u, "", " written; cleanup failed"));
            if (step == tree_done) u.at = 2;
            return;
        }
        if (u.at == 2) {
            uint8_t record[file_client::record_bytes];
            const file_client::Reply st = file_client::stat(xw::fat_root, record);
            if (st.outcome) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
            if (st.value == 0 && storage_server::workspace_rmdir_allowed(xw::fat_root))
                tree_change(0x27u, xw::fat_root); // rmdir if empty; ignore non-empty
            u.at = 3;
        }
        join(u.tree.path, xa::root, "");
        u.tree.root = text_bytes(xa::root);
        walk_begin(u.walk, xa::root);
        u.removed = 0;
        if (u.manager) {
            u.step = un_count;
        } else {
            if (writes_due) {
                settle_quiet = 1;
                settle_begin();
            }
            u.step = un_sync;
        }
        return;
    }
    case un_count: { // #418: the files listed first, for the count (a list that fails: removed without one)
        const U32 step = walk_step(u.walk, files, 0x4000u);
        if (step == tree_failed) u.walk.files = 0;
        if (step != tree_more) u.step = un_remove;
        return;
    }
    case un_remove: {
        const U32 step = tree_step(u.tree, files, true, &u.removed);
        if (step == tree_failed) return uninstall_fail(P::s_storage, named(u, "", " written; cleanup failed"));
        if (step == tree_done) {
            settle_quiet = 1;
            settle_begin();
            u.step = un_sync;
        }
        return;
    }
    case un_sync:
        if (closing) return;
        if (uninstall_close_failed || mounted == file_client::mounted_stale)
            return uninstall_fail(P::s_storage, named(u, "", " written; close failed"));
        u.ended = now();
        uninstall_stage(un_done, named(u, "Restarting into "));
        return;
    default: return;
    }
}
bool uninstall_turn() {
    auto& u = uninstall_job;
    if (!uninstall_active()) return false;
    if (u.step == un_done) {
        if (now() - u.ended < 3000u) return false; // the host can read the final job result
        u.step = un_idle; // no repeated restart on a lost link
        job_state = job_ended;
#if defined(XYF_UNINSTALL_REHEARSAL) && defined(XYF_MENU_LOG)
        menu_log_restart("restart: uninstall rehearsal", "to the menu"); // the next boot's log carries this one's
#endif
        return true;
    }
    const U32 start = now();
    do {
        const auto previous = u.step;
        uninstall_step(u);
        if (previous != u.step || u.step == un_switching || u.step == un_tidying || u.step == un_workspacing || closing)
            break;
    } while (now() - start < job_slice_ms);
    return false;
}
