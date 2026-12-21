// Part of usb_service.cpp, included there at this point: not compiled alone.
// ---- B's job slot: the state every job shares (the region, the busy gate, tmp/'s sweep, the idle collector) -----
// A content switch, the config job, an adoption, a workspace swap and the uninstall run in XYF_JOB_REGION
// (cold_layout.hpp: 8 MiB on B), each with its own slot after this one (usb_service_content.ipp and the rest). One job
// at a time; while it runs, every command that needs A, the staging or a boot answers busy (job_blocks).
// Every file call is one bounded file-client request. The boot sweep removes tmp/'s leftovers (sweep_step) and then
// collects unreferenced blobs (the idle collector, boot_sweep_turn).
const U32 job_slot_bytes = 0x10000u, job_slice_ms = 20, job_say_ms = 1000;
// #356: the menu log's slot (usb_service_menu_log.ipp) above the work, then the MTP session's slot at the top.
const U32 job_work_end = menu_log_area;
#if defined(XYF_MTP_SESSION)
const U32 mtp_slot_bytes = 0x10000u, mtp_slot = XYF_JOB_REGION_END - mtp_slot_bytes;
static_assert(menu_log_area + menu_log_bytes == mtp_slot, "the menu log's slot, then the MTP session's");
#endif
const char job_tmp[] = "/yaffs2/xy-forever/tmp";
const U32 uninstall_kind = 5;
#if defined(XYF_CONTENT_SWITCH)
void uninstall_view(JobView& view);
#endif
enum JobState : U32 { job_none = 0, job_busy, job_ended };
// Removing one folder tree under tmp/ in bounded steps (tree_step), and the sweep of leftovers.
struct Tree {
    char path[file_engine::max_path];
    U32 root;
};
struct Sweep {
    Tree tree;
    U32 removing, skip, calls;
    U32 resumable; // #291: the boot plan's resumable work (sweep_step): 1 keep it; 2 it kept some; 3 ask when met
    char keep[file_engine::max_path];
};
struct JobSlot {
    uint8_t page[read_range_max]; // the tree steps' listing
    xyf::blob::Collect garbage;
    Sweep leftovers;
};
static_assert(sizeof(JobSlot) <= job_slot_bytes, "the job's state fits before its work region");
volatile U32 job_state __attribute__((section(".data"))) = job_none;
volatile U32 job_counter __attribute__((section(".data"))) = 0;
volatile U32 job_kind __attribute__((section(".data"))) =
    0; // 0 none, 1 content switch, 2 config, 3 adoption, 4 workspace swap, uninstall_kind
