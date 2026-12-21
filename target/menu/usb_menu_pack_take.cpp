// XY Forever USB service (usb_menu.hpp): #424: a pack taken over.
#include "menu/usb_menu_pack_take.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_pack_members.hpp"
#include "menu/usb_menu_home.hpp"
namespace usb_service {
// #424: a pack in content/dlc/ without our records (teenage engineering's updater put it there) taken over in place,
// as the boot plan's step before turning it off (pack_plan.hpp op_take). Afterwards it is as an imported pack is:
// each file a link to its sealed blob (blobs/<sha256>, mode 0444), our records in pack-records/<id>/.
// - walk: the pack's files listed (at most xyf::manifest::max_files, paths of at most max_path bytes, as a record's
//   list holds them; a link or anything else that is no file or folder: refused, the pack left as it is).
// - each file, in turn: a file sealed already (mode 0444: linked by an earlier, cut take-over) is hashed, and when it
//   is its blob's own inode it is done. Any other is copied into a new sealed file (managed_blob_link create, put: B
//   reads the live file and writes the copy itself, hashing what it sends), which one rename makes its blob (a blob
//   there already: read back, then used, and the copy removed); then a link to the blob (stage) is renamed over the
//   live name. So at every point the live name is the pack's own file or a link to the same bytes, and the extra room
//   is one file's.
// - then the records (as an import's: xyf-pack-v1.sha256, xyf-pack.json; source left out: no .tfw), written in
//   tmp/pkg-take/record and published by one rename. Until then the pack has no records: a cut anywhere leaves it
//   working as found, and the next plan takes it over again (each linked file only read).
// The scratch folder tmp/pkg-take/ (the copy, the records) is removed first and last; the startup sweep removes it
// after a cut.
enum TakeStage : U32 { tk_sweep, tk_walk, tk_file, tk_record, tk_publish, tk_clean, tk_done };
enum TakeStep : U32 { tf_stat, tf_hash, tf_copy, tf_blob, tf_stage, tf_clear, tf_replace, tf_verify, tf_link, tf_done };
constexpr char take_scratch[] = "/yaffs2/xy-forever/tmp/pkg-take";
struct TakeJob {
    ContentIo io;
    Tree tree;
    Walk walk;
    U32 stage, step, file, count, text_used, size, device, inode;
    bool hashed, published, existed, cleared;
    char id[xpk::name_bytes];
    char live[file_engine::max_path], sealed[file_engine::max_path], partial[file_engine::max_path];
    char records[file_engine::max_path];
    pack_hash::Sha256 hash;
    uint8_t digest[32];
    uint8_t piece[ml::piece_bytes];
    uint8_t sha[xyf::manifest::max_files][32];
    uint32_t at[xyf::manifest::max_files], sizes[xyf::manifest::max_files]; // its relative path in text, its size
    uint16_t order[xyf::manifest::max_files];
    char text[xyf::manifest::max_files * (xyf::manifest::max_path + 1)];
    uint8_t list[xyf::manifest::max_files * (xyf::manifest::list_line + 1)];
};
static_assert(sizeof(TakeJob) < job_work_end - pack_import_work, "take-over workspace");
static TakeJob& take_job() { return *XYF_PTR(TakeJob*, pack_import_work); } // (no import runs meanwhile)

static void take_hex(const uint8_t* sha, char* hex) {
    for (U32 i = 0; i != 32; ++i) {
        hex[2 * i] = "0123456789abcdef"[sha[i] >> 4];
        hex[2 * i + 1] = "0123456789abcdef"[sha[i] & 15];
    }
    hex[64] = 0;
}
// The step's start: s_ok, or why not.
U32 take_start(const char* id) {
    if (!xyf::manifest::pack_name(id)) return P::s_bad_request;
    const U32 ready = file_client::mount_ready(mounted);
    if (ready) return ready;
    TakeJob& t = *new (XYF_PTR(void*, pack_import_work)) TakeJob;
    xj::copy(t.id, id);
    t.io.link = 0;
    if (!join(t.live, live_packs, "/", id) || !join(t.sealed, take_scratch, "/sealed") ||
        !join(t.records, take_scratch, "/record"))
        return P::s_bad_request;
    t.stage = tk_sweep;
    t.count = t.text_used = 0;
    if (pack_kind(t.io, "/yaffs2/xy-forever", "tmp") == 1 && pack_kind(t.io, job_tmp, "pkg-take") != -2) {
        if (!tree_begin(t.tree, take_scratch)) return P::s_bad_request;
    } else t.stage = tk_walk;
    walk_begin(t.walk, t.live);
    return P::s_ok;
}
// One entry of the pack's folders: a file noted, a folder entered. tree_more, tree_done, or tree_failed (code: why).
static U32 take_walk(TakeJob& t, U32& code) {
    Walk& w = t.walk;
    uint8_t page[one_entry];
    uint32_t count = 0, more = 0, bytes = 0;
    code = file_client::list(w.path, w.skip[w.depth], page, one_entry, count, more, bytes, mounted);
    if (code) return tree_failed;
    U32 n = xt::length(w.path);
    if (!count) {
        if (!w.depth) return tree_done;
        while (n > w.root && w.path[n] != '/') --n;
        w.path[n] = 0;
        --w.depth;
        return tree_more;
    }
    ++w.skip[w.depth];
    const U32 name = page[5];
    code = P::s_unsupported; // the pack as it is: too deep, too many files, a path too long, a link
    if (!name || n + 1 + name + 1 > file_engine::max_path) return tree_failed;
    w.path[n] = '/';
    for (U32 i = 0; i != name; ++i) w.path[n + 1 + i] = char(page[6 + i]);
    w.path[n + 1 + name] = 0;
    if (page[0] == 1) {
        if (w.depth + 1 == walk_depth) return tree_failed;
        w.skip[++w.depth] = 0;
        code = P::s_ok;
        return tree_more;
    }
    const char* relative = w.path + w.root + 1;
    const U32 length = xt::length(relative);
    if (page[0] != 0 || t.count == xyf::manifest::max_files || length > xyf::manifest::max_path) return tree_failed;
    t.at[t.count] = t.text_used;
    t.order[t.count] = uint16_t(t.count);
    for (U32 i = 0; i <= length; ++i) t.text[t.text_used++] = relative[i];
    ++t.count;
    w.path[n] = 0;
    code = P::s_ok;
    return tree_more;
}
// A request that did not reach A: nothing more is sent (ContentIo's link).
static U32 take_lost(TakeJob& t, const file_client::Reply& r) {
    t.io.fail(r);
    return P::s_link;
}
// The file's whole path (live name) into path.
static bool take_path(const TakeJob& t, U32 file, char* path) { return join(path, t.live, "/", t.text + t.at[file]); }
// The frames and the USB while a large file is read or copied (as the import's checkpoint).
static void take_turn(U32& last) {
    if (now() - last < 20) return;
    last = now();
    key_ui::job_frame();
    tick();
    pack_taking = 1; // the USB answers busy meanwhile, as during an import (usb_menu_home.cpp)
    pack_import_usb_turn();
    pack_taking = 0;
}
// Read the open fd to its end, hashing (and, copy: put to create's sealed file). s_ok and the digest in t.digest.
static U32 take_read(TakeJob& t, int fd, bool copy) {
    t.hash.reset();
    U32 total = 0, last = now();
    for (;;) {
        const file_client::Reply r = file_client::read(fd, t.piece, sizeof(t.piece));
        if (r.outcome) return take_lost(t, r);
        if (r.value < 0 || U32(r.value) > sizeof(t.piece)) return P::s_storage;
        if (!r.value) break;
        const U32 n = U32(r.value);
        total += n;
        if (!t.hash.update(t.piece, n)) return P::s_sha;
        if (copy) {
            const auto sent = file_client::put_blob_start(t.piece, n);
            if (sent.outcome) return take_lost(t, sent);
            const auto wrote = file_client::left_poll(true);
            if (wrote.outcome) return take_lost(t, wrote);
            if (wrote.value != P::s_ok || wrote.error != n) return P::s_storage;
        }
        take_turn(last);
    }
    pack_hash::Digest d;
    if (total != t.size || !t.hash.finish(d)) return P::s_sha;
    for (U32 i = 0; i != 32; ++i) t.digest[i] = d.bytes[i];
    return P::s_ok;
}
// One request (or one file read) of the current file. s_ok, or why it failed.
static U32 take_file(TakeJob& t) {
    char path[file_engine::max_path], hex[65];
    if (!take_path(t, t.file, path)) return P::s_bad_request;
    take_hex(t.sha[t.file], hex);
    switch (t.step) {
    case tf_stat: { // a file (its mode: sealed, linked before?), its size
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(path, record);
        if (r.outcome) return take_lost(t, r);
        if (r.value || (P::get32(record + 8) & 0xf000u) != 0x8000u) return P::s_storage;
        t.device = P::get32(record);
        t.inode = P::get32(record + 4);
        t.size = P::get32(record + 28);
        t.hashed = t.published = t.existed = t.cleared = false;
        t.step = (P::get32(record + 8) & 0222u) ? tf_copy : tf_hash;
        return P::s_ok;
    }
    case tf_hash: { // sealed: hashed; its blob's own inode: done
        const file_client::Reply o = file_client::open(path, 0);
        if (o.outcome) return take_lost(t, o);
        if (o.value < 0) return P::s_storage;
        const U32 code = take_read(t, int(o.value), false);
        if (t.io.close(int(o.value)) && !code) return P::s_storage;
        if (code) return code;
        for (U32 i = 0; i != 32; ++i) t.sha[t.file][i] = t.digest[i];
        t.hashed = true;
        take_hex(t.sha[t.file], hex);
        ml::blob_path(path, hex);
        xyf::managed_asset::File blob = {};
        const int there = t.io.stat_asset(path, blob);
        if (there < 0) return P::s_storage;
        if (!there && blob.device == t.device && blob.inode == t.inode) {
            t.step = tf_done;
            return P::s_ok;
        }
        t.step = tf_copy;
        return P::s_ok;
    }
    case tf_copy: { // into a new sealed file (the live file open first: A takes only its reads meanwhile)
        const file_client::Reply o = file_client::open(path, 0);
        if (o.outcome) return take_lost(t, o);
        if (o.value < 0) return P::s_storage;
        const int fd = int(o.value);
        auto opened = file_client::create_blob(t.sealed);
        if (!opened.outcome && opened.value == P::s_storage && t.io.unlink(t.sealed) == 0)
            opened = file_client::create_blob(t.sealed); // one left by a cut
        if (opened.outcome || opened.value) {
            if (opened.outcome) t.io.fail(opened);
            t.io.close(fd);
            return opened.outcome ? U32(P::s_link) : opened.value == P::s_busy ? U32(P::s_busy) : U32(P::s_storage);
        }
        U32 code = take_read(t, fd, true);
        const bool closed = !t.io.lost() && t.io.copy_blob_piece() == 1; // create's file closed (else op 9 does it)
        if (t.io.close(fd) && !code) code = P::s_storage;
        if (!closed && !code) code = P::s_storage;
        if (code) return code;
        if (t.hashed)
            for (U32 i = 0; i != 32; ++i)
                if (t.sha[t.file][i] != t.digest[i]) return P::s_sha; // it changed between two reads
        for (U32 i = 0; i != 32; ++i) t.sha[t.file][i] = t.digest[i];
        t.step = tf_blob;
        return P::s_ok;
    }
    case tf_blob: { // the copy becomes the blob, unless one is there (A refuses: the target exists)
        ml::blob_path(path, hex);
        uint32_t error = 0;
        const U32 code = file_client::rename(t.sealed, path, error, mounted);
        if (code == P::s_ok) t.published = true;
        else if (code == P::s_state && error == file_client::eexist) t.existed = true;
        else {
            if (code == P::s_link) t.io.link = 1;
            return code == P::s_link ? U32(P::s_link) : U32(P::s_storage);
        }
        t.step = tf_stage;
        return P::s_ok;
    }
    case tf_stage: { // a link to the sealed blob in the scratch folder
        ml::temporary(t.partial, t.size);
        const int status = t.io.stage_blob_link(t.partial, reinterpret_cast<const uint8_t*>(hex));
        if (status < 0 && !t.io.lost() && !t.cleared) {
            t.step = tf_clear;
            return P::s_ok;
        }
        if (status < 0 || status == 1 || (status == 2 && t.published)) return t.io.lost() ? P::s_link : P::s_state;
        t.step = status == 2 ? tf_replace : t.existed ? tf_verify : tf_link;
        return P::s_ok;
    }
    case tf_clear: // the link's scratch name taken: removed, then the link again
        if (t.io.unlink(t.partial) < 0) return P::s_storage;
        t.cleared = true;
        t.step = tf_stage;
        return P::s_ok;
    case tf_replace: // an unsealed blob (never linked): the copy replaces it
        ml::blob_path(path, hex);
        if (t.io.unlink(path) < 0) return P::s_storage;
        t.existed = false;
        t.step = tf_blob;
        return P::s_ok;
    case tf_verify: { // a blob that was there: read back before it is used
        const file_client::Reply o = file_client::open(t.partial, 0);
        if (o.outcome) return take_lost(t, o);
        if (o.value < 0) return P::s_storage;
        uint8_t want[32];
        for (U32 i = 0; i != 32; ++i) want[i] = t.sha[t.file][i];
        const U32 code = take_read(t, int(o.value), false);
        if (t.io.close(int(o.value)) && !code) return P::s_storage;
        if (code) return code;
        for (U32 i = 0; i != 32; ++i)
            if (want[i] != t.digest[i]) return P::s_sha;
        t.step = tf_link;
        return P::s_ok;
    }
    case tf_link: // over the live name (one rename: the file, or the same bytes, at every point)
        if (t.io.publish_blob_link(t.partial, path)) return t.io.lost() ? P::s_link : P::s_storage;
        if (t.existed && t.io.unlink(t.sealed) < 0) return P::s_storage; // the copy not used
        t.step = tf_done;
        return P::s_ok;
    default: return P::s_bad_request;
    }
}
// The record's list: each file's SHA-256 and path, sorted bytewise by path (as an import's).
static U32 take_list(TakeJob& t) {
    for (U32 gap = t.count >> 1; gap; gap >>= 1)
        for (U32 i = gap; i < t.count; ++i) {
            const uint16_t f = t.order[i];
            U32 at = i;
            while (at >= gap && pack_path_before(t.text + t.at[f], t.text + t.at[t.order[at - gap]])) {
                t.order[at] = t.order[at - gap];
                at -= gap;
            }
            t.order[at] = f;
        }
    U32 used = 0;
    char hex[65];
    for (U32 i = 0; i != t.count; ++i) {
        const U32 f = t.order[i];
        take_hex(t.sha[f], hex);
        for (U32 k = 0; k != 64; ++k) t.list[used++] = uint8_t(hex[k]);
        t.list[used++] = ' ';
        t.list[used++] = ' ';
        for (const char* p = t.text + t.at[f]; *p; ++p) t.list[used++] = uint8_t(*p);
        t.list[used++] = '\n';
    }
    return used;
}
static U32 take_record(TakeJob& t) {
    char path[file_engine::max_path], record[192 + 2 * file_client::max_name], hex[65];
    if (t.io.mkdir(t.records)) return t.io.lost() ? P::s_link : P::s_storage;
    if (!join(path, t.records, "/", xyf::blob::pack_refs)) return P::s_refused;
    uint32_t written = 0, crc = 0;
    const U32 size_list = take_list(t);
    const U32 refs =
        file_client::write_file(path, t.list, size_list, xyf::crc::update(0, t.list, size_list), written, crc, mounted);
    if (refs) return refs;
    U32 bytes = 0;
    for (U32 f = 0; f != t.count; ++f) bytes += t.sizes[f];
    pack_hash::Sha256 h; // the record's sha256: its list's (a pack taken over has no .tfw digest)
    pack_hash::Digest d;
    if (!h.update(t.list, size_list) || !h.finish(d)) return P::s_sha;
    take_hex(d.bytes, hex);
    if (!join(path, t.records, "/", sp::record_name)) return P::s_refused;
    xyf_core::json::Writer w;
    w.begin(record, sizeof(record), xyf_core::json::pack_schema);
    w.text("sha256", hex);
    w.text("runs_on", "official");
    w.number("bytes", bytes);
    w.number("files", t.count);
    const U32 size = w.end();
    if (!size) return P::s_refused;
    const auto out = reinterpret_cast<const uint8_t*>(record);
    return file_client::write_file(path, out, size, xyf::crc::update(0, out, size), written, crc, mounted);
}
// The records published by one rename (records there already without a usable record: moved aside first).
static U32 take_publish(TakeJob& t) {
    char records[file_engine::max_path], stale[file_engine::max_path];
    if (!join(records, xyf::blob::pack_records, "/", t.id) || !join(stale, take_scratch, "/stale")) return P::s_refused;
    const int root = pack_kind(t.io, "/yaffs2/xy-forever", "pack-records");
    if (root != 1 && root != -2) return root == -1 ? P::s_storage : P::s_refused;
    if (root == -2 && t.io.mkdir(xyf::blob::pack_records)) return P::s_storage;
    const int old = root == 1 ? pack_kind(t.io, xyf::blob::pack_records, t.id) : -2;
    if (old != 1 && old != -2) return old == -1 ? P::s_storage : P::s_state;
    if ((old == 1 && t.io.rename(records, stale)) || t.io.rename(t.records, records)) return P::s_storage;
    return P::s_ok;
}
// One pass (pack_job_pump): steps for a slice. s_busy: more to do; s_ok: done; else why it stopped.
U32 take_pump(PackJob& j) {
    TakeJob& t = take_job();
    if (closing || file_client::left_out()) return P::s_busy;
    const U32 window = enter_writes();
    if (window) return window == P::s_busy ? P::s_busy : window;
    writes_due = storage_used = 1;
    writes_ms = now();
    const U32 start = now();
    U32 code = P::s_ok;
    do {
        uint8_t page[one_entry];
        switch (t.stage) {
        case tk_sweep: { // a cut take-over's scratch
            const U32 s = tree_step(t.tree, page);
            if (s == tree_failed) code = P::s_storage;
            else if (s == tree_done) t.stage = tk_walk;
            break;
        }
        case tk_walk: {
            const U32 s = take_walk(t, code);
            if (s == tree_done) {
                if (pack_kind(t.io, "/yaffs2/xy-forever", "tmp") == -2 && t.io.mkdir(job_tmp)) code = P::s_storage;
                else if (pack_kind(t.io, "/yaffs2/xy-forever", "blobs") == -2 && t.io.mkdir(xyf::blob::root))
                    code = P::s_storage;
                else if (t.io.mkdir(take_scratch)) code = P::s_storage;
                if (code) break;
                t.file = 0;
                t.step = tf_stat;
                j.files = t.count;
                t.stage = tk_file;
            }
            break;
        }
        case tk_file:
            if (t.file == t.count) {
                t.stage = tk_record;
                break;
            }
            code = take_file(t);
            if (!code && t.step == tf_done) {
                t.sizes[t.file] = t.size;
                ++t.file;
                j.removed = t.file; // the files taken over (the step's count)
                t.step = tf_stat;
            }
            break;
        case tk_record:
            code = take_record(t);
            t.stage = tk_publish;
            break;
        case tk_publish:
            code = take_publish(t);
            if (!code && !tree_begin(t.tree, take_scratch)) code = P::s_bad_request;
            t.stage = tk_clean;
            break;
        case tk_clean: {
            const U32 s = tree_step(t.tree, page);
            if (s == tree_failed) code = P::s_storage;
            else if (s == tree_done) t.stage = tk_done;
            break;
        }
        default: break;
        }
    } while (!code && t.stage != tk_done && now() - start < job_slice_ms);
    if (code == P::s_storage && t.io.lost()) code = P::s_link;
    if (code && code != P::s_busy) { // where it stopped: the stage, the file's step, why; the file (or folder)
        char at[12], file[12];
        at[decimal_text(at, t.stage << 16 | t.step << 8 | code)] = 0;
        file[decimal_text(file, t.file)] = 0;
        menu_log_event("take: stopped at", at, t.stage == tk_walk ? t.walk.path : file);
    }
    if (code) return code;
    return t.stage == tk_done ? U32(P::s_ok) : U32(P::s_busy);
}
}
