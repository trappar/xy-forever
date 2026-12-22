// XY Forever USB service (usb_menu.hpp): FILE_DELETE/RMDIR/MKDIR/RENAME/COPY/WRITE, FILE_LIST, FILE_READ_STREAM.
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "platform/copy.hpp"
namespace usb_service {
// Before every change (write, delete, rmdir, mkdir, rename, MTP's first change): a request left past
// its bound (stale) is closed first (op 9, which must reach a in RPC mode), then A's write entry. A
// is asked whether it still runs XY Forever (a_serving: a fresh command item, also when an earlier one
// latched read_enabled) BEFORE op 9 goes out, never after: after a lone restart A's bootloader would
// take the op 9 (it has no path policy). Not serving: link, nothing sent.
U32 enter_writes() {
    // A cannot remount read-write while the menu's background pack scan holds a directory.
    // Release it as prepare_now does. The next scan starts again from the top.
    pack_scan_end();
    if (mounted == file_client::mounted_stale) {
        if (!a_serving()) return P::s_link;
        file_client::release(mounted);
    }
    return menu_link::usb_command(storage_server::file_write_item) ? P::s_ok : P::s_link;
}
// Path NUL + 32-byte confirmation (the SHA-256 of the path bytes). The path's length (0: the
// request does not match its path), else 0.
static U32 confirmed_path(const uint8_t* payload, U32 length, bool& confirmed) {
    U32 n = 0;
    while (n < length && payload[n]) ++n;
    confirmed = false;
    if (n + 1 + 32 != length || n + 1 > storage_server::max_path) return 0;
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    confirmed = h.update(payload, n) && h.finish(d) && sha_equal(d.bytes, payload + n + 1);
    return n;
}
// FILE_DELETE / FILE_RMDIR / FILE_MKDIR: the path in the write area and through the engine's
// policy (refused; valid_change_path, as FILE_WRITE), its
// confirmation (sha), then one change in A's write window (writes_due: B closes it as after a
// FILE_WRITE). Reply: u32 status, u32 A's error number.
void file_change(uint8_t type, uint8_t seq, const uint8_t* payload, U32 length) {
    const file_engine::Operation policy = type == P::t_delete_file ? file_engine::op_unlink :
                                          type == P::t_remove_dir  ? file_engine::op_rmdir :
                                                                     file_engine::op_mkdir;
    const U32 op = type == P::t_delete_file ? 0x25u : type == P::t_remove_dir ? 0x27u : 0x26u;
    const char* path = reinterpret_cast<const char*>(payload);
    bool confirmed;
    uint32_t error = 0;
    U32 code = P::s_ok;
    if (!confirmed_path(payload, length, confirmed)) code = P::s_bad_request;
    else if (!storage_server::valid_change_path(path, policy)) code = P::s_refused;   // the write area
    else if (!confirmed) code = P::s_sha;
    else if ((code = enter_writes()) == P::s_ok) {
        storage_used = 1;
        if (type == P::t_make_dir) sweep_yield_to(path);
        code = file_client::change(op, path, error, mounted);
        writes_due = 1;
        writes_ms = now();
    }
    uint8_t p[8];
    P::put32(p, code);
    P::put32(p + 4, error);
    result.last_status = code;
    send(type, seq, p, 8);
}
// FILE_RENAME: source NUL + target NUL + 32-byte confirmation (the SHA-256 of source, NUL,
// target). Both paths in the write area and the pair through the engine's policy (refused; nothing
// sent), its confirmation (sha), then A renames in its write window (writes_due, as FILE_DELETE). The
// target must not exist (state). Reply: u32 status, u32 A's error number.
void file_rename(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 a = 0, b;
    while (a < length && payload[a]) ++a;
    for (b = a + 1; b < length && payload[b]; ++b) {}
    const char* from = reinterpret_cast<const char*>(payload);
    const char* to = from + a + 1;
    uint32_t error = 0;
    U32 code = P::s_ok;
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    if (a >= length || b + 1 + 32 != length || a + 1 > storage_server::max_path || b - a > storage_server::max_path)
        code = P::s_bad_request;
    else if (!storage_server::valid_rename(from, to)) code = P::s_refused;
    else if (!h.update(payload, b) || !h.finish(d) || !sha_equal(d.bytes, payload + b + 1)) code = P::s_sha;
    else if ((code = enter_writes()) == P::s_ok) {
        storage_used = 1;
        code = file_client::rename(from, to, error, mounted);
        writes_due = 1;
        writes_ms = now();
    }
    uint8_t p[8];
    P::put32(p, code);
    P::put32(p + 4, error);
    result.last_status = code;
    send(P::t_rename_file, seq, p, 8);
}
// FILE_COPY: source NUL + target NUL + 32-byte confirmation (as FILE_RENAME). B copies through
// its staging buffer with requests the device has proven, no new stock call: the target and its folder
// checked (stat, as file.list), the source read whole (as READ_FILE and stage 2's load; a staged PUT is
// discarded), then FILE_WRITE's write and read-back in A's write window (writes_due). After a failed
// write the target is removed (unlink, as FILE_DELETE). Reply: u32 status, u32 bytes read, u32 A's error
// number, u32 partial (1: a partial target may remain).
void file_copy(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 a = 0, b;
    while (a < length && payload[a]) ++a;
    for (b = a + 1; b < length && payload[b]; ++b) {}
    const char* from = reinterpret_cast<const char*>(payload);
    const char* to = from + a + 1;
    uint32_t error = 0, bytes = 0, written = 0, back = 0, partial = 0;
    U32 code = P::s_ok;
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    if (a >= length || b + 1 + 32 != length || a + 1 > storage_server::max_path || b - a > storage_server::max_path)
        code = P::s_bad_request;
    else if (!storage_server::valid_path(from) || !storage_server::valid_write_path(to) ||
             file_engine::decide_engine(file_engine::op_read, from) != file_engine::allow)
        code = P::s_refused;
    else if (!h.update(payload, b) || !h.finish(d) || !sha_equal(d.bytes, payload + b + 1)) code = P::s_sha;
    else if (!a_serving()) code = P::s_link;
    else if ((code = file_client::copy_target(to, error, mounted)) == P::s_ok) {
        storage_used = 1;
        sweep_yield_to(to);
        put_expected = 0;
        result.put_ok = 0;                             // the staging holds the copy now
        say("Copying a file...", to, "Do not unplug or power off.");
        code = file_client::read_file(from, 0, false, staged, image_capacity, bytes, mounted);
        if (code == P::s_ok && (code = enter_writes()) == P::s_ok) {
            code =
                file_client::write_file(to, staged, bytes, xyf::crc::update(0, staged, bytes), written, back, mounted);
            if (code != P::s_ok) partial = file_client::remove_partial(to, mounted);
            writes_due = 1;
            writes_ms = now();
        }
        say(code == P::s_ok ? "File copied and verified." : "File copy FAILED.", to);
    }
    uint8_t p[16];
    P::put32(p, code);
    P::put32(p + 4, bytes);
    P::put32(p + 8, error);
    P::put32(p + 12, partial);
    result.last_status = code;
    send(P::t_copy_file, seq, p, 16);
}

// FILE_WRITE: payload = path NUL + 32-byte confirm token (SHA-256
// of the staged PUT data). Writes the staged bytes to path in the write area
// (all of /yaffs2 but the marker and /yaffs2/upgrade, since 1.13) through a's write allowlist, reads the file back and
// compares its CRC-32. a's read-write window stays open for the next
// write; settle_writes closes it. Reply: u32 status, u32 bytes written, u32
// read-back CRC-32.
void file_write(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = P::s_ok;
    uint32_t written = 0, back = 0;
    U32 path_bytes = 0;
    while (path_bytes < length && payload[path_bytes]) ++path_bytes;
    const char* path = reinterpret_cast<const char*>(payload);
    if (path_bytes + 1 + 32 != length) code = P::s_bad_request;
    else if (!storage_server::valid_write_path(path)) code = P::s_refused;
    else if (!result.put_ok || !put_expected) code = P::s_state;
    else if (!sha_equal(payload + path_bytes + 1, put_sha)) code = P::s_sha;
    // the mount is shared. A request left past its bound (stale) is closed first
    // (op 9: A closes b's files and its window), after A proved it runs XY Forever (enter_writes).
    else if ((code = enter_writes()) != P::s_ok) {
    } else {
        storage_used = 1;
        say("Writing a library file...", path, "Do not unplug or power off.");
        // Every request bounded. A's
        // window stays open for the next write; settle_writes closes it.
        code = file_client::write_file(path, staged, put_expected, result.put_crc, written, back, mounted);
        writes_due = 1;
        writes_ms = now();
        say(code == P::s_ok ? "Library file written and verified." : "Library file write FAILED.", path);
    }
    uint8_t p[12];
    P::put32(p, code);
    P::put32(p + 4, written);
    P::put32(p + 8, back);
    result.last_status = code;
    send(P::t_file_write, seq, p, 12);
}
// FILE_READ_STREAM (protocol 1.33): path NUL + u32 offset + u32 length (1..stream_piece()) [+ u32 masked, 1.53: the
// bytes after their masks, P::mask]. Reply: u32 status,
// then up to length bytes (fewer only at the end of the file). As a ranged file.read, but B keeps the file open on A
// after the reply: the next request for the same path at the offset where this one ended reads on. A reads ahead: a
// stream_piece piece into one half of the read-ahead buffer (file_client.hpp) while B sends the other half's bytes, so the
// link and USB work at once. The buffer is the stream's only while no MTP operation runs: one that comes closes the
// stream first (mtp_pump), as another request does; then, or with another owner's request left out, one 4 KiB read at a
// time into the reply buffer. The requests are file.read's
// (file_client: the same path policy, mount, open, seek, read and close; no new stock call). The file is closed right
// after the reply whose reads reached its end (rs_done then answers the requests a tool sent past it, 0 bytes, with
// no request to A); else (after finish_read's 1-byte probe) on any other request (home_receive, before it
// runs: read_stream_forget), after read_stream_idle_ms without one (read_stream_turn), or on a request that does not
// continue it. While it is open, the menu loop's own file work waits as for an MTP operation (XYF_OR_MTP_BUSY). A's
// handle is used only while no op 8 or op 9 went out since the open (file_client::mount_epoch: op 9 closes B's files
// on A, and a later open could get the same number); past a request's bound the mount is stale and the handle is
// forgotten, as file.read's.
static const U32 read_stream_idle_ms = 1000, read_stream_check_ms = 1000;
static volatile U32 rs_open XYF_DATA = 0;
static int rs_fd XYF_DATA = -1;
static U32 rs_at XYF_DATA = 0;      // the offset the next piece starts at
static U32 rs_epoch XYF_DATA = 0;   // file_client::mount_epoch() at the open
static U32 rs_ms XYF_DATA = 0;      // the last request
static U32 rs_checked_ms XYF_DATA = 0; // A last shown serving (a_serving)
static U32 rs_eof XYF_DATA = 0;     // a read reached the end of the file
static U32 rs_done XYF_DATA = 0;    // closed at the end of rs_path, which is rs_at bytes long
static U32 rs_out XYF_DATA = 0;     // a read left out on A, into the half rs_half
static U32 rs_half XYF_DATA = 0;
static const uint8_t* rs_data XYF_DATA = 0; // the bytes read and not sent yet: rs_left at rs_data
static U32 rs_left XYF_DATA = 0;
static char rs_path[file_engine::max_path] XYF_DATA = {0};

static bool read_stream_held() { return rs_open != 0; }
static bool rs_handle_valid() { return mounted == 1 && file_client::mount_epoch() == rs_epoch; }
// A's answer to the read left out (busy: none left).
static file_client::Reply rs_take() {
    namespace fc = file_client;
    if (!rs_out) return fc::Reply{fc::busy, 0, 0};
    rs_out = 0;
    const fc::Reply r = fc::left_poll(true); // bounded (op 0x2a's bound)
    if (r.outcome == fc::link) mounted = fc::mounted_stale; // A may still answer it
    return r;
}
static void read_stream_end() {
    rs_take(); // its bytes no longer matter
    rs_left = 0;
    if (!rs_open) return;
    rs_open = 0;
    if (rs_handle_valid()) file_client::finish_read(file_client::Open{rs_fd, rs_eof == 0}, mounted);
}
void read_stream_forget() {
    read_stream_end();
    rs_done = 0;
}
void read_stream_turn() {
    if (rs_open && now() - rs_ms > read_stream_idle_ms) read_stream_end();
}
// A file.read-style status for a failed request: past its bound the mount is stale (A may still answer it).
static U32 rs_failed(const file_client::Reply& r) {
    if (r.outcome == file_client::link) mounted = file_client::mounted_stale;
    rs_open = 0;
    rs_left = 0;
    return file_client::status(r.outcome);
}
static bool rs_same(const char* path) {
    for (U32 i = 0;; ++i) {
        if (path[i] != rs_path[i]) return false;
        if (!path[i]) return true;
    }
}
// Opens path at offset for the stream (s_ok), else the status; the stream stays closed on any failure.
static U32 rs_open_at(const char* path, U32 offset) {
    namespace fc = file_client;
    if (!storage_server::valid_path(path)) return P::s_bad_request;
    if (file_engine::decide_engine(file_engine::op_read, path) != file_engine::allow) return P::s_refused;
    if (!a_serving()) return P::s_link;
    const U32 ready = fc::mount_ready(mounted);
    if (ready != P::s_ok) return ready;
    const fc::Reply o = fc::open(path, 0);                                // op 0x29, O_RDONLY
    if (o.outcome) return rs_failed(o);
    if (o.value < 0) return o.error == fc::emfile ? P::s_storage : P::s_not_found;
    rs_fd = o.value;
    rs_epoch = fc::mount_epoch();
    rs_eof = 0;
    rs_open = 1;
    rs_half = 0;
    if (offset) {
        const fc::Reply k = fc::seek(rs_fd, int(offset));                  // op 0x2c SEEK_SET
        if (k.outcome) return rs_failed(k);
        if (k.value != int(offset)) {
            read_stream_end();
            return P::s_range;
        }
    }
    U32 i = 0;
    for (; path[i]; ++i) rs_path[i] = path[i];
    rs_path[i] = 0;
    rs_at = offset;
    rs_checked_ms = now();
    return P::s_ok;
}
// The next bytes of the stream (rs_data, rs_left), or rs_eof. ahead: more than this request's are wanted, so A reads on
// into the buffer's other half.
static U32 rs_fill(bool ahead) {
    namespace fc = file_client;
    U32 most = fc::stream_piece;
    fc::Reply g;
    if (rs_out || (ahead && !mtp_busy() && !fc::left_out())) {
        if (!rs_out) {
            g = fc::read_start(rs_fd, rs_half * fc::stream_piece, fc::stream_piece); // op 0x2a, left out
            if (g.outcome) return rs_failed(g);
            rs_out = 1;
        }
        g = rs_take();
        rs_data = 0;
    } else {
        most = fc::piece_max;
        uint8_t* const piece = files + 0x2000; // past the reply's own bytes
        g = fc::read(rs_fd, piece, most); // op 0x2a
        rs_data = piece;
    }
    if (g.outcome) return rs_failed(g);
    if (g.value < 0 || U32(g.value) > most) {
        read_stream_end();
        return P::s_storage;
    }
    rs_left = U32(g.value);
    rs_eof = rs_data ? !rs_left : rs_left != most; // (a read left out is short only at the end of the file)
    if (rs_data) return P::s_ok;
    const U32 at = rs_half * fc::stream_piece;
    rs_half ^= 1u;
    if (!rs_eof && ahead) {
        const fc::Reply s = fc::read_start(rs_fd, rs_half * fc::stream_piece, fc::stream_piece);
        if (s.outcome) return rs_failed(s);
        rs_out = 1;
    }
    rs_data = fc::stream(at, rs_left); // its lines invalidated
    return P::s_ok;
}
void read_stream(uint8_t seq, const uint8_t* payload, U32 length) {
    namespace fc = file_client;
    U32 path_bytes = 0;
    while (path_bytes != length && payload[path_bytes]) ++path_bytes;
    const char* path = reinterpret_cast<const char*>(payload);
    const U32 rest = length - path_bytes; // the NUL and the numbers
    const bool sized = rest == 9 || rest == 13;
    const U32 offset = sized ? P::get32(payload + path_bytes + 1) : 0;
    const U32 want = sized ? P::get32(payload + path_bytes + 5) : 0;
    const U32 masked = rest == 13 ? P::get32(payload + path_bytes + 9) : 0;
    U32 code = P::s_ok, bytes = 0;
    if (!sized || masked > 1 || path_bytes + 1 > storage_server::max_path || !want || want > stream_piece())
        code = P::s_bad_request;
    else if (rs_done && rs_same(path) && offset >= rs_at) {
        status_only(P::t_read_stream, seq, P::s_ok);                     // past the end it just read: nothing
        return;
    } else if (rs_open && rs_same(path) && rs_at == offset && rs_handle_valid()) {
        // Speed (as MTP's mtp_serving_ms): A's check at most once per read_stream_check_ms while the file stays open.
        if (now() - rs_checked_ms >= read_stream_check_ms) {
            if (a_serving()) rs_checked_ms = now();
            else {
                rs_open = 0;                                               // A is not ours: nothing sent to it
                code = P::s_link;
            }
        }
    } else {
        read_stream_forget();
        code = rs_open_at(path, offset);
    }
    const uint8_t* piece = files + 4; // the reply's bytes: where they were read when they lie in one run
    while (code == P::s_ok && bytes != want) {
        if (!rs_left) {
            if (rs_eof) break;
            code = rs_fill(want == P::max_data);
            continue;
        }
        const U32 n = rs_left < want - bytes ? rs_left : want - bytes;
        if (!bytes && (n == want || rs_eof)) piece = rs_data;
        else xyf::bytes::copy(files + 4 + bytes, rs_data, n);
        bytes += n;
        rs_data += n;
        rs_left -= n;
    }
    ++result.reads;
    result.read_bytes += bytes;
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_read_stream, seq, code);
        return;
    }
    rs_at += bytes;
    rs_ms = now();
    uint8_t head[4 + P::max_masks]; // the status and the masks
    P::put32(head, code);
    if (masked) { // into the reply buffer: the read-ahead buffer is A's to write, never B's
        P::mask(piece, bytes, head + 4, files + 4);
        piece = files + 4;
    }
    send_after(P::t_read_stream, seq, head, 4 + (masked ? P::mask_bytes(bytes) : 0), piece, bytes);
    if (rs_eof && !rs_left) { // the close while the host takes the reply
        read_stream_end();
        rs_done = 1;
    }
}
// FILE_LIST: path NUL + u32 skip. Reply: u32 status, u32 count, u32 more, entries (file_client::list_entry), at most
// read_range_max reply bytes after the status. The folder stays open on A after a page that did not end it: the next
// request for the same path at the skip where that page ended reads on (file_client::list_more), so a listing reads
// each entry once. Opened again for every page, its earlier entries were read past each time: 1,759 files took 52 s.
// The folder is closed as a read stream's file is (usb_menu_file_write.cpp): after the page that ends it, on any
// other request (home_receive, before it runs), after read_stream_idle_ms without one, or on a page that does not
// continue it; its handle is used only while no op 8 or op 9 went out since the open, and the menu loop's own file work
// waits while it is open (XYF_OR_MTP_BUSY).
static U32 ls_dir XYF_DATA = 0; // A's folder handle (0: none open)
static U32 ls_next XYF_DATA = 0; // the skip the next page starts at
static U32 ls_epoch XYF_DATA = 0; // file_client::mount_epoch() at the open
static U32 ls_ms XYF_DATA = 0; // the last page
static char ls_path[file_engine::max_path] XYF_DATA = {0};