volatile U32 job_usb __attribute__((section(".data"))) = 0; // the job was started over USB
// #290: the boot plan's progress (xyf_mods_io's converge sequence sets it through plan_progress): step of steps (0: no
// plan runs) and the step's label. Every job.status reply ends with it (job_status_send).
U32 plan_step_now __attribute__((section(".data"))) = 0;
U32 plan_steps_now __attribute__((section(".data"))) = 0;
char plan_label_now[32] __attribute__((section(".data"))) = {};
// A job.status reply's 80 bytes at p (the status, 11 words, detail), then the plan's 40: sent.
void job_status_send(uint8_t seq, uint8_t* p) {
    P::put32(p + 80, plan_step_now);
    P::put32(p + 84, plan_steps_now);
    bool end = false;
    for (U32 i = 0; i != 32; ++i) {
        if (!plan_label_now[i] || i == 31) end = true;
        p[88 + i] = end ? 0 : uint8_t(plan_label_now[i]);
    }
    send(P::t_job_status, seq, p, 120);
}
JobSlot& slot() { return *reinterpret_cast<JobSlot*>(XYF_JOB_REGION_BEGIN); }
volatile U32 blob_collecting __attribute__((section(".data"))) = 0;
volatile U32 package_active __attribute__((section(".data"))) = 0;
volatile U32 package_file __attribute__((section(".data"))) = 0;
volatile U32 package_ms __attribute__((section(".data"))) = 0;
// Only a completed package window can authorize a startup change, once. Opening another
// window invalidates the previous confirmation even if it publishes to the same slot.
volatile U32 package_closed __attribute__((section(".data"))) = 0;
uint8_t package_token[32] __attribute__((section(".data"))) = {0};
// Keep the verified upload stable until the choice is committed. Only external writers
// participate: the menu's own log and the save's content and config jobs also use enter_writes.
bool startup_busy() {
#if defined(XYF_MODS_PAGE)
    return xy_forever::mods_io::saving_startup();
#else
    return false;
#endif
}
bool external_change_blocked() {
    if (startup_busy()) return true;
    package_closed = 0;
    return false;
}
bool serial_change_blocked(U32 type) {
    if (type == P::t_file_write || type == P::t_delete_file || type == P::t_remove_dir || type == P::t_make_dir ||
        type == P::t_rename_file || type == P::t_copy_file || type == P::t_write_begin || type == P::t_write_data ||
        type == P::t_write_end || type == t_prepare || type == P::t_config_set || type == P::t_install ||
        type == P::t_uninstall || type == P::t_uninstall_start)
        return external_change_blocked();
    return false;
}
volatile U32 recovery_pending __attribute__((section(".data"))) = 1;
volatile U32 journal_present __attribute__((section(".data"))) = 0;
volatile U32 reporting __attribute__((section(".data"))) = 0;
bool journal_kept() {
    if (journal_present || recovery_pending) return true;
    uint8_t record[file_client::record_bytes];
    const char* paths[2] = {xyf::journal::path, xyf::journal::old};
    for (U32 i = 0; i != 2; ++i) {
        const file_client::Reply r = file_client::stat(paths[i], record);
        if (r.outcome || r.value == 0 || r.error != file_client::enoent) return true;
    }
    return false;
}
#if defined(XYF_TFW_CHECK)
volatile U32 pack_import_active __attribute__((section(".data"))) = 0;
#else
constexpr U32 pack_import_active = 0;
#endif
// #290: a boot plan's pack step that writes or collects (usb_service_pack_plan.ipp): no other job starts meanwhile.
volatile U32 pack_holding __attribute__((section(".data"))) = 0;
// #424: a take-over's file read or copied (usb_service_pack_take.ipp) turns the USB: its requests answer busy.
volatile U32 pack_taking __attribute__((section(".data"))) = 0;
bool job_running_not_gc() {
    return pack_import_active || job_state == job_busy || package_active || reporting || pack_holding;
}
bool job_running() { return job_running_not_gc() || blob_collecting; }
// The file client held by a transfer: an MTP operation in flight, or a serial read stream's open file or
// listing's open folder (usb_service_read_stream.ipp, usb_service_list.ipp). job_blocks takes only MTP's: a request
// continues its own stream or listing, and every other request ends it before it runs (home_receive).
#if defined(XYF_MTP_SESSION)
bool mtp_busy(); // an MTP operation in flight
#define XYF_OR_MTP_BUSY || mtp_busy() || transfer_held()
#define XYF_AND_NOT_MTP_BUSY &&!mtp_busy() && !transfer_held()
#define XYF_AND_NOT_MTP_ONLY &&!mtp_busy()
#else
#define XYF_OR_MTP_BUSY || transfer_held()
#define XYF_AND_NOT_MTP_BUSY &&!transfer_held()
#define XYF_AND_NOT_MTP_ONLY
#endif
void stop_idle_gc();
bool job_blocks(U32 type) { // also while settle_begin's op 9 is out
    if (blob_collecting && type != P::t_status && type != P::t_screen && type != P::t_peek && type != P::t_job_status &&
        type != P::t_job_cancel)
        stop_idle_gc();
    if (package_active &&
        (type == P::t_package_list || type == P::t_state_get || type == P::t_storage_space || type == P::t_read_file ||
         type == P::t_hash_file || type == P::t_read_stream || type == P::t_list_dir || type == P::t_delete_file ||
         type == P::t_remove_dir || type == P::t_make_dir || type == P::t_rename_file || type == P::t_write_begin ||
         type == P::t_write_data || type == P::t_write_end)) {
        package_ms = now();
        package_file = 1;
        return false;
    }
    if (recovery_pending && !rehearsal_active() && !job_running() && !closing XYF_AND_NOT_MTP_ONLY) {
        if (type == P::t_read_file || type == P::t_hash_file || type == P::t_read_stream || type == P::t_list_dir)
            return false;
        // Only the readonly scan: preserve every write-window, held-request and original boot-path check.
        if (!writes_due && mounted != file_client::mounted_stale && !file_client::left_out() && menu_link::usb_idle() &&
            (type == P::t_reboot || type == P::t_continue || type == P::t_library_boot))
            return false;
    }
    if (!rehearsal_active() && !job_running() && !recovery_pending && !closing XYF_AND_NOT_MTP_ONLY) return false;
    return type == P::t_package_list || type == P::t_state_get || type == P::t_storage_space ||
           type == P::t_read_file || type == P::t_hash_file || type == P::t_read_stream || type == P::t_put_begin ||
           type == P::t_put_data || type == P::t_put_end || type == P::t_file_write || type == P::t_list_dir ||
           type == P::t_delete_file || type == P::t_remove_dir || type == P::t_make_dir || type == P::t_rename_file ||
           type == P::t_copy_file || type == P::t_install || type == P::t_write_begin || type == P::t_write_data ||
           type == P::t_write_end || type == P::t_uninstall || type == P::t_reboot || type == P::t_continue ||
           type == P::t_library_boot || type == t_prepare || type == P::t_tfw_check;
}
// String helpers (no library calls).
U32 text_bytes(const char* s) {
    U32 n = 0;
    while (s[n]) ++n;
    return n;
}
bool join(char* out, const char* a, const char* b, const char* c = "") {
    const char* parts[3] = {a, b, c};
    U32 n = 0;
    for (U32 k = 0; k != 3; ++k)
        for (const char* s = parts[k]; *s; ++s) {
            if (n + 1 >= file_engine::max_path) return false;
            out[n++] = *s;
        }
    out[n] = 0;
    return true;
}
U32 decimal_text(char* at, U32 v) { // no division (no libgcc)
    static const U32 tens[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u, 1u};
    U32 n = 0;
    for (U32 k = 0; k != 10; ++k) {
        char d = '0';
        while (v >= tens[k]) {
            v -= tens[k];
            ++d;
        }
        if (d != '0' || n || k == 9) at[n++] = d;
    }
    at[n] = 0;
    return n;
}
bool inside(const char* path, const char* folder) { // folder/... (folder without its '/')
    U32 i = 0;
    for (; folder[i]; ++i)
        if (path[i] != folder[i]) return false;
    return path[i] == '/' && path[i + 1];
}
// ---- Bounded tree removal under tmp/, the leftover sweep, the target id and the commit
const U32 one_entry = 6 + file_client::max_name; // a file.list page of one entry
const U32 sweep_cap = 600; // calls per sweep
enum TreeStep : U32 { tree_more = 0, tree_done, tree_failed };
bool same_text(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
bool tmp_ok(const char* path) {
    return storage_server::valid_path(path) && inside(path, job_tmp) && storage_server::valid_write_path(path);
}
bool tree_begin(Tree& t, const char* folder) {
    if (!tmp_ok(folder) || !join(t.path, folder, "")) return false;
    t.root = text_bytes(t.path);
    return true;
}
// One step, depth first, the root last: a page of one entry, then its unlink, the empty folder's rmdir or
// nothing (a folder: into it). At most one change per call; only paths under tmp/.
U32 tree_change(U32 op, const char* path) {
    uint32_t error = 0;
    U32 code = enter_writes();
    if (code == P::s_ok) {
        storage_used = 1;
        code = file_client::change(op, path, error, mounted);
    }
    writes_due = 1;
    writes_ms = now();
    return code;
}
U32 tree_step(Tree& t, uint8_t* page, bool uninstall = false, U32* files = 0) { // files: one more per file unlinked
    uint32_t count = 0, more = 0, bytes = 0;
    if (file_client::list(t.path, 0, page, one_entry, count, more, bytes, mounted) != P::s_ok) return tree_failed;
    U32 n = text_bytes(t.path);
    if (!count) {
        if (tree_change(0x27u, t.path) != P::s_ok) return tree_failed; // rmdir
        if (n == t.root) return tree_done;
        while (n > t.root && t.path[n] != '/') --n;
        t.path[n] = 0;
        return tree_more;
    }
    const U32 name = page[5];
    if (!name || n + 1 + name + 1 > file_engine::max_path) return tree_failed;
    t.path[n] = '/';
    for (U32 i = 0; i != name; ++i) t.path[n + 1 + i] = char(page[6 + i]);
    t.path[n + 1 + name] = 0;
    if (uninstall) {
        if ((!inside(t.path, "/yaffs2/xy-forever") && !inside(t.path, "/fat32/xy-forever/workspaces")) ||
            !storage_server::valid_write_path(t.path))
            return tree_failed;
    } else if (!tmp_ok(t.path)) return tree_failed;
    if (page[0] == 1) return tree_more; // a folder: into it
    const U32 code = tree_change(0x25u, t.path); // unlink
    t.path[n] = 0;
    if (code == P::s_ok && files) ++*files;
    return code == P::s_ok ? tree_more : tree_failed;
}
// #418: a folder tree's files counted before it is removed (the uninstall's count: tree_step's files of these): a
// page of entries per call, into a folder as it is met; skip[d]: the entries of depth d's folder seen. tree_more,
// tree_done, or tree_failed (deeper than walk_depth, a path too long, a list refused).
const U32 walk_depth = 16;
struct Walk {
    char path[file_engine::max_path];
    U32 root, depth, files, skip[walk_depth];
};
void walk_begin(Walk& w, const char* root) {
    join(w.path, root, "");
    w.root = text_bytes(w.path);
    w.depth = w.files = w.skip[0] = 0;
}
U32 walk_step(Walk& w, uint8_t* page, U32 room) {
    uint32_t count = 0, more = 0, bytes = 0;
    if (file_client::list(w.path, w.skip[w.depth], page, room, count, more, bytes, mounted) != P::s_ok)
        return tree_failed;
    for (U32 i = 0, at = 0; i != count; ++i, at += 6 + page[at + 5]) {
        ++w.skip[w.depth];
        if (page[at] != 1) { // a file (or a link: tree_step unlinks it as one)
            ++w.files;
            continue;
        }
        const U32 n = text_bytes(w.path), name = page[at + 5];
        if (w.depth + 1 == walk_depth || n + 1 + name + 1 > file_engine::max_path) return tree_failed;
        w.path[n] = '/';
        for (U32 k = 0; k != name; ++k) w.path[n + 1 + k] = char(page[at + 6 + k]);
        w.path[n + 1 + name] = 0;
        w.skip[++w.depth] = 0;
        return tree_more;
    }
    if (more) return tree_more;
    if (!w.depth) return tree_done;
    U32 n = text_bytes(w.path);
    while (n > w.root && w.path[n] != '/') --n;
    w.path[n] = 0;
    --w.depth;
    return tree_more;
}
// #291: the boot plan's resumable work in tmp/: an import's staging pkg-r-<16 hex> (usb_service_pack_import.ipp), a
// folder; the import's progress records pkg-r-<16 hex>.p0 and .p1, files.
bool resumable(const char* name, bool folder) {
    U32 n = 0;
    while (name[n]) ++n;
    if (n != (folder ? 22u : 25u) || name[3] != '-' || name[4] != 'r' || name[5] != '-') return false;
    if (!(name[0] == 'p' && name[1] == 'k' && name[2] == 'g')) return false;
    for (U32 i = 6; i != 22; ++i)
        if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f'))) return false;
    return folder || (name[22] == '.' && name[23] == 'p' && (name[24] == '0' || name[24] == '1'));
}
// The leftover sweep: tmp/'s entries one per call; a folder named job-* (an older version's build) or pkg-* (not keep)
// is removed by tree_step, an upload's file put-* (file_engine::upload_size) unlinked. #291: the boot plan's
// resumable work (resumable()) too, unless w.resumable asks to keep it (the startup sweep while the plan is unfinished:
// plan_running, read when the first one is met). False: the sweep ended (nothing left, a failure, or sweep_cap calls).
bool sweep_step(Sweep& w, uint8_t* page) {
    if (++w.calls > sweep_cap) return false;
    if (w.removing) {
        const U32 t = tree_step(w.tree, page);
        if (t == tree_done) w.removing = 0;
        return t != tree_failed;
    }
    uint32_t count = 0, more = 0, bytes = 0;
    if (file_client::list(job_tmp, w.skip, page, one_entry, count, more, bytes, mounted) != P::s_ok || !count)
        return false;
    char path[file_engine::max_path], name[file_client::max_name + 1];
    const U32 n = page[5];
    for (U32 i = 0; i != n; ++i) name[i] = char(page[6 + i]);
    name[n] = 0;
    const bool job = page[0] == 1 && n > 4 && name[0] == 'j' && name[1] == 'o' && name[2] == 'b' && name[3] == '-';
    const bool package = page[0] == 1 && n > 4 && name[0] == 'p' && name[1] == 'k' && name[2] == 'g' && name[3] == '-';
    const bool found = resumable(name, page[0] == 1);
    if (found && w.resumable == 3) w.resumable = xy_forever::usb_service::plan_running() ? 1u : 0u; // (one read)
    const bool kept = found && w.resumable;
    if (kept) w.resumable = 2;
    uint32_t size; // #4: an upload's tmp file left behind; #291: a progress record not kept
    if (page[0] == 0 && join(path, job_tmp, "/", name) &&
        (file_engine::upload_size(path, size) || (!kept && resumable(name, false))))
        return tree_change(0x25u, path) == P::s_ok; // unlink (uploading(): never the open one)
    if ((job || package) && !kept && join(path, job_tmp, "/", name) && !same_text(path, w.keep) &&
        tree_begin(w.tree, path))
        w.removing = 1;
    else ++w.skip;
    return true;
}
void sweep_begin(Sweep& w, const char* keep, bool resumable = false) {
    w.removing = w.skip = w.calls = 0;
    w.resumable = resumable ? 3u : 0u;
    join(w.keep, keep, "");
}
// #3 (from #24): leftover tmp/job-* and pkg-* folders and (#4) tmp/put-* files (a cut cable, a power cut, a cleanup
// that failed) are removed when the USB service starts. Once the library is ready (A serves), A is asked once (a_serving), then one sweep_step per
// menu pass while nothing else uses the files (no job, upload, window close or MTP operation); the job
// slot's sweep and page are free then. A job that starts ends it. Bounded: sweep_cap calls, the first failure ends it.
volatile U32 gc_defer_ms __attribute__((section(".data"))) = 0;
volatile U32 boot_sweep __attribute__((section(".data"))) = 0; // 0 waiting, 1 running, 2 ended
// Background collection yields only between completed IO calls. Foreground
// jobs may then reuse the workspace; deletion was based on a complete snapshot.
void stop_idle_gc() {
    if (!blob_collecting) return;
    xyf::blob::Collect& g = slot().garbage;
    ContentIo io = {0};
    xyf::blob::collect_close(g, io);
    blob_collecting = 0;
    boot_sweep = 3;
    gc_defer_ms = now();
}
void boot_sweep_turn() {
    if (boot_sweep == 2) return;
    if (mounted == file_client::mounted_stale) {
        blob_collecting = 0;
        boot_sweep = 2;
        return;
    }
    if (blob_collecting) {
        JobSlot& s = slot();
        GarbageIo io;
        io.link = 0;
        const int done = xyf::blob::collect_step(s.garbage, io);
        if (done) {
            xyf::blob::collect_close(s.garbage, io);
            blob_collecting = 0;
            boot_sweep = 2;
            settle_begin();
        }
        return;
    }
    if (job_running()) {
        if (boot_sweep != 3) boot_sweep = 2;
        return;
    }
    if (closing || uploading() XYF_OR_MTP_BUSY) return;
#if defined(XYF_ONE_SESSION)
    if (!boot_sweep && xyf_boot::storage_view() != xyf::menu::storage_ready) return;
#else
    if (!boot_sweep && !read_enabled) return;
#endif
    JobSlot& s = slot();
    if (boot_sweep == 3) {
        // #291: nor while the sweep kept resumable work: an import cut between its member's rename into the blob and
        // the link back holds that blob alone
        if (journal_present || s.leftovers.resumable == 2) {
            boot_sweep = 2;
            return;
        }
        if (writes_due || !menu_link::usb_idle() || now() - rx_quiet_from < storage_server::window_settle_ms ||
            now() - gc_defer_ms < storage_server::window_settle_ms)
            return;
        if (!a_serving()) {
            boot_sweep = 2;
            return;
        }
        xyf::blob::collect_begin(s.garbage, reinterpret_cast<uint8_t*>(job_work_end - xyf::blob::index_bytes),
                                 xyf::blob::index_bytes);
        blob_collecting = 1;
        return;
    }
    if (!boot_sweep) {
        boot_sweep = a_serving() ? 1u : 2u;
        sweep_begin(s.leftovers, "", boot_sweep == 1); // #291: kept while the plan is unfinished (plan_running)
        return;
    }
    if (!sweep_step(s.leftovers, s.page)) {
        boot_sweep = 3;
        gc_defer_ms = now();
    }
}
