// Part of usb_service.cpp, included there after usb_service_pack_import.ipp: not compiled alone.
// #290: the boot plan's pack steps (xyf_pack_plan.hpp), run by xyf_mods_io's converge sequence. pack_scan reads what
// is on the device (bounded requests, at most max_packs packs); pack_job_start starts one step as a job of the menu
// loop (its own job id: job.status answers it while it is the latest job). The steps:
// - import: the .tfw imported (usb_service_pack_import.ipp: its records name it, source=), then linked when asked,
//   then the .tfw deleted from the inbox. A cut before the delete leaves the .tfw, which the menu removes (#425).
// - link, unlink: the folder moved between xy-forever/packs/ and content/dlc/ (pack_import_toggle).
// - delete: an archive's .tfw unlinked; a pack's folder, then its records, renamed into tmp/pkg-v1-delete-<n>
//   (each rename is atomic: a cut leaves the pack whole, or gone with its scratch for the startup sweep), then those
//   trees removed. The records last: until they go, the pack's blobs stay reachable.
// - delete of a firmware (k_library: a library entry marked on the Firmware page): its files counted (the step's
//   count), then its folder renamed into tmp/pkg-v1-delete-<n> and removed as a pack's. Never OP-XY 1.2.1 or the default.
// - collect: the blob collector (xyf_blob_gc.hpp) run to its end in the foreground, in slices of job_slice_ms: the
//   deleted packs' space freed.
// - take (#424): a pack in content/dlc without our records made ours in place (usb_service_pack_take.ipp), before its
//   unlink. A delete of such a pack deletes it as it is (its folder from content/dlc, no records).
#if defined(XYF_TFW_CHECK)
namespace xpk = xyf::packs;
const U32 pack_error = 15, pack_phase_done = 8, pack_phase_failed = 9; // as a content switch's e_content, phases
enum PackJobStage : U32 {
    pj_idle = 0,
    pj_import,
    pj_link,
    pj_tfw,
    pj_count,
    pj_move,
    pj_tree,
    pj_collect,
    pj_ended,
    pj_take
};
struct PackJob {
    U32 id, op, link, stage, enable, error, code, started_ms, ended_ms, moved;
    U32 files, removed; // #418: the step's count: the pack's files (its record's; 1: unknown), the ones deleted
    char name[xpk::name_bytes], folder[xpk::name_bytes];
    char from[2][file_engine::max_path], to[2][file_engine::max_path];
    union {
        Tree tree;
        Walk walk; // a firmware's files counted (pj_count), before its tree goes (pj_tree)
    };
};
PackJob pack_job __attribute__((section(".data"))) = {};
const U32 pack_retry_ms = 30000; // a busy window (a close still out) is waited for this long

