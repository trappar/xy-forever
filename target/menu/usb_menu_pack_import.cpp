// XY Forever USB service (usb_menu.hpp): a sound pack's import: the job, its listing, admission, progress and window.
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_entry.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_reports.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_home.hpp"
namespace usb_service {
// B owns the file session until the pack is published or scratch cleanup ends.

// The record: version=1, sha256= the header's ciphertext digest, then source= the .tfw it was imported from
// and runs_on= the bases it runs on (official: every official firmware, as teenage engineering's sound packs), then
// bytes= its unpacked size (every member's), which the Content page's disk figure counts.
volatile U32 pack_import_phase XYF_DATA = pack_idle;
U32 pack_import_done XYF_DATA = 0;
U32 pack_import_total XYF_DATA = 0;
U32 pack_import_error XYF_DATA = 0;
U32 pack_import_members XYF_DATA = 0;
static U32 pack_import_site XYF_DATA = 0;
static U32 pack_import_detail XYF_DATA = 0;
U32 pack_fail(U32 site, U32 detail, U32 code) {
    if (!pack_import_site) {
        pack_import_site = site;
        pack_import_detail = detail;
    }
    return code;
}

static_assert(sizeof(PackImportJob) < job_work_end - pack_import_work, "pack import workspace");

static bool pack_send(PackImportJob& j);
bool pack_import_checkpoint(void* context) {
    auto& j = *static_cast<PackImportJob*>(context);
    key_ui::job_frame(); // a large member keeps the progress screen moving (a plan's import)
    tick();
    if (j.writing) {
        if (j.queued && file_client::left_ready() && !pack_send(j)) j.write_failed = true;
        if (!j.write_failed) j.source.prefetch();
    }
    const U32 t = now();
    if (t - j.last_usb >= 20) {
        j.last_usb = t;
        pack_import_usb_turn();
    }
    return !j.cancelled;
}

// The archive's reads: decrypted.
static bool pack_import_read(void* context, U32 offset, xyf_core::Byte* out, U32 count) {
    auto& j = *static_cast<PackImportJob*>(context);
    return j.plain.read(j.plain.context, offset, out, count);
}

bool pack_import_name(const char* name) { return xyf::firmware_inbox::archive_name(name); }

// Literal directory entries, with the already checked parent. stat follows links.
int pack_kind(ContentIo& io, const char* parent, const char* wanted) {
    if (io.lost()) return -1;
    uint8_t page[1024];
    U32 skip = 0;
    while (skip < 65536u) {
        uint32_t count = 0, more = 0, bytes = 0;
        const U32 code = file_client::list(parent, skip, page, sizeof(page), count, more, bytes, mounted);
        if (code == P::s_not_found) return -2;
        if (code != P::s_ok) {
            if (code == P::s_link) io.link = 1;
            return -1;
        }
        for (U32 at = 0; at < bytes;) {
            const U32 size = page[at + 5];
            const char* name = reinterpret_cast<const char*>(page + at + 6);
            U32 i = 0;
            while (i < size && name[i] == wanted[i]) ++i;
            if (i == size && !wanted[i]) return page[at];
            at += 6 + size;
        }
        if (!more) return -2;
        if (!count) return -1;
        skip += count;
        tick();
    }
    return -1;
}
PackPeek pack_peek XYF_DATA = {};
void pack_peek_take(PackImportJob& j) {
    namespace pk = xyf::packs;
    U32 f = 0;
    for (; j.layout.folder[f] && f + 1 < sizeof(pack_peek.folder); ++f) pack_peek.folder[f] = j.layout.folder[f];
    pack_peek.folder[f] = 0;
    const char* text = reinterpret_cast<const char*>(j.manifest.text);
    if (!pk::manifest_text(text, j.manifest.bytes, "name", pack_peek.name, sizeof(pack_peek.name)) ||
        !pack_peek.name[0]) { // its folder (cut)
        U32 n = 0;
        for (; j.layout.folder[n] && n + 1 < sizeof(pack_peek.name); ++n) pack_peek.name[n] = j.layout.folder[n];
        pack_peek.name[n] = 0;
    }
    pk::manifest_text(text, j.manifest.bytes, "version", pack_peek.version, sizeof(pack_peek.version));
    pk::manifest_text(text, j.manifest.bytes, "author", pack_peek.author, sizeof(pack_peek.author));
    pack_peek.bytes = j.layout.bytes;
}
void pack_import_begun() {
    pack_import_active = 1;
    pack_import_phase = pack_opening;
    pack_import_done = pack_import_total = pack_import_error = pack_import_site = pack_import_detail = 0;
    pack_import_members = 0;
}
// Whether an import, a peek or a plan can begin now.
U32 pack_import_free() {
    stop_idle_gc();
    if (rehearsal_active() || job_running() || recovery_pending || closing || file_client::left_out() ||
        uploading() XYF_OR_MTP_BUSY)
        return P::s_busy;
    if (writes_due) {
        settle_begin();
        return P::s_busy;
    }
    if (!a_serving()) return P::s_link;
    return file_client::mount_ready(mounted);
}
U32 pack_import_start(const char* name, bool peek, const char* firmware_id) {
    if (!pack_import_name(name)) return P::s_bad_request;
    const U32 ready = pack_import_free();
    if (ready) return ready;
    auto& j = *new (XYF_PTR(void*, pack_import_work)) PackImportJob;
    char path[file_engine::max_path];
    const int store = pack_kind(j.io, "/yaffs2", "xy-forever");
    if (store != 1) return store == -1 ? P::s_storage : P::s_refused;
    const int inbox = pack_kind(j.io, "/yaffs2/xy-forever", "inbox");
    if (inbox != 1) return inbox == -1 ? P::s_storage : P::s_state;
    const int kind = pack_kind(j.io, inbox_packs, name);
    if (kind == -2) return P::s_not_found;
    if (kind != 0 || !join(path, inbox_packs, "/", name)) return P::s_bad_request;
    if (firmware_id) {
        uint8_t head[0x48];
        uint32_t got = 0;
        const U32 code = file_client::read_file(path, 0, true, head, sizeof(head), got, mounted);
        if (code) return code;
        if (!xyf::firmware_inbox::preview(head, got, j.firmware) || !xt::same(j.firmware.id, firmware_id))
            return P::s_image;
    }
    const U32 code = j.source.begin(path);
    if (code) return code;
    xj::copy(j.source_name, name);
    j.peek = peek;
    if (peek) {
        xj::copy(pack_peek.tfw, name);
        pack_peek.folder[0] = 0;
        pack_peek.status = pack_peek.done = 0;
    }
    pack_import_begun();
    return P::s_ok;
}

// The last piece's put, left out while B worked on the next one: its answer (the next request to A waits for it).
static bool pack_import_collect(PackImportJob& j) {
    if (!j.put_bytes) return true;
    const U32 bytes = j.put_bytes;
    j.put_bytes = 0;
    const auto wrote = j.source.owner_kept() ? j.source.take_owner() : file_client::left_poll(true);
    const U32 at = U32(ps_extract) << 8 | site_flush, member = (j.member - 1) << 16;
    if (wrote.outcome) {
        j.io.fail(wrote);
        pack_fail(at, member | 0x8000u | wrote.outcome, 0);
        return false;
    }
    if (wrote.value != P::s_ok || wrote.error != bytes) {
        j.writing = false; // A closed it
        pack_fail(at, member | 0x4000u | (wrote.value & 0xfffu), 0);
        return false;
    }
    return true;
}

// The member's sealed file closed on A (create's); A takes nothing else while it is open but the source's reads.
bool pack_import_close(PackImportJob& j) {
    const bool sent = !j.write_failed && (!j.queued || pack_send(j));
    const bool collected = pack_import_collect(j) && sent;
    if (!j.writing) return collected;
    j.writing = false;
    return !j.io.lost() && j.io.close_blob() == 0 && collected; // else op 9 closes it (close_engine)
}

void pack_import_end(PackImportJob& j, U32 code) {
    xyf::packet_engine::release();
    if (!pack_import_close(j) && !code) code = P::s_storage;
    if (j.fd >= 0 && j.io.close(j.fd) && !code) code = P::s_storage;
    j.fd = -1;
    const U32 closed = j.source.close();
    if (closed) {
        mounted = file_client::mounted_stale;
        if (!code) code = closed;
    }
    pack_import_error = code;
    if (code) pack_import_site |= (closed ? U32(pack_source_close) : 0u) | (j.io.lost() ? U32(pack_link_lost) : 0u);
    if (code && code != P::s_cancelled && !j.peek) { // where it stopped (pack_change.failure_site reads it)
        char at[12], detail[12];
        at[decimal_text(at, pack_import_site)] = 0;
        detail[decimal_text(detail, pack_import_detail)] = 0;
        menu_log_event("pack: stopped at", at, detail);
    }
    const bool kept = code == P::s_cancelled && j.pause; // a pause keeps what is done for the resume
    if (j.created && code && !kept && !closed && !j.io.lost() && tree_begin(j.tree, j.staging)) {
        pack_import_site |= pack_cleanup;
        j.step = ps_cleanup;
        return;
    }
    if (mounted == file_client::mounted_stale && !writes_due) {
        writes_due = 1;
        settle_quiet = 1;
    }
    if (writes_due) settle_begin();
    j.step = ps_close;
}

U32 pack_import_status(zip::Status status) {
    return status == zip::Status::ok        ? P::s_ok :
           status == zip::Status::cancelled ? P::s_cancelled :
           status == zip::Status::checksum  ? P::s_crc :
                                              P::s_image;
}

// a peek's directory entries for a slice, each checked as it is listed, then (listed) its manifest member.
XYF_ADMIT_LOOP U32 pack_import_list(PackImportJob& j, bool& listed) {
    const U32 start = now();
    auto status = zip::Status::ok;
    while (status == zip::Status::ok && j.listing.index != j.listing.count && now() - start < job_slice_ms)
        if ((status = zip::list_next(j.listing, &j.work)) == zip::Status::ok)
            status = sp::admit_entry(j.admission, j.entries[j.listing.index - 1], j.listing.index - 1);
    if (status != zip::Status::ok || j.listing.index != j.listing.count) return pack_import_status(status);
    listed = true;
    status = zip::list_end(j.listing, j.archive, &j.work);
    if (status == zip::Status::ok)
        status = sp::admit_end(j.admission, j.archive, j.inflate, j.manifest, j.layout, &j.work, j.entries);
    return pack_import_status(status);
}

static U32 unread(const ContentIo& io) { return io.lost() ? P::s_link : P::s_storage; } // pack_kind's -1
U32 pack_import_admit(PackImportJob& j) {
    // This job owns the workspace through pack_import_end. Test before the window holds any history.
    static_assert(sizeof(j.inflate.window) >= xyf::packet_engine::work_bytes, "packet engine self-test");
    if (!j.peek && !j.firmware.id[0] && !xyf::packet_engine::start(j.inflate.window))
        menu_log_event("pack: packet engine unavailable, using software");
    U32 code = j.source.open(&j.work, j.firmware.id[0] != 0);
    if (code) return code;
    const auto reader = j.source.reader();
    const zip::Reader zip_reader = {reader.context, reader.size, reader.read};
    // a peek (the facts only) reads the directory in slices over menu loop passes (ps_list), then the
    // manifest member alone: zip::open reads every member's local header too, 7 s for a 226 MB pack in one pass
    if (j.peek) {
        sp::admit_begin(j.admission);
        return pack_import_status(
            zip::list(zip_reader, sp::limits(), j.entries, 4096, j.listing, zip::Check::directory, &j.work));
    }
    if (j.firmware.id[0]) { // most of its files are held already: only those unpacked have their local header read
        const auto opened = zip::open_index(zip_reader, sp::limits(), j.entries, 4096, j.archive, &j.work);
        if (opened != zip::Status::ok) return pack_import_status(opened);
        return j.source.settle() ? firmware_admit(j) : U32(P::s_storage);
    }
    auto status = zip::open(zip_reader, sp::limits(), j.entries, 4096, j.archive, &j.work);
    if (status == zip::Status::ok) status = sp::admit(j.archive, j.inflate, j.manifest, j.layout, &j.work);
    if (status != zip::Status::ok) return pack_import_status(status);
    // installed only when a listing found the pack's folder: one that failed (-1) is storage (link: link), never
    // installed, which the boot plan takes as its .tfw used up (deleted)
    const int kept = pack_kind(j.io, "/yaffs2/xy-forever", "packs");
    if ((kept != 1 && kept != -2) || !join(j.target, kept_packs, "/", j.layout.folder)) return P::s_refused;
    const int retained = kept == 1 ? pack_kind(j.io, kept_packs, j.layout.folder) : -2;
    if (retained == -1) return unread(j.io);
    if (retained >= 0) { // imported already (retained)
        j.installed = true;
        return P::s_state;
    }
    if (pack_kind(j.io, "/yaffs2", "content") != 1) return P::s_refused;
    const int live = pack_kind(j.io, "/yaffs2/content", "dlc");
    if (live != -2 && live != 1) return P::s_state;
    const int there = live == 1 ? pack_kind(j.io, live_packs, j.layout.folder) : -2;
    if (there == -1) return unread(j.io);
    if (there >= 0) {
        j.installed = true;
        return P::s_state;
    }
    uint8_t space[file_client::space_bytes];
    const auto r = file_client::statfs("/yaffs2", space);
    if (r.outcome) return file_client::status(r.outcome);
    if (r.value) return P::s_storage;
    const U32 block = P::get32(space), blocks = P::get32(space + 8);
    if (!block) return P::s_storage;
    const U32 wanted = j.layout.bytes + j.layout.largest + (j.layout.files + 8u) * 8192u;
    U32 hi = 0, lo = 0;
    storage_space_product(block, blocks, hi, lo);
    if (!hi && lo < wanted) return P::s_too_large;
    return j.source.close(true);
}

// an import a pause (the boot plan's STOP) or a power cut left resumes where its progress record says. Its
// staging folder is named by the pack's identity, tmp/pkg-r-<the first 16 hex digits of the header's ciphertext
// SHA-256>, so the next import of the same .tfw finds it; the startup sweep keeps it (sweep_step resumable) only while
// the boot plan is unfinished (plan_running), else it goes as every other leftover does.
// The progress record: tmp/pkg-r-<id>.p0 and .p1, written in turn, each the whole state so far (u32 magic "XYFP",
// version 1, sequence, the .tfw's size, the archive's members, the next member to extract, references; the identity;
// each reference's member (u16) and SHA-256; then the CRC-32 of all before it), so a cut while one is written leaves
// the other. The resume takes the valid one with the higher sequence; members past it are extracted again (a file one
// left there is removed first). Its points (the issue's practical granularity): after progress_bytes of member data or
// progress_members members since the last record, whichever comes first, at the end of the extraction and at a
// pause. Each record rewrites the list (34 bytes a member: at most about 140 KiB at 4096), a few requests that sit
// beside about a thousand writes of member data: an import takes as long as before. The blob phase records nothing:
// its done members are links to their blobs (the same inode), which the resume checks until the first one that is
// not; records and publish are each redone whole (one write, two renames).
const U32 progress_magic = 0x50465958u, progress_version = 1, progress_head = 7 * 4 + 32, progress_ref = 34;
static_assert(2 * (progress_head + 4096 * progress_ref + 4) <= sizeof(PackImportJob::ref_text), "two records fit");
static void pack_resume_name(const PackImportJob& j, char* name) { // "pkg-r-" and 16 hex digits
    const char* head = "pkg-r-";
    U32 n = 0;
    while (*head) name[n++] = *head++;
    for (U32 i = 0; i != 8; ++i) {
        name[n++] = "0123456789abcdef"[j.source.identity().bytes[i] >> 4];
        name[n++] = "0123456789abcdef"[j.source.identity().bytes[i] & 15];
    }
    name[n] = 0;
}
// The record of what is extracted so far (the members before j.member): written into progress[seq & 1].
U32 pack_progress_write(PackImportJob& j) {
    j.source.settle(); // the source's read-ahead in first: nothing else goes to A while it is out
    uint8_t* const out = j.ref_text;
    const U32 head[7] = {progress_magic, progress_version, j.seq, j.source.size(), j.archive.count, j.member, j.refs};
    U32 n = 0;
    for (U32 v : head) {
        P::put32(out + n, v);
        n += 4;
    }
    for (U32 i = 0; i != 32; ++i) out[n++] = j.source.identity().bytes[i];
    for (U32 r = 0; r != j.refs; ++r) {
        out[n++] = uint8_t(j.ref_members[r]);
        out[n++] = uint8_t(j.ref_members[r] >> 8);
        for (U32 i = 0; i != 32; ++i)
            out[n++] = uint8_t(xt::hex_digit(j.references[r][2 * i]) << 4 | xt::hex_digit(j.references[r][2 * i + 1]));
    }
    P::put32(out + n, xyf::crc::update(0, out, n));
    n += 4;
    int fd = -1;
    uint32_t written = 0;
    U32 code = file_client::open_write(j.progress[j.seq & 1], fd, mounted);
    if (code) return code;
    code = file_client::write_more(fd, out, n, written, mounted);
    if (mounted == file_client::mounted_stale) return code;
    const U32 closed = file_client::close_write(fd, mounted);
    if (code) return code;
    if (closed) return closed;
    ++j.seq;
    j.batch_from = j.member;
    j.batch_bytes = 0;
    return P::s_ok;
}
// The resume's start: the newer valid record of the two (none: from the first member).
static U32 pack_progress_read(PackImportJob& j) {
    const U32 half = sizeof(j.ref_text) / 2;
    int best = -1;
    U32 best_seq = 0;
    for (U32 k = 0; k != 2; ++k) {
        uint8_t* const in = j.ref_text + k * half;
        uint32_t got = 0;
        const U32 code = file_client::read_file(j.progress[k], 0, false, in, half, got, mounted);
        if (code == P::s_link) return code;
        if (code || got < progress_head + 4 || xyf::crc::update(0, in, got - 4) != P::get32(in + got - 4)) continue;
        const U32 count = P::get32(in + 16), member = P::get32(in + 20), refs = P::get32(in + 24);
        bool ok = P::get32(in) == progress_magic && P::get32(in + 4) == progress_version &&
                  P::get32(in + 12) == j.source.size() && count == j.archive.count && member <= count && refs <= 4096 &&
                  got == progress_head + refs * progress_ref + 4;
        for (U32 i = 0; ok && i != 32; ++i) ok = in[28 + i] == j.source.identity().bytes[i];
        for (U32 r = 0, last = 0; ok && r != refs; ++r) {
            const U32 m = in[progress_head + r * progress_ref] | U32(in[progress_head + r * progress_ref + 1]) << 8;
            ok = m < member && (!r || m > last) && !j.entries[m].directory;
            last = m;
        }
        if (ok && (best < 0 || P::get32(in + 8) > best_seq)) {
            best = int(k);
            best_seq = P::get32(in + 8);
        }
    }
    if (best < 0) return P::s_ok;
    const uint8_t* const in = j.ref_text + U32(best) * half;
    j.member = j.batch_from = P::get32(in + 20);
    j.refs = P::get32(in + 24);
    j.seq = best_seq + 1;
    for (U32 r = 0; r != j.refs; ++r) {
        const uint8_t* at = in + progress_head + r * progress_ref;
        j.ref_members[r] = uint16_t(at[0] | at[1] << 8);
        j.ref_order[r] = uint16_t(r);
        for (U32 i = 0; i != 32; ++i) {
            j.references[r][2 * i] = "0123456789abcdef"[at[2 + i] >> 4];
            j.references[r][2 * i + 1] = "0123456789abcdef"[at[2 + i] & 15];
        }
    }
    return P::s_ok;
}
// Both progress records gone (a stale pair before a fresh start, or after the publish). Absent names are fine.
U32 pack_progress_remove(PackImportJob& j) {
    for (U32 k = 0; k != 2; ++k) {
        const file_client::Reply r = file_client::unlink(j.progress[k]);
        if (r.outcome) {
            j.io.fail(r);
            return file_client::status(r.outcome);
        }
        if (r.value < 0 && r.error != file_client::enoent) return P::s_storage;
    }
    return P::s_ok;
}

U32 pack_import_window(PackImportJob& j) {
    const int tmp = pack_kind(j.io, "/yaffs2/xy-forever", "tmp");
    if (tmp != -2 && tmp != 1) return P::s_refused;
    char name[24];
    pack_resume_name(j, name);
    if (!join(j.staging, job_tmp, "/", name) || !join(j.records, j.staging, "-record") ||
        !join(j.progress[0], j.staging, ".p0") || !join(j.progress[1], j.staging, ".p1"))
        return P::s_refused;
    const int was = tmp == 1 ? pack_kind(j.io, job_tmp, name) : -2;
    if (was != -2 && was != 1) return was == -1 ? P::s_storage : P::s_state;
    U32 code = enter_writes();
    if (code) return code;
    writes_due = storage_used = 1;
    writes_ms = now();
    if ((tmp == -2 && j.io.mkdir(job_tmp) < 0) || (!j.firmware.id[0] && j.io.mkdir(kept_packs) < 0))
        return P::s_storage;
    if (was == 1) { // resumed: what its record says is done stays done
        j.resumed = true;
        // The owner could have changed a referenced blob or the source since STOP. Re-read the
        // member stream on firmware resumes; verified blobs already published still need no writes.
        if (!j.firmware.id[0] && (code = pack_progress_read(j))) return code;
    } else {
        if (tmp == 1 && (code = pack_progress_remove(j))) return code; // an earlier attempt's, its folder gone
        const auto mkdir = file_client::mkdir(j.staging);
        if (mkdir.outcome) return file_client::status(mkdir.outcome);
        if (mkdir.value < 0) return P::s_storage;
    }
    j.created = true;
    pack_import_phase = pack_staging;
    pack_import_total = j.layout.files;
    pack_import_done = 0;
    if (j.firmware.id[0] && ((code = firmware_window(j)) || (code = firmware_held(j)))) return code;
    code = j.source.open(&j.work, j.firmware.id[0] != 0);
    if (code) return code;
    file_client::log_note(file_client::log_mark, 1); // B's log: the source opened
    const auto reader = j.source.reader();
    j.plain = {reader.context, reader.size, reader.read};
    j.archive.reader = {&j, reader.size, pack_import_read};
    return P::s_ok;
}

bool pack_import_sink(void* context, const uint8_t* data, U32 count) {
    auto& j = *static_cast<PackImportJob*>(context);
    if (j.write_failed || !j.hash.update(data, count)) return false;
    if (j.firmware.id[0] && !j.writing) {
        if (count <= firmware_buffer_bytes - j.buffered)
            for (U32 i = 0; i < count; ++i) firmware_buffer()[j.buffered++] = data[i];
        else j.buffered = firmware_buffer_bytes;
        return true;
    }
    // Both ZIP methods keep this piece intact until the next sink call (and the firmware
    // buffer lives until close). A send copies it, so the decoder can then reuse its space.
    static_assert(zip::output_piece == file_client::piece_max, "one write per piece");
    if (j.queued && !pack_send(j)) return false;
    if (!count) return true;
    j.queued = data;
    j.queued_bytes = count;
    return !file_client::left_ready() || pack_send(j);
}

static bool pack_send(PackImportJob& j) {
    const uint8_t* const data = j.queued;
    const U32 count = j.queued_bytes;
    j.queued = nullptr;
    const bool collected = pack_import_collect(j);
    j.source.settle(); // the source's read-ahead, if out (a failure: its next read)
    if (!collected) return false;
    const auto sent = file_client::put_blob_start(data, count);
    if (sent.outcome) {
        j.io.fail(sent);
        pack_fail(U32(ps_extract) << 8 | site_flush, (j.member - 1) << 16 | 0x8000u | sent.outcome, 0);
        return false;
    }
    j.put_bytes = count;
    return true;
}
}
