// XY Forever USB service (usb_menu.hpp): the boot plan's pack steps.
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_content.hpp"
#include "content/prune.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_pack_members.hpp"
#include "menu/usb_menu_pack_take.hpp"
namespace usb_service {
// the boot plan's pack steps (pack_plan.hpp), run by xyf_mods_io's converge sequence. pack_scan reads what
// is on the device (bounded requests, at most max_packs packs); pack_job_start starts one step as a job of the menu
// loop (its own job id: job.status answers it while it is the latest job). The steps:
// - import: the .tfw imported (usb_menu_pack_import.cpp: its records name it, source=), then linked when asked,
//   then the .tfw deleted from the inbox. A cut before the delete leaves the .tfw, which the menu removes.
// - link, unlink: the folder moved between xy-forever/packs/ and content/dlc/ (pack_import_toggle).
// - delete: an archive's .tfw unlinked; a pack's folder, then its records, renamed into tmp/pkg-v1-delete-<n>
//   (each rename is atomic: a cut leaves the pack whole, or gone with its scratch for the startup sweep), then those
//   trees removed. The records last: until they go, the pack's blobs stay reachable. A cut or a failure between the
//   two renames leaves the records: the next plan finds them by the delete mark (pack_records_left).
// - delete of a firmware (k_library: a library entry marked on the Firmware page): its files counted (the step's
//   count), then its folder renamed into tmp/pkg-v1-delete-<n> and removed as a pack's. Never OP-XY 1.2.1 or the default.
// - collect: the blob collector (blob_gc.hpp) run to its end in the foreground, in slices of job_slice_ms: the
//   deleted packs' space freed.
// - link set on a pack's delete: only the renames; the idle menu does the rest (usb_menu_job_slot.cpp, cleanup_due).
//   Set on a collect: that rest now, the blobs, then the folders.
// - take: a pack in content/dlc without our records made ours in place (usb_menu_pack_take.cpp), before its
//   unlink. A delete of such a pack deletes it as it is (its folder from content/dlc, no records).

// Above the previous job's status (still read by the menu log), below the 4 MiB hash index.
static inline xc::Job& prune_job() { return *XYF_PTR(xc::Job*, pack_import_work); }
PackJob pack_job XYF_DATA = {};
const U32 pack_retry_ms = 30000;
bool pack_job_running() { return pack_job.stage != pj_idle && pack_job.stage != pj_ended; }
void pack_job_end(U32 error, U32 code) {
    pack_job.error = error;
    pack_job.code = code;
    pack_job.stage = pj_ended;
    pack_job.ended_ms = now();
    pack_holding = 0;
}
// The record of pack id (xyf-pack.json, schema xy-forever.pack): its "runs_on" is "official", and its "source" into
// source; its "bytes" into bytes, its "files" into files (0 unknown).
bool pack_record_read(const char* id, char* source, uint8_t& runs, U32* bytes, U32* files) {
    namespace json = xyf_core::json;
    char path[file_engine::max_path];
    uint8_t record[192 + file_client::max_name];
    uint32_t size = 0;
    source[0] = 0;
    runs = 0;
    if (!join(path, xyf::blob::pack_records, "/", id) || !join(path, path, "/", sp::record_name)) return false;
    if (file_client::read_file(path, 0, false, record, sizeof(record) - 1, size, mounted) != P::s_ok) return false;
    json_t pool[json::small_count];
    const json::Document d =
        json::parse_in_place(reinterpret_cast<char*>(record), size, pool, json::small_count, json::pack_schema);
    if (d.status != json::ok) return true;
    if (const char* v = json::text_field(d.root, "source", xpk::name_bytes - 1))
        for (uint32_t i = 0; (source[i] = v[i]); ++i) {}
    runs = json::same(json::text_field(d.root, "runs_on"), "official") ? 1 : 0;
    uint32_t size_ = 0;
    if (bytes) *bytes = json::unsigned_value(json::get(d.root, "bytes"), size_) ? U32(size_) : 0u;
    if (files) *files = json::unsigned_value(json::get(d.root, "files"), size_) ? U32(size_) : 0u;
    return true;
}
U32 ContentIo::pack_files(const char* id) {
    char source[xpk::name_bytes];
    uint8_t runs = 0;
    U32 files = 0;
    return !link && pack_record_read(id, source, runs, 0, &files) ? files : 0u;
}
static void pack_add(xpk::Actual& a, uint8_t kind, const char* id, const char* source, uint8_t runs) {
    if (a.count == xpk::max_packs) {
        a.overflow = 1;
        return;
    }
    xpk::Pack& p = a.packs[a.count++];
    p.kind = kind;
    p.runs_official = runs;
    U32 i = 0;
    for (; id[i] && i + 1 < xpk::name_bytes; ++i) p.id[i] = id[i];
    p.id[i] = 0;
    for (i = 0; source[i] && i + 1 < xpk::name_bytes; ++i) p.source[i] = source[i];
    p.source[i] = 0;
}
PackScan pack_scanning XYF_DATA = {};
const U32 pack_scan_ms = 8;
// One entry of folder root: the inbox's .tfw (its header read), or a pack folder (with our record, or live without).
static void pack_scan_entry(xpk::Actual& a, U32 root, const char* name, uint32_t kind) {
    char source[xpk::name_bytes], path[file_engine::max_path];
    if (!root) {
        if (kind != 0 || !pack_import_name(name) || xt::length(name) >= xpk::name_bytes) return;
        uint8_t head[0x48];
        uint32_t got = 0;
        if (!join(path, inbox_packs, "/", name)) return;
        if (file_client::read_file(path, 0, true, head, sizeof(head), got, mounted) != P::s_ok) got = 0;
        xyf::firmware_inbox::Preview preview;
        if (xyf::firmware_inbox::preview(head, got, preview)) {
            if (a.firmware_count == xpk::max_firmware) a.overflow = 1;
            else {
                xpk::Pack& p = a.firmware[a.firmware_count++];
                p.kind = xpk::k_firmware;
                p.runs_official = 0;
                xj::copy(p.id, name);
                xj::copy(p.source, preview.id);
            }
        } else pack_add(a, xpk::k_archive, name, "", 0);
        return;
    }
    uint8_t runs = 0;
    if (kind != 1 || xt::length(name) >= xpk::name_bytes) return;
    if (pack_record_read(name, source, runs))
        pack_add(a, root == 2 ? xpk::k_enabled : xpk::k_retained, name, source, runs);
    else if (root == 2) pack_add(a, xpk::k_foreign, name, "", 1);
}
// A scan left between calls ended, its open folder closed (its next call starts again from the top).
void pack_scan_end() {
    PackScan& s = pack_scanning;
    ContentIo io = {};
    if (s.into && s.dir && s.epoch == file_client::mount_epoch() && mounted == 1) io.close_dir(s.dir);
    s.into = 0;
    s.dir = 0;
}
U32 pack_scan(xpk::Actual& a) {
    PackScan& s = pack_scanning;
    if (s.into && (s.into != &a || s.epoch != file_client::mount_epoch()))
        pack_scan_end(); // another's, or A's handles ended
    ContentIo io = {};
    if (!s.into) {
        a.count = a.overflow = a.firmware_count = 0;
        if (!a_serving()) return P::s_link;
        const U32 ready = file_client::mount_ready(mounted);
        if (ready) return ready;
        s.into = &a;
        s.root = 0;
        s.dir = 0;
        s.epoch = file_client::mount_epoch();
    }
    const char* const roots[3] = {inbox_packs, kept_packs, live_packs};
    char name[file_client::max_name + 1];
    const U32 start = now();
    U32 code = P::s_busy;
    while (code == P::s_busy) {
        if (s.root == 3) code = P::s_ok;
        else if (!s.dir) {
            const int opened = io.open_dir(roots[s.root], s.dir);
            if (opened < 0) code = io.lost() ? P::s_link : P::s_storage;
            else if (!opened) ++s.root; // absent: no packs there
        } else {
            uint32_t kind = 0;
            const int found = io.read_dir(s.dir, name, kind);
            if (found < 0) code = io.lost() ? P::s_link : P::s_storage;
            else if (found) pack_scan_entry(a, s.root, name, kind);
            else {
                const uint32_t dir = s.dir;
                s.dir = 0;
                if (io.close_dir(dir) < 0) code = io.lost() ? P::s_link : P::s_storage;
                else ++s.root;
            }
        }
        if (code == P::s_busy && now() - start >= pack_scan_ms) break;
    }
    if (code == P::s_busy) s.epoch = file_client::mount_epoch(); // (a record read may mount)
    else {
        if (s.dir && !io.lost()) io.close_dir(s.dir);
        s.into = 0;
        s.dir = 0;
    }
    return code;
}
// The step: op (xpk::Op) of pack p; link: an import then links it. s_ok started; s_busy: ask again; else refused.
U32 pack_job_start(U32 op, const xpk::Pack& p, U32 link) {
    if (pack_job_running() || closing) return P::s_busy;
    // A still XY Forever, as at every job's start (after a catalog fetch file_client's claim asks A back)
    if (!a_serving()) return P::s_link;
    PackJob& j = pack_job;
    j.op = op;
    j.link = link;
    j.error = j.code = j.moved = j.removed = j.later = j.sweep = 0;
    j.files = 1;
    xj::copy(j.name, p.id);
    xj::copy(j.folder, p.kind == xpk::k_archive || p.kind == xpk::k_firmware ? "" : p.id);
    if (op == xpk::op_import) {
        const U32 code = pack_import_start(p.id, false, p.kind == xpk::k_firmware ? p.source : nullptr);
        if (code && (p.kind != xpk::k_firmware || code == P::s_busy || code == P::s_link)) return code;
        if (code) { // refused before it opened (cut short): a failed step, which the plan may pass over
            j.id = ++job_counter;
            j.started_ms = now();
            pack_job_end(pack_error, code);
            return P::s_ok;
        }
        j.stage = pj_import;
    } else if (op == xpk::op_take) {
        if (job_running() || closing) return P::s_busy;
        const U32 code = take_start(p.id);
        if (code) return code;
        j.files = 0; // known once its folders are read
        j.stage = pj_take;
        pack_holding = 1;
    } else if (op == xpk::op_link || op == xpk::op_unlink) {
        char source[xpk::name_bytes];
        uint8_t runs = 0;
        U32 files = 0;
        pack_record_read(p.id, source, runs, 0, &files);
        if (files) j.files = files;
        j.enable = op == xpk::op_link ? 1 : 0;
        j.stage = pj_link;
    } else if (op == xpk::op_delete && (p.kind == xpk::k_archive || p.kind == xpk::k_firmware)) {
        j.stage = pj_tfw;
        pack_holding = 1;
    } else if (op == xpk::op_delete && p.kind == xpk::k_library) {
        if (!xyf::store::valid_id(p.id)) return P::s_bad_request;
        j.files = 0; // counted first (pj_count): "0 of ..." until then
        const U32 named = gone_path(j.to[0]);
        if (named) return named;
        if (!join(j.from[0], "/yaffs2/xy-forever/firmware", "/", p.id)) return P::s_bad_request;
        j.from[1][0] = j.to[1][0] = 0;
        // also remove this firmware's parked workspace folder on /fat32 if it is not the active workspace.
        // Kept with empty j.to[1] so pj_move erases it directly on /fat32 (no cross-volume rename to /yaffs2 tmp/).
        if (!workspace_is_active(p.id)) {
            if (!join(j.from[1], xyf::workspace::parked_root, "/", p.id)) j.from[1][0] = 0;
        }
        walk_begin(j.walk, j.from[0]);
        j.stage = pj_count;
        pack_holding = 1;
    } else if (op == xpk::op_delete) {
        char source[xpk::name_bytes];
        uint8_t runs = 0;
        U32 files = 0;
        pack_record_read(p.id, source, runs, 0, &files);
        j.files = files + 2; // its files, then its records (the refs, the record)
        j.later = link != 0;
        if (j.later) j.files = 1; // its folder's rename
        const U32 named = gone_path(j.to[0]);
        if (named) return named;
        if (!join(j.from[0], p.kind == xpk::k_retained ? kept_packs : live_packs, "/", p.id) ||
            !join(j.from[1], xyf::blob::pack_records, "/", p.id) || !join(j.to[1], j.to[0], "-records"))
            return P::s_bad_request;
        j.stage = pj_move;
        pack_holding = 1;
    } else if (op == xpk::op_collect) {
        if (job_running() || closing) return P::s_busy;
        const U32 ready = file_client::mount_ready(mounted); // journal_kept's stat reads (op 8 first)
        if (ready) return ready;
        if (journal_kept()) { // a content journal suspends every blob deletion: nothing to free now
            j.id = ++job_counter;
            j.started_ms = now();
            pack_job_end(0, 0);
            return P::s_ok;
        }
        stop_idle_gc();
        j.sweep = link && cleanup_due;
        if (j.sweep && cleanup_blocked()) return P::s_state; // (asked only without a paused import)
        if (j.sweep) boot_sweep = 2;
        xyf::blob::collect_begin(slot().garbage, XYF_PTR(uint8_t*, job_work_end - xyf::blob::index_bytes),
                                 xyf::blob::index_bytes);
        const U32 work = pack_import_work + sizeof(xc::Job);
        static_assert(work + xc::prune_bytes <= job_work_end - xyf::blob::index_bytes, "disjoint collector slots");
        xc::prune_begin(prune_job(), XYF_PTR(uint8_t*, work));
        pack_holding = 1; // not blob_collecting: the idle collector's own turn and USB's stop leave it alone
        j.stage = pj_collect;
    } else return P::s_bad_request;
    j.id = ++job_counter;
    j.started_ms = now();
    return P::s_ok;
}
// One pass of the step (home_pump, every menu-loop pass).
void pack_job_pump() {
    PackJob& j = pack_job;
    switch (j.stage) {
    case pj_import:
        if (pack_import_active) return;
        if (import_job().firmware.id[0]) {
            if (pack_import_phase != pack_done) return pack_job_end(pack_error, pack_import_error);
            j.stage = pj_tfw;
            pack_holding = 1;
            return;
        }
        if (pack_import_phase != pack_done && import_job().installed) { // its folder is in content/dlc already:
            xj::copy(j.folder, import_job().layout.folder); // its name saved on becomes the folder's (pe_rename)
            j.stage = pj_tfw; // installed, its .tfw used up, nothing else
            pack_holding = 1;
            return;
        }
        if (pack_import_phase != pack_done) return pack_job_end(pack_error, pack_import_error);
        xj::copy(j.folder, import_job().layout.folder);
        j.enable = 1;
        j.stage = j.link ? pj_link : pj_tfw;
        if (!j.link) pack_holding = 1;
        return;
    case pj_link: {
        const U32 code = pack_import_toggle(j.folder, j.enable != 0);
        if (code == P::s_busy && now() - j.started_ms < pack_retry_ms) return;
        if (code) return pack_job_end(pack_error, code);
        if (j.op != xpk::op_import) return pack_job_end(0, 0);
        j.stage = pj_tfw;
        pack_holding = 1;
        return;
    }
    case pj_tfw: { // the .tfw out of the inbox (imported, or deleted)
        if (closing || file_client::left_out()) return;
        char path[file_engine::max_path];
        if (!join(path, inbox_packs, "/", j.name)) return pack_job_end(pack_error, P::s_bad_request);
        const U32 code = tree_change(0x25u, path); // unlink
        settle_begin();
        return code ? pack_job_end(pack_error, code) : pack_job_end(0, 0);
    }
    case pj_count: { // a firmware's files, as the uninstall counts them; unreadable: 1 (its folder gone after a cut)
        if (closing) return;
        uint8_t page[one_entry];
        const U32 start = now();
        U32 t = tree_more;
        do t = walk_step(j.walk, page, one_entry);
        while (t == tree_more && now() - start < job_slice_ms);
        if (t == tree_more) return;
        j.files = t == tree_done && j.walk.files ? j.walk.files : 1u;
        j.stage = pj_move;
        return;
    }
    case pj_move: { // the folder, then its records, into tmp/ (each one rename)
        if (closing || file_client::left_out()) return;
        const U32 window = enter_writes();
        if (window == P::s_busy) return;
        if (window) return pack_job_end(pack_error, window);
        writes_due = storage_used = 1;
        writes_ms = now();
        ContentIo io = {};
        const int tmp = pack_kind(io, "/yaffs2/xy-forever", "tmp");
        if (tmp == -2 && io.mkdir(job_tmp)) return pack_job_end(pack_error, P::s_storage);
        for (; j.moved != 2; ++j.moved) {
            if (!j.from[j.moved][0]) { // a firmware: no records
                j.to[j.moved][0] = 0;
                continue;
            }
            if (!j.to[j.moved][0]) { // parked workspace on /fat32
                if (!workspace_remove_parked(io, j.name)) return pack_job_end(pack_error, P::s_link);
                continue;
            }
            uint8_t record[file_client::record_bytes];
            const file_client::Reply r = file_client::stat(j.from[j.moved], record);
            if (r.outcome) return pack_job_end(pack_error, P::s_link);
            if (r.value && r.error == file_client::enoent) { // gone already (a cut after its rename)
                j.to[j.moved][0] = 0;
                continue;
            }
            if (io.rename(j.from[j.moved], j.to[j.moved])) return pack_job_end(pack_error, P::s_storage);
        }
        if (j.later) { // the idle menu removes them (boot_sweep_turn)
            cleanup_later();
            settle_job();
            return pack_job_end(0, 0);
        }
        j.moved = 0;
        j.stage = pj_tree;
        if (!j.to[0][0] || !tree_begin(j.tree, j.to[0])) j.moved = 1;
        if (j.moved == 1 && (!j.to[1][0] || !tree_begin(j.tree, j.to[1]))) j.moved = 2;
        return;
    }
    case pj_tree: { // the trees removed: a slice per pass
        if (j.moved == 2) {
            settle_job();
            return pack_job_end(0, 0);
        }
        if (closing) return;
        const U32 start = now();
        do { // slot().page: only the sweep uses it too, never while a job runs
            const U32 t = tree_step(j.tree, slot().page, false, &j.removed, read_range_max);
            if (t == tree_failed) return pack_job_end(pack_error, P::s_storage);
            if (t == tree_done && ++j.moved == 1 && (!j.to[1][0] || !tree_begin(j.tree, j.to[1]))) j.moved = 2;
        } while (j.moved != 2 && now() - start < job_slice_ms);
        return;
    }
    case pj_take: {
        const U32 code = take_pump(j);
        if (code == P::s_busy) return;
        settle_begin();
        return pack_job_end(code ? pack_error : 0u, code);
    }
    case pj_collect: { // as boot_sweep_turn's collection, its bounded steps in a slice per pass
        if (closing) return;
        GarbageIo io;
        io.link = 0;
        xyf::blob::Collect& g = slot().garbage;
        const U32 start = now();
        int done = 0;
        do {
            if (g.stage == 7 && !g.pruned) {
                const int r = xc::prune_step(prune_job(), g, io);
                if (r < 0) done = -1;
                else if (r > 0) g.pruned = true;
            } else done = xyf::blob::collect_step(g, io);
        } while (!done && now() - start < job_slice_ms);
        if (!done) return;
        xyf::blob::collect_close(g, io);
        if (done < 0 && j.sweep) cleanup_fail();
        if (done > 0 && j.sweep) {
            deleted_sweep_begin(&j.removed);
            j.stage = pj_sweep;
            return;
        }
        settle_job();
        return pack_job_end(done < 0 ? pack_error : 0u, done < 0 ? U32(P::s_storage) : g.removed);
    }
    case pj_sweep: { // the deleted packs' folders (cleanup_due), as the idle menu's
        if (closing) return;
        const U32 start = now();
        U32 t;
        do t = deleted_sweep_step();
        while (t == tree_more && now() - start < job_slice_ms);
        if (t == tree_more) return;
        if (t == tree_done) cleanup_due = cleanup_ask = 0;
        else cleanup_fail();
        settle_job();
        return pack_job_end(t == tree_done ? 0u : pack_error,
                            t == tree_done ? slot().garbage.removed : U32(P::s_storage));
    }
    default: return;
    }
}
// job.status of the pack step (want: its id, or 0): phase 4 (content) while it runs, then done (8) or failed (9);
// done and total: the import's files; steps: the members an import extracted this run; detail: the pack.
void pack_job_status(uint8_t seq, U32 want) {
    PackJob& j = pack_job;
    uint8_t* p = files;
    const U32 code = want && want != j.id ? P::s_not_found : P::s_ok;
    P::put32(p, code);
    if (code != P::s_ok) {
        result.last_status = code;
        send(P::t_job_status, seq, p, 4);
        return;
    }
    const bool ended = j.stage == pj_ended;
    const bool importing = j.stage == pj_import;
    const U32 values[11] = {j.id,
                            ended ? (j.error ? pack_phase_failed : pack_phase_done) : 4u,
                            importing ? pack_import_count() : 0u, // its files, extracted and linked
                            importing ? pack_import_total : 0u,
                            j.error,
                            j.code,
                            (ended ? j.ended_ms : now()) - j.started_ms,
                            j.op == xpk::op_import ? pack_import_members : 0u,
                            0,
                            0,
                            0};
    for (U32 i = 0; i != 11; ++i) P::put32(p + 4 + 4 * i, values[i]);
    for (U32 i = 0; i != 32; ++i) p[48 + i] = 0;
    const char* detail = j.folder[0] ? j.folder : j.name;
    for (U32 i = 0; i != 31 && detail[i]; ++i) p[48 + i] = uint8_t(detail[i]);
    result.last_status = code;
    job_status_send(seq, p);
}
}