bool pack_job_latest() { return pack_job.id && pack_job.id == job_counter; }
bool pack_job_running() { return pack_job.stage != pj_idle && pack_job.stage != pj_ended; }
void pack_job_end(U32 error, U32 code) {
    pack_job.error = error;
    pack_job.code = code;
    pack_job.stage = pj_ended;
    pack_job.ended_ms = now();
    pack_holding = 0;
}
// The record of pack id (xyf-pack.json, schema xy-forever.pack): its "runs_on" is "official", and its "source" into
// source; (#292) its "bytes" into bytes, (#418) its "files" into files (0 unknown).
bool pack_record_read(const char* id, char* source, uint8_t& runs, U32* bytes = 0, U32* files = 0) {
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
void pack_add(xpk::Actual& a, uint8_t kind, const char* id, const char* source, uint8_t runs) {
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
// What is on the device: the inbox's .tfw files (an official firmware's by its header), the retained and the enabled
// packs that have our records, the enabled ones without (k_foreign: installed some other way). s_ok, or the status of the request that failed; s_busy: not read to the end yet, call
// again (the next pass) with the same a. #410, #416: each folder is read once, in order, through one open folder (a
// request an entry), for at most pack_scan_ms per call, so the menu loop runs meanwhile (the Content page shows itself
// at once, reading). A scan left between calls keeps its open folder while A's handles last (file_client::mount_epoch:
// an op 8 or 9 ends them; it starts again then); a call for another a starts again too, the open folder closed.
struct PackScan {
    xpk::Actual* into; // the scan's (0: none running)
    U32 root, epoch; // root: the folder being read (0 the inbox, 1 retained, 2 enabled packs)
    uint32_t dir; // its open folder (0: not open yet)
};
PackScan pack_scanning __attribute__((section(".data"))) = {};
const U32 pack_scan_ms = 8;
// One entry of folder root: the inbox's .tfw (its header read), or a pack folder (with our record, or live without).
void pack_scan_entry(xpk::Actual& a, U32 root, const char* name, uint32_t kind) {
    char source[xpk::name_bytes], path[file_engine::max_path];
    if (!root) {
        if (kind != 0 || !pack_import_name(name) || text_bytes(name) >= xpk::name_bytes) return;
        uint8_t head[0x48];
        uint32_t got = 0;
        if (!join(path, inbox_packs, "/", name)) return;
        if (file_client::read_file(path, 0, true, head, sizeof(head), got, mounted) != P::s_ok) got = 0;
        pack_add(a, xpk::tfw_kind(head, got), name, "", 0);
        return;
    }
    uint8_t runs = 0;
    if (kind != 1 || text_bytes(name) >= xpk::name_bytes) return;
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
        a.count = a.overflow = 0;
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
#include "usb_service_pack_take.ipp"
// The step: op (xpk::Op) of pack p; link: an import then links it. s_ok started; s_busy: ask again; else refused.
U32 pack_job_start(U32 op, const xpk::Pack& p, U32 link) {
    if (pack_job_running() || closing) return P::s_busy;
    // A still XY Forever, as at every job's start (after a catalog fetch file_client's claim asks A back: #281)
    if (!a_serving()) return P::s_link;
    PackJob& j = pack_job;
    j.op = op;
    j.link = link;
    j.error = j.code = j.moved = j.removed = 0;
    j.files = 1;
    xj::copy(j.name, p.id);
    xj::copy(j.folder, p.kind == xpk::k_archive ? "" : p.id);
    if (op == xpk::op_import) {
        const U32 code = pack_import_start(p.id);
        if (code) return code;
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
    } else if (op == xpk::op_delete && p.kind == xpk::k_archive) {
        j.stage = pj_tfw;
        pack_holding = 1;
    } else if (op == xpk::op_delete && p.kind == xpk::k_library) {
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        if (xpk::same(p.id, "opxy-121") || !c ||
            (c->default_index < c->count && xpk::same(c->items[c->default_index].id, p.id)))
            return P::s_state; // never OP-XY 1.2.1 or the default (the menu refuses them first)
        const U32 ready = file_client::mount_ready(mounted);
        if (ready) return ready;
        j.files = 0; // counted first (pj_count): "0 of ..." until then
        char suffix[16];
        suffix[decimal_text(suffix, now())] = 0;
        if (!join(j.from[0], "/yaffs2/xy-forever/firmware", "/", p.id) ||
            !join(j.to[0], job_tmp, "/pkg-v1-delete-", suffix))
            return P::s_bad_request;
        j.from[1][0] = j.to[1][0] = 0;
        // #508: also remove this firmware's parked workspace folder on /fat32 if it is not the active workspace.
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
        char suffix[16];
        suffix[decimal_text(suffix, now())] = 0;
        if (!join(j.from[0], p.kind == xpk::k_retained ? kept_packs : live_packs, "/", p.id) ||
            !join(j.from[1], xyf::blob::pack_records, "/", p.id) ||
            !join(j.to[0], job_tmp, "/pkg-v1-delete-", suffix) || !join(j.to[1], j.to[0], "-records"))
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
        xyf::blob::collect_begin(slot().garbage, reinterpret_cast<uint8_t*>(job_work_end - xyf::blob::index_bytes),
                                 xyf::blob::index_bytes);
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
        if (pack_import_phase != pack_done && import_job().installed) { // its folder is in content/dlc already:
            xj::copy(j.folder, import_job().layout.folder); // #470: its name saved on becomes the folder's (pe_rename)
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
            if (!j.to[j.moved][0]) { // #508: parked workspace on /fat32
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
        j.moved = 0;
        j.stage = pj_tree;
        if (!j.to[0][0] || !tree_begin(j.tree, j.to[0])) j.moved = 1;
        if (j.moved == 1 && (!j.to[1][0] || !tree_begin(j.tree, j.to[1]))) j.moved = 2;
        return;
    }
    case pj_tree: { // the trees removed: a step per pass
        if (j.moved == 2) {
            settle_begin();
            return pack_job_end(0, 0);
        }
        if (closing) return;
        uint8_t page[one_entry];
        const U32 t = tree_step(j.tree, page, false, &j.removed);
        if (t == tree_failed) return pack_job_end(pack_error, P::s_storage);
        if (t == tree_done && ++j.moved == 1 && (!j.to[1][0] || !tree_begin(j.tree, j.to[1]))) j.moved = 2;
        return;
    }
    case pj_take: {
        const U32 code = take_pump(j);
        if (code == P::s_busy) return;
        settle_begin();
        return pack_job_end(code ? pack_error : 0u, code);
    }
    case pj_collect: { // as boot_sweep_turn's collection, its bounded steps in a slice per pass (#375)
        if (closing) return;
        GarbageIo io;
        io.link = 0;
        xyf::blob::Collect& g = slot().garbage;
        const U32 start = now();
        int done = 0;
        do done = xyf::blob::collect_step(g, io);
        while (!done && now() - start < job_slice_ms);
        if (!done) return;
        xyf::blob::collect_close(g, io);
        settle_begin();
        return pack_job_end(done < 0 ? pack_error : 0u, done < 0 ? U32(P::s_storage) : g.removed);
    }
    default: return;
    }
}
// job.status of the pack step (want: its id, or 0): phase 4 (content) while it runs, then done (8) or failed (9);
// done and total: the import's files; steps: the members an import extracted this run (#413); detail: the pack.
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
                            importing ? pack_import_count() : 0u, // #413: its files, extracted and linked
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
#endif
