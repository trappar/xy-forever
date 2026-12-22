// XY Forever USB service (usb_menu.hpp): a sound pack's import: its members, blobs, records and publish; the toggle.
#include "menu/usb_menu_pack_members.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_recovery.hpp"
#include "content/stock_recovery.hpp"
namespace usb_service {
static U32 pack_import_member(PackImportJob& j) {
    const auto& member = j.entries[j.member++];
    if (sp::same(member.name, sp::marker)) return P::s_ok;
    if (member.directory) {
        if (sp::archive_parent(member.name) || !member.name[j.layout.relative_at]) return P::s_ok;
        char folder[file_engine::max_path];
        if (!join(folder, j.staging, "/", member.name + j.layout.relative_at)) return P::s_refused;
        for (char* p = folder + xt::length(j.staging) + 1; *p; ++p) {
            if (*p != '/') continue;
            *p = 0;
            if (j.io.mkdir(folder)) return j.io.lost() ? P::s_link : P::s_storage;
            *p = '/';
        }
        return P::s_ok;
    }
    // The member goes straight into a sealed file (mode 0444) that B writes itself, hashing what it sends: the blob
    // phase then publishes that file as the blob, with no copy and no read-back.
    char path[file_engine::max_path];
    if (!join(path, j.staging, "/", member.name + j.layout.relative_at)) return P::s_refused;
    auto opened = file_client::create_blob(path);
    if (!opened.outcome && opened.value == P::s_storage && file_client::make_folders(path, mounted) == P::s_ok)
        opened = file_client::create_blob(path); // its folders first (mkdir -p), as open_write
    // resumed, a member past the progress record may be there (a new sealed file is never an existing one)
    if (j.resumed && !opened.outcome && opened.value == P::s_storage && j.io.unlink(path) == 0)
        opened = file_client::create_blob(path);
    if (opened.outcome || opened.value) {
        if (opened.outcome) j.io.fail(opened);
        const U32 why = opened.outcome ? 0x8000u | opened.outcome : 0x4000u | (opened.value & 0xfffu);
        return pack_fail(U32(ps_extract) << 8 | site_open, (j.member - 1) << 16 | why,
                         opened.outcome == file_client::link ? P::s_link :
                         opened.value == P::s_busy           ? P::s_busy :
                                                               P::s_storage);
    }
    j.writing = true;
    j.hash.reset();
    ++pack_import_members;
    zip::Extraction result;
    const auto status = zip::extract(j.archive, j.member - 1, j.inflate, {&j, pack_import_sink}, result, &j.work);
    if (status != zip::Status::ok)
        pack_fail(U32(ps_extract) << 8 | site_extract, (j.member - 1) << 16 | U32(status), 0);
    const bool closed = pack_import_close(j);
    if (!closed)
        return pack_fail(U32(ps_extract) << 8 | site_close, (j.member - 1) << 16 | (j.io.lost() ? 0x8000u : 0u),
                         P::s_storage);
    // A damaged member belongs to the pack. A failed write or read is a storage error.
    if (status != zip::Status::ok)
        return status == zip::Status::cancelled                         ? P::s_cancelled :
               status == zip::Status::checksum                          ? P::s_crc :
               status == zip::Status::sink || status == zip::Status::io ? P::s_storage :
                                                                          P::s_image;
    pack_hash::Digest digest;
    if (!j.hash.finish(digest)) return P::s_sha;
    uint8_t* const line = j.references[j.refs];
    j.ref_members[j.refs] = uint16_t(j.member - 1);
    j.ref_order[j.refs] = uint16_t(j.refs);
    ++j.refs;
    for (U32 i = 0; i != 32; ++i) {
        line[2 * i] = "0123456789abcdef"[digest.bytes[i] >> 4];
        line[2 * i + 1] = "0123456789abcdef"[digest.bytes[i] & 15];
    }
    return P::s_ok;
}
// Publish and link the verified members only after closing the TFW reader. Each member is already a sealed file
// (mode 0444, written by B and hashed as it went): it becomes its blob by one rename, unless the blob is there.
// a new blob takes one request (adopt: the rename, then the link at the member's name). A blob that was there, a
// resume, or a path with no room for the hash takes the steps one by one: the rename, the link under a scratch name,
// its rename over the member's name. The scratch name is removed first only when A refuses the link (one left by an
// import cut short).
static U32 pack_import_begin_blobs(PackImportJob& j) {
    if (const U32 closed = j.source.close()) return closed;
    const int kind = pack_kind(j.io, "/yaffs2/xy-forever", "blobs");
    if (kind != 1 && kind != -2) return P::s_refused;
    if (kind == -2 && j.io.mkdir(xyf::blob::root)) return P::s_storage;
    j.member = 0;
    j.blob_step = pb_try;
    return P::s_ok;
}

static U32 pack_import_blob(PackImportJob& j) {
    const auto& member = j.entries[j.member];
    if (member.directory || sp::same(member.name, sp::marker)) {
        ++j.member;
        return P::s_ok;
    }
    const uint8_t* const expected = j.references[pack_import_done];
    char path[file_engine::max_path], file[file_engine::max_path];
    if (!join(file, j.staging, "/", member.name + j.layout.relative_at)) return P::s_refused;
    switch (j.blob_step) {
    case pb_try: { // the member's file becomes the blob, unless one is there (A refuses: the target exists)
        ml::blob_path(path, reinterpret_cast<const char*>(expected));
        if (j.resumed) { // members a pause or a cut left linked to their blobs (one inode) are done
            xyf::managed_asset::File own = {}, blob = {};
            const int mine = j.io.stat_asset(file, own), there = j.io.stat_asset(path, blob);
            if (mine < 0 || there < 0) break;
            if (!mine && !there && xyf::managed_asset::same_file(own, blob)) {
                ++j.member;
                ++pack_import_done;
                return P::s_ok;
            }
            j.resumed = false; // the first one not done: every later one is as the extraction left it
            if (mine == 1) { // renamed into its blob, not linked back yet: the link (the blob read back first)
                if (there == 1) return P::s_state; // its blob gone too (a collection between): imported again
                j.blob_step = pb_stage;
                return P::s_ok;
            }
        }
        char frame[file_engine::max_path];
        if (ml::encode_adopt(file, expected, frame)) { // the blob and its link in one request
            const file_client::Reply r = file_client::adopt_blob(file, expected);
            if (r.outcome) {
                j.io.fail(r);
                break;
            }
            if (r.value == P::s_ok) {
                ++j.member;
                ++pack_import_done;
                return P::s_ok;
            }
            if (r.value != P::s_state) break;
            j.blob_step = pb_stage; // its blob is there
            return P::s_ok;
        }
        uint32_t error = 0;
        const U32 code = file_client::rename(file, path, error, mounted);
        if (code == P::s_ok) j.published = true;
        else if (code != P::s_state || error != file_client::eexist) {
            if (code == P::s_link) j.io.link = 1;
            break;
        }
        j.blob_step = pb_stage;
        return P::s_ok;
    }
    case pb_stage: {
        // A link to the sealed blob in the scratch folder (stage: 0); no blob yet (1); an unsealed one (2).
        ml::temporary(j.partial, member.size);
        const int status = j.io.stage_blob_link(j.partial, expected);
        if (status < 0 && !j.io.lost() && !j.cleared) {
            j.blob_step = pb_clear;
            return P::s_ok;
        }
        if (status < 0 || (j.published && status)) break;
        j.blob_step = status == 1 ? pb_publish : status == 2 ? pb_replace : j.published ? pb_link : pb_open;
        return P::s_ok;
    }
    case pb_clear: // the link's scratch name taken: removed, then the link again
        if (j.io.unlink(j.partial) < 0) break;
        j.cleared = true;
        j.blob_step = pb_stage;
        return P::s_ok;
    case pb_replace: // an unsealed blob (never linked): this member's file replaces it
        ml::blob_path(path, reinterpret_cast<const char*>(expected));
        if (j.io.unlink(path) < 0) break;
        j.blob_step = pb_publish;
        return P::s_ok;
    case pb_publish:
        ml::blob_path(path, reinterpret_cast<const char*>(expected));
        if (j.io.rename(file, path)) break;
        j.published = true;
        j.blob_step = pb_stage;
        return P::s_ok;
    case pb_open: // a blob that was there: read it back before linking it
        j.fd = j.io.open(j.partial, false);
        if (j.fd < 0) break;
        j.hash.reset();
        j.verified_bytes = 0;
        j.blob_step = pb_read;
        return P::s_ok;
    case pb_read: {
        const auto read = file_client::read(j.fd, j.pending, sizeof(j.pending));
        if (read.outcome) {
            j.io.fail(read);
            break;
        }
        if (read.value < 0 || U32(read.value) > member.size - j.verified_bytes) break;
        if (read.value) {
            j.verified_bytes += U32(read.value);
            return j.hash.update(j.pending, U32(read.value)) ? P::s_ok : P::s_sha;
        }
        if (j.io.close(j.fd)) break;
        j.fd = -1;
        pack_hash::Digest digest;
        if (j.verified_bytes != member.size || !j.hash.finish(digest)) return P::s_sha;
        for (U32 i = 0; i != 32; ++i) {
            const char* const hex = "0123456789abcdef";
            if (hex[digest.bytes[i] >> 4] != expected[2 * i] || hex[digest.bytes[i] & 15] != expected[2 * i + 1])
                return P::s_sha;
        }
        j.blob_step = pb_link;
        return P::s_ok;
    }
    case pb_link: // over this member's own file when the blob was there
        if (j.io.publish_blob_link(j.partial, file)) break;
        j.partial[0] = 0;
        j.published = j.cleared = false;
        ++j.member;
        ++pack_import_done;
        j.blob_step = pb_try;
        return P::s_ok;
    }
    return j.io.lost() ? P::s_link : P::s_storage;
}

static const char* pack_import_relative(const PackImportJob& j, U32 ref) {
    return j.entries[j.ref_members[ref]].name + j.layout.relative_at;
}

bool pack_path_before(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a < *b;
}

static U32 pack_import_refs(PackImportJob& j) {
    // Shell sort keeps the archive table intact. References use the same path
    // ordering and line format as firmware asset lists.
    for (U32 gap = j.refs >> 1; gap; gap >>= 1) {
        for (U32 i = gap; i < j.refs; ++i) {
            const uint16_t ref = j.ref_order[i];
            const char* const path = pack_import_relative(j, ref);
            U32 at = i;
            while (at >= gap && pack_path_before(path, pack_import_relative(j, j.ref_order[at - gap]))) {
                j.ref_order[at] = j.ref_order[at - gap];
                at -= gap;
            }
            j.ref_order[at] = ref;
        }
    }
    U32 used = 0;
    for (U32 i = 0; i != j.refs; ++i) {
        const U32 ref = j.ref_order[i];
        for (uint8_t c : j.references[ref]) j.ref_text[used++] = c;
        j.ref_text[used++] = ' ';
        j.ref_text[used++] = ' ';
        for (const char* p = pack_import_relative(j, ref); *p; ++p) j.ref_text[used++] = uint8_t(*p);
        j.ref_text[used++] = '\n';
    }
    return used;
}

#include "menu/usb_menu_firmware_import.ipp"
#include "menu/usb_menu_tfw_plan.ipp"

// The records go to their own scratch folder, published beside (never in) the pack folder: the OS reads that one.
static U32 pack_import_record(PackImportJob& j) {
    char path[file_engine::max_path], record[192 + 2 * file_client::max_name];
    if (j.io.mkdir(j.records)) return j.io.lost() ? P::s_link : P::s_storage;
    j.recorded = true;
    if (!join(path, j.records, "/", xyf::blob::pack_refs)) return P::s_refused;
    uint32_t written = 0, crc = 0;
    const U32 size_refs = pack_import_refs(j);
    const U32 refs = file_client::write_file(path, j.ref_text, size_refs, xyf::crc::update(0, j.ref_text, size_refs),
                                             written, crc, mounted);
    if (refs) return refs;
    if (!join(path, j.records, "/", sp::record_name)) return P::s_refused;
    const auto& digest = j.source.identity();
    char hex[65];
    for (U32 i = 0; i != 32; ++i) {
        hex[2 * i] = "0123456789abcdef"[digest.bytes[i] >> 4];
        hex[2 * i + 1] = "0123456789abcdef"[digest.bytes[i] & 15];
    }
    hex[64] = 0;
    xyf_core::json::Writer w;
    w.begin(record, sizeof(record), xyf_core::json::pack_schema);
    w.text("sha256", hex);
    w.text("source", j.source_name);
    w.text("runs_on", "official");
    w.number("bytes", j.layout.bytes); // its unpacked size, for the Content page's disk figure
    w.number("files", j.layout.files); // its files, the count turning it on, off or deleting it shows
    const U32 size = w.end();
    if (!size) return P::s_refused;
    const auto bytes = reinterpret_cast<const uint8_t*>(record);
    return file_client::write_file(path, bytes, size, xyf::crc::update(0, bytes, size), written, crc, mounted);
}

// The records first, by one rename of their folder (records left by an import cut short are moved aside into tmp/,
// which the startup sweep empties), then the pack by one rename: a cut between the two leaves records without their
// pack, which nothing lists and the next import of the pack replaces.
static U32 pack_import_publish(PackImportJob& j) {
    char records[file_engine::max_path], stale[file_engine::max_path];
    if (!join(records, xyf::blob::pack_records, "/", j.layout.folder) || !join(stale, j.staging, "-stale"))
        return P::s_refused;
    const int root = pack_kind(j.io, "/yaffs2/xy-forever", "pack-records");
    if (root != 1 && root != -2) return root == -1 ? P::s_storage : P::s_refused;
    if (root == -2 && j.io.mkdir(xyf::blob::pack_records)) return P::s_storage;
    const int old = root == 1 ? pack_kind(j.io, xyf::blob::pack_records, j.layout.folder) : -2;
    if (old != 1 && old != -2) return old == -1 ? P::s_storage : P::s_state;
    if ((old == 1 && j.io.rename(records, stale)) || j.io.rename(j.records, records)) return P::s_storage;
    j.recorded = false;
    if (j.io.rename(j.staging, j.target)) return P::s_storage;
    j.created = false;
    return P::s_ok;
}

static U32 pack_import_member_index(const PackImportJob& j) { return j.member << 16 | U32(j.blob_step); }
// the import's count, as the progress screen (its bar, percent and "X of Y") and job.status show it: its files,
// each seven eighths done when extracted (its reference: a resumed import's too) and whole when linked (dc, 1 816
// files: extracting took 345 s, linking 63 s; eighths: no division on B), so it rises from the first member to the
// end with no pause at the total while linking runs. Before, it read 0 until linking began while the bar moved by time.
U32 pack_import_count() {
    if (!pack_import_active) return pack_import_done;
    const PackImportJob& j = import_job();
    const bool linking = j.step >= ps_blob_begin && j.step != ps_list;
    const U32 extracted = linking ? pack_import_total : j.refs;
    const U32 linked = j.step == ps_blobs ? pack_import_done : linking && j.step > ps_blobs ? pack_import_total : 0u;
    return (extracted * 7 + linked) >> 3;
}

static void pack_import_step(PackImportJob& j);
// One pass of the menu loop's: the job's steps, then the menu loop (loop while extracting) until the next one.
void pack_import_pump() {
    if (!pack_import_active) return;
    auto& j = import_job();
    XYF_LAP(lap_pack_import);
    const U32 was = U32(j.step);
    pack_import_step(j);
    XYF_LAP_AT(lap_pack_step, was); // the import's step
}
static void pack_import_step(PackImportJob& j) {
    if (j.step == ps_close) {
        if (closing) return;
        if (mounted == file_client::mounted_stale && !pack_import_error) pack_import_error = P::s_link;
        pack_import_phase = pack_import_error ? pack_failed : pack_done;
        if (j.peek && !j.plan) {
            pack_peek.status = pack_import_error;
            pack_peek.done = 1;
        }
        pack_import_active = 0;
        return;
    }
    if (j.step == ps_cleanup) {
        if (closing) return;
        if (j.partial[0]) {
            tree_change(0x25u, j.partial);
            j.partial[0] = 0;
        }
        const U32 result = tree_step(j.tree, j.pending);
        if (result == tree_done && j.recorded && tree_begin(j.tree, j.records)) j.recorded = false; // then the records'
        else if (result != tree_more) {
            if (result == tree_done) pack_progress_remove(j); // nothing left to resume
            settle_begin();
            j.step = ps_close;
        }
        return;
    }
    // a pause takes effect between two members (a member being extracted stops at its next checkpoint and is
    // extracted again at the resume), never inside one member's blob steps; the members done so far are recorded.
    if (j.cancelled && (!j.pause || j.step != ps_blobs || j.blob_step == pb_try)) {
        if (j.pause && !j.firmware.id[0] && j.step == ps_extract && j.member != j.batch_from && !j.io.lost())
            pack_progress_write(j);
        pack_import_end(j, P::s_cancelled);
        return;
    }
    U32 code = P::s_ok;
    const ImportStep was = j.step;
    switch (j.step) {
    case ps_admit:
        code = pack_import_admit(j);
        j.step = j.peek ? ps_list : ps_window;
        break;
    case ps_list: {
        bool listed = false;
        code = pack_import_list(j, listed);
        if (listed && !code) {
            pack_peek_take(j);
            pack_import_end(j, P::s_ok);
            return;
        }
        j.source.settle(); // the read-ahead collected before the menu loop runs (as ps_extract)
        break;
    }
    case ps_plan:
        plan_code = code = firmware_plan(j);
        pack_import_end(j, code);
        return;
    case ps_window:
        code = pack_import_window(j);
        j.step = ps_extract;
        break;
    case ps_extract: {
        // members for a slice per pass, as the blobs below (a large one takes its time: its checkpoints turn
        // USB); the source's read-ahead is collected before the menu loop runs.
        const U32 start = now();
        do {
            if (j.member == j.archive.count) j.step = ps_blob_begin;
            else if (!(code = j.firmware.id[0] ? firmware_member(j) :
                                                 pack_import_member(j))) { // the progress record at its points
                j.batch_bytes += j.entries[j.member - 1].size;
                if (!j.firmware.id[0] &&
                    (j.batch_bytes >= progress_bytes || j.member - j.batch_from >= progress_members))
                    code = pack_progress_write(j);
            }
        } while (!code && j.step == ps_extract && now() - start < job_slice_ms && !j.cancelled);
        if (code == P::s_cancelled && j.pause) { // stopped inside a member: it is extracted again
            --j.member;
            code = P::s_ok;
        }
        if (!code && !j.firmware.id[0] && j.step == ps_blob_begin && j.member != j.batch_from)
            code = pack_progress_write(j); // all of them
        j.source.settle();
        break;
    }
    case ps_blob_begin:
        if (j.firmware.id[0]) {
            code = j.source.close();
            j.step = ps_record;
            break;
        }
        code = pack_import_begin_blobs(j);
        j.step = ps_blobs;
        break;
    case ps_blobs: {
        // One step is one request (a link, a rename, or a read of a blob that was there): steps for a slice per pass,
        // as the mod job does, instead of one step per menu loop pass. USB and the menu still run between slices.
        const U32 start = now();
        do {
            if (j.member == j.archive.count) j.step = ps_record;
            else code = pack_import_blob(j);
        } while (!code && j.step == ps_blobs && now() - start < job_slice_ms &&
                 !(j.cancelled && j.blob_step == pb_try));
        break;
    }
    case ps_record:
        code = j.firmware.id[0] ? firmware_record(j) : pack_import_record(j);
        if (j.installed) { // a firmware's duplicate: nothing to publish
            if (!code) code = firmware_baseline(j);
            code = firmware_repaired(j, code);
            if (!code && !(code = pack_progress_remove(j))) {
                if (j.io.rmdir(j.staging)) code = P::s_storage;
                else j.created = false;
            }
            pack_import_end(j, code);
            return;
        }
        j.step = ps_publish;
        break;
    case ps_publish:
        if (j.firmware.id[0]) {
            if (j.repair) {
                if ((code = firmware_repaired(j, code))) break;
                if (j.io.rmdir(j.staging)) code = P::s_storage;
                else j.created = false;
                // a cut can have left an intact entry with the previous baseline
                if (!code && !xt::same(j.source_name, sr::upload)) code = firmware_baseline(j);
            } else {
                // The baseline before the entry: after a cut it says that what differed is kept, and which files are 1.2.1's.
                if (xt::same(j.firmware.id, "opxy-121") && !(code = firmware_keep_edits(j)))
                    code = firmware_baseline(j);
                if (!code && ((j.replace && firmware_retire(j)) || j.io.rename(j.staging, j.target)))
                    code = P::s_storage;
                if (!code) j.created = false;
                if (!code) code = firmware_repaired(j, code);
            }
        } else code = pack_import_publish(j);
        if (code == P::s_storage && j.io.lost()) code = P::s_link;
        if (!code) {
            pack_progress_remove(j); // published: a leftover record would only wait for the sweep
            pack_import_end(j, P::s_ok);
            return;
        }
        break;
    default: return;
    }
    if (code) {
        if (was == ps_extract || was == ps_record) code = firmware_repaired(j, code);
        pack_fail(U32(was) << 8, pack_import_member_index(j), code);
        pack_import_end(j, code);
    }
}

// The boot plan's link and unlink step: the pack's folder moved between xy-forever/packs and content/dlc.
U32 pack_import_toggle(const char* name, bool enable) {
    if (!xyf::manifest::pack_name(name)) return P::s_bad_request;
    stop_idle_gc();
    if (rehearsal_active() || job_running() || recovery_pending || closing || file_client::left_out() ||
        uploading() XYF_OR_MTP_BUSY)
        return P::s_busy;
    if (!a_serving()) return P::s_link;
    ContentIo io = {};
    if (pack_kind(io, "/yaffs2", "xy-forever") != 1 || pack_kind(io, "/yaffs2", "content") != 1) return P::s_refused;
    const int kept = pack_kind(io, "/yaffs2/xy-forever", "packs");
    const int live = pack_kind(io, "/yaffs2/content", "dlc");
    const int from_kind = enable ? kept : live, to_kind = enable ? live : kept;
    const char* from_root = enable ? kept_packs : live_packs;
    const char* to_root = enable ? live_packs : kept_packs;
    char from[file_engine::max_path], to[file_engine::max_path], path[file_engine::max_path];
    char records[file_engine::max_path];
    if (!join(records, xyf::blob::pack_records, "/", name)) return P::s_refused;
    if (from_kind != 1 || pack_kind(io, from_root, name) != 1 || !join(from, from_root, "/", name) ||
        pack_kind(io, "/yaffs2/xy-forever", "pack-records") != 1 || pack_kind(io, xyf::blob::pack_records, name) != 1 ||
        pack_kind(io, records, sp::record_name) != 0)
        return P::s_not_found;
    if (!join(path, records, "/", sp::record_name) || !join(to, to_root, "/", name)) return P::s_refused;
    { // the record: a pack record with its SHA-256 (64 hex)
        namespace json = xyf_core::json;
        char record[192 + 2 * file_client::max_name];
        uint32_t size = 0;
        const U32 read = file_client::read_file(path, 0, false, reinterpret_cast<uint8_t*>(record), sizeof(record) - 1,
                                                size, mounted);
        if (read) return read;
        json_t pool[json::small_count];
        const json::Document d = json::parse_in_place(record, size, pool, json::small_count, json::pack_schema);
        const char* sha = d.status == json::ok ? json::text_field(d.root, "sha256", 64) : 0;
        U32 n = 0;
        while (sha && ((sha[n] >= '0' && sha[n] <= '9') || (sha[n] >= 'a' && sha[n] <= 'f'))) ++n;
        if (n != 64 || sha[n]) return P::s_unsupported;
    }

    // an imported pack is enabled on any official base (untested there: the menu and packs list say so);
    // disabling it from the menu recovers.
    if (to_kind != -2 && (to_kind != 1 || pack_kind(io, to_root, name) != -2)) return P::s_state;
    const U32 window = enter_writes();
    if (window) return window;
    writes_due = storage_used = 1;
    writes_ms = now();
    const bool ok = (to_kind != -2 || io.mkdir(to_root) == 0) && io.rename(from, to) == 0;
    settle_job();
    return ok ? P::s_ok : io.lost() ? P::s_link : P::s_storage;
}
}
