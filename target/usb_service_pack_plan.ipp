// Part of usb_service.cpp, included there after usb_service_pack_import.ipp: not compiled alone.
// #290: the boot plan's pack steps (xyf_pack_plan.hpp), run by xyf_mods_io's converge sequence. pack_scan reads what
// is on the device (bounded requests, at most max_packs packs); pack_job_start starts one step as a job of the menu
// loop (its own job id: job.status answers it while it is the latest job). The steps:
// - import: the .tfw imported (usb_service_pack_import.ipp: its records name it, source=), then linked when asked,
//   then the .tfw deleted from the inbox. A cut before the delete leaves the .tfw, which the next plan removes.
// - link, unlink: the folder moved between xy-forever/packs/ and content/dlc/ (pack_import_toggle).
// - delete: an archive's .tfw unlinked; a pack's folder, then its records, renamed into tmp/pkg-v1-delete-<n>
//   (each rename is atomic: a cut leaves the pack whole, or gone with its scratch for the startup sweep), then those
//   trees removed. The records last: until they go, the pack's blobs stay reachable.
// - collect: the blob collector (xyf_blob_gc.hpp) run to its end in the foreground, in slices of job_slice_ms: the
//   deleted packs' space freed.
#if defined(XYF_TFW_CHECK)
namespace xpk = xyf::packs;
const U32 pack_error = 15, pack_phase_done = 8, pack_phase_failed = 9; // as a content switch's e_content, phases
enum PackJobStage : U32 { pj_idle = 0, pj_import, pj_link, pj_tfw, pj_move, pj_tree, pj_collect, pj_ended };
struct PackJob {
    U32 id, op, link, stage, enable, error, code, started_ms, ended_ms, moved;
    char name[xpk::name_bytes], folder[xpk::name_bytes];
    char from[2][file_engine::max_path], to[2][file_engine::max_path];
    Tree tree;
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
// One name of a folder's listing (index), its kind; 1 found, 0 the end, -1 a failure.
int pack_entry(ContentIo& io, const char* folder, U32 index, char* name, uint32_t& kind) {
    return io.list_one(folder, index, name, kind);
}
// The record of pack id: runs_on=official, and its source= into source; (#292) its bytes= into bytes (0 unknown).
bool pack_record_read(const char* id, char* source, uint8_t& runs, U32* bytes = 0) {
    char path[file_engine::max_path];
    uint8_t record[96 + file_client::max_name + 32];
    uint32_t size = 0;
    source[0] = 0;
    runs = 0;
    if (!join(path, xyf::blob::pack_records, "/", id) || !join(path, path, "/", sp::record_name)) return false;
    if (file_client::read_file(path, 0, false, record, sizeof(record) - 1, size, mounted) != P::s_ok) return false;
    const char* text = reinterpret_cast<const char*>(record);
    uint32_t n = 0;
    if (const char* v = xyf::config::value(text, size, "source", n)) {
        if (n >= xpk::name_bytes) n = 0;
        for (uint32_t i = 0; i != n; ++i) source[i] = v[i];
        source[n] = 0;
    }
    const char* r = xyf::config::value(text, size, "runs_on", n);
    runs = r && n == 8 && xyf::config::same_n(r, "official", 8) ? 1 : 0;
    if (bytes) {
        *bytes = 0;
        const char* b = xyf::config::value(text, size, "bytes", n);
        for (uint32_t i = 0; b && i != n && n <= 10 && b[i] >= '0' && b[i] <= '9'; ++i)
            *bytes = *bytes * 10u + U32(b[i] - '0');
    }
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
// packs that have our records. s_ok, or the status of the request that failed.
U32 pack_scan(xpk::Actual& a) {
    a.count = a.overflow = 0;
    if (!a_serving()) return P::s_link;
    const U32 ready = file_client::mount_ready(mounted);
    if (ready) return ready;
    ContentIo io = {};
    char name[file_client::max_name + 1], source[xpk::name_bytes], path[file_engine::max_path];
    uint32_t kind = 0;
    for (U32 i = 0;; ++i) { // the inbox
        const int found = pack_entry(io, inbox_packs, i, name, kind);
        if (found < 0) return io.lost() ? P::s_link : P::s_storage;
        if (!found) break;
        if (kind != 0 || !pack_import_name(name) || text_bytes(name) >= xpk::name_bytes) continue;
        uint8_t head[0x48];
        uint32_t got = 0;
        if (!join(path, inbox_packs, "/", name)) continue;
        if (file_client::read_file(path, 0, true, head, sizeof(head), got, mounted) != P::s_ok) got = 0;
        pack_add(a, xpk::tfw_kind(head, got), name, "", 0);
    }
    const char* const roots[2] = {kept_packs, live_packs};
    for (U32 r = 0; r != 2; ++r)
        for (U32 i = 0;; ++i) {
            const int found = pack_entry(io, roots[r], i, name, kind);
            if (found < 0) return io.lost() ? P::s_link : P::s_storage;
            if (!found) break;
            uint8_t runs = 0;
            if (kind != 1 || text_bytes(name) >= xpk::name_bytes || !pack_record_read(name, source, runs)) continue;
            pack_add(a, r ? xpk::k_enabled : xpk::k_retained, name, source, runs);
        }
    return P::s_ok;
}
// The step: op (xpk::Op) of pack p; link: an import then links it. s_ok started; s_busy: ask again; else refused.
U32 pack_job_start(U32 op, const xpk::Pack& p, U32 link) {
    if (pack_job_running() || closing) return P::s_busy;
    // A still XY Forever, as at every job's start (after a catalog fetch file_client's claim asks A back: #281)
    if (!a_serving()) return P::s_link;
    PackJob& j = pack_job;
    j.op = op;
    j.link = link;
    j.error = j.code = j.moved = 0;
    xj::copy(j.name, p.id);
    xj::copy(j.folder, p.kind == xpk::k_archive ? "" : p.id);
    if (op == xpk::op_import) {
        const U32 code = pack_import_start(p.id);
        if (code) return code;
        j.stage = pj_import;
    } else if (op == xpk::op_link || op == xpk::op_unlink) {
        j.enable = op == xpk::op_link ? 1 : 0;
        j.stage = pj_link;
    } else if (op == xpk::op_delete && p.kind == xpk::k_archive) {
        j.stage = pj_tfw;
        pack_holding = 1;
    } else if (op == xpk::op_delete) {
        char suffix[16];
        suffix[decimal_text(suffix, now())] = 0;
        if (!join(j.from[0], p.kind == xpk::k_enabled ? live_packs : kept_packs, "/", p.id) ||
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
        const U32 t = tree_step(j.tree, page);
        if (t == tree_failed) return pack_job_end(pack_error, P::s_storage);
        if (t == tree_done && ++j.moved == 1 && (!j.to[1][0] || !tree_begin(j.tree, j.to[1]))) j.moved = 2;
        return;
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
// done and total: the import's files; detail: the pack.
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
                            importing ? pack_import_done : 0u,
                            importing ? pack_import_total : 0u,
                            j.error,
                            j.code,
                            (ended ? j.ended_ms : now()) - j.started_ms,
                            j.stage,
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