bool transfer_held() { return read_stream_held() || ls_dir != 0 || hash_active; } // (file.hash's job)
static bool list_valid() { return mounted == 1 && file_client::mount_epoch() == ls_epoch; }
void list_end() {
    const U32 dir = ls_dir;
    ls_dir = 0;
    if (dir && list_valid() && file_client::closedir(dir).outcome == file_client::link)
        mounted = file_client::mounted_stale;
}
void list_turn() {
    if (ls_dir && now() - ls_ms > read_stream_idle_ms) list_end();
}
// Opens path and reads past its first skip entries (s_ok; ended: the folder has no more), else the status.
static U32 list_open(const char* path, U32 skip, bool& ended) {
    namespace fc = file_client;
    const U32 ready = fc::mount_ready(mounted);
    if (ready != P::s_ok) return ready;
    const fc::Reply d = fc::opendir(path); // op 0x2e
    if (d.outcome == fc::link) mounted = fc::mounted_stale;
    if (d.outcome) return fc::status(d.outcome);
    if (!d.value || d.value == -1) return d.error == fc::emfile ? P::s_storage : P::s_not_found;
    ls_dir = U32(d.value);
    ls_epoch = fc::mount_epoch();
    U32 i = 0;
    for (; path[i]; ++i) ls_path[i] = path[i];
    ls_path[i] = 0;
    uint8_t entry[fc::entry_bytes + 4];
    for (U32 seen = 0; seen != skip && !ended; ++seen) {
        const fc::Reply r = fc::readdir(ls_dir, entry); // op 0x2f
        if (r.outcome == fc::link) mounted = fc::mounted_stale;
        if (r.outcome) return fc::status(r.outcome);
        const U32 got = fc::readdir_result(r.value);
        if (got == fc::folder_error) return P::s_storage;
        ended = got == fc::folder_end;
    }
    ls_next = skip;
    return P::s_ok;
}
void list_dir(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 n = 0;
    while (n != length && payload[n]) ++n;
    const char* path = reinterpret_cast<const char*>(payload);
    const U32 skip = n + 5 == length ? P::get32(payload + n + 1) : 0;
    uint32_t count = 0, more = 0, bytes = 0;
    bool ended = false;
    U32 code = P::s_ok;
    if (n + 5 != length || n + 1 > storage_server::max_path) code = P::s_bad_request;
    else if (file_engine::decide_engine(file_engine::op_list, path) != file_engine::allow) code = P::s_refused;
    else if (!a_serving()) {
        ls_dir = 0; // A is not ours: nothing sent to it
        code = P::s_link;
    } else if (!ls_dir || skip != ls_next || !list_valid() || !xt::same(path, ls_path)) {
        list_end();
        code = list_open(path, skip, ended);
    }
    if (code == P::s_ok && !ended)
        code = file_client::list_more(ls_dir, path, files + 12, read_range_max - 8, count, more, bytes, mounted);
    P::put32(files, code);
    P::put32(files + 4, count);
    P::put32(files + 8, more);
    result.last_status = code;
    ls_next += count;
    ls_ms = now();
    send(P::t_list_dir, seq, files, code == P::s_ok ? 12 + bytes : 4);
    if (code != P::s_ok || !more) list_end(); // the close while the host takes the reply
}
}
