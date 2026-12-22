// XY Forever USB service (usb_menu.hpp): FILE_WRITE_BEGIN/DATA/END, FILE_HASH.
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_mtp_session.hpp"
namespace usb_service {
// streamed, replace-safe file writes (file.write_begin / write_data / write_end, protocol 1.18). The bytes go
// straight into A's storage, a piece at a time, as /yaffs2/xy-forever/tmp/put-<size>-<crc> (file_engine::upload_name):
// no staging, so any size fits. B takes each received piece's CRC-32 and SHA-256 while A writes it. At the end both must
// be write_begin's, and the file read back over the read path must have the received bytes' CRC-32: the bytes that came
// are the announced ones and the stored ones are those (the SHA-256 is in the reply, so a host needs no file.hash after
// it; hashing the read-back too took most of the check). A gets no new stock call. Then B asks A to rename it onto the
// target with
// rename_over: A checks the upload's size against its name and replaces the target in one yaffs rename
// (storage_server_marker.ipp rename_now). A cut cable or a power cut leaves the target old or new; only the tmp file
// can be left, and it is removed when the abandoned write is noticed (stream_turn, the next write_begin) or at the
// next USB start (boot_sweep_turn). On /fat32 (another volume: no rename from tmp/) the bytes go into fat_temp
// in the target's own folder, and file_client::replace puts it onto the target after the checks (FatFs renames
// never replace: unlink, then rename); a failed or abandoned write removes it, the target untouched. A power cut can
// leave it (one per folder, dot-named): the next streamed write into that folder takes it over.
static volatile U32 stream_open XYF_DATA = 0;       // a streamed write is in progress
static volatile U32 stream_done XYF_DATA = 0;       // the last write_end succeeded (its retry: ok)
static volatile U32 stream_ms XYF_DATA = 0;         // now() at the last piece
volatile U32 stream_ending XYF_DATA = 0; // write_end's checks run (the screen moves)
static int stream_fd XYF_DATA = -1;
static uint32_t stream_size XYF_DATA = 0, stream_crc XYF_DATA = 0;
static uint32_t stream_received XYF_DATA = 0, stream_running XYF_DATA = 0; // (running: the received CRC-32)
static uint32_t stream_back XYF_DATA = 0, stream_error XYF_DATA = 0;
static uint8_t stream_sha[32] XYF_DATA = {0};
static uint8_t stream_back_sha[32] XYF_DATA = {0}; // the checked file's, for the reply (zero: not checked)
static char stream_tmp[file_engine::max_path] XYF_DATA = {0}; // the file written: tmp/'s, or /fat32's fat_temp
static const char fat_temp[] = ".xyf-write";
static uint32_t stream_fat XYF_DATA = 0; // the target is on /fat32
static char stream_target[file_engine::max_path] XYF_DATA = {0};
static U32 stream_hash_storage[(sizeof(xyf_core::hash::Sha256) + 3) / 4] XYF_DATA = {0};
static xyf_core::hash::Sha256& stream_hash() { return *reinterpret_cast<xyf_core::hash::Sha256*>(stream_hash_storage); }
static const U32 stream_idle_ms = 5000; // below window_settle_ms: B abandons first
static const U32 stage_idle_ms = 30000; // a client gives a piece up after about 10 s (its resends, then its timeout)
// the last piece's write left out on A (file_client::write_start: its bytes), so B takes the next piece from
// USB while A writes, as MTP's writes. Collected (stream_collect) at the next piece, at write_end, before any
// other request (home_receive_chunk) and at the end of home_receive: never left out past the serial requests.
// stream_failed: a left write's failure found after its piece was answered, reported by the next write_data or
// write_end instead of s_state.
static uint32_t stream_left XYF_DATA = 0;
static uint32_t stream_failed XYF_DATA = 0;

// An upload is in progress: a staging still receiving, or a streamed write.
bool uploading() { return (put_expected && result.put_received != put_expected) || stream_open; }

// Closes the tmp file and removes it (bounded requests; a request left out: it stays for the sweep).
static U32 stream_collect() {
    if (!stream_left) return P::s_ok;
    const U32 n = stream_left;
    stream_left = 0;
    const file_client::Reply w = file_client::left_poll(true); // bounded (op 0x2b's bound)
    if (w.outcome) {
        mounted = file_client::mounted_stale; // as write_more's failure
        return file_client::status(w.outcome);
    }
    return w.value == int(n) ? P::s_ok : P::s_storage;
}
static void stream_abandon() {
    if (!stream_open) return;
    stream_open = 0;
    stream_collect(); // the write left out first: its answer no longer matters
    if (mounted == file_client::mounted_stale) return;
    file_client::close_write(stream_fd, mounted);
    file_client::remove_partial(stream_tmp, mounted);
    writes_due = 1;
    writes_ms = now();
}
void stream_turn() { // the menu loop: a staging or a write left without data
    if (put_expected && result.put_received != put_expected && now() - put_ms > stage_idle_ms) put_expected = 0;
    if (stream_open && now() - stream_ms > stream_idle_ms) stream_abandon();
}
// The left write's answer, before anything but the next piece: a failure ends the write (reported next, stream_failed).
void stream_settle() {
    if (!stream_left) return;
    const U32 code = stream_collect();
    if (code == P::s_ok) return;
    stream_failed = code;
    stream_abandon();
}

// A file that does not fit until the deleted packs are cleaned up: that runs first, on the screen.
static bool upload_waits(const char* path, U32 bytes) {
    U32 kib;
    if (!cleanup_due || file_engine::volume(path) == file_engine::volume_fat || !system_free(kib) ||
        kib >= (bytes >> 10) + 1024u || !cleanup_can())
        return false;
    cleanup_ask = 2;
    return true;
}
// FILE_WRITE_BEGIN: path NUL + u32 size + u32 crc + 32-byte SHA-256. Reply: u32 status.
void write_begin(uint8_t seq, const uint8_t* payload, U32 length) {
    stream_abandon();
    stream_done = 0;
    stream_failed = 0;
    U32 n = 0;
    while (n < length && payload[n]) ++n;
    const char* path = reinterpret_cast<const char*>(payload);
    U32 code = P::s_ok;
    if (n + 1 + 40 != length || n + 1 > storage_server::max_path) code = P::s_bad_request;
    else if (!storage_server::valid_write_path(path)) code = P::s_refused;
    else if (upload_waits(path, P::get32(payload + n + 1))) code = P::s_busy; // (the host asks again)
    else if ((code = enter_writes()) == P::s_ok) {
        storage_used = 1;
        stream_size = P::get32(payload + n + 1);
        stream_crc = P::get32(payload + n + 5);
        for (U32 i = 0; i != 32; ++i) stream_sha[i] = payload[n + 9 + i];
        for (U32 i = 0; i <= n; ++i) stream_target[i] = path[i];
        stream_fat = file_engine::volume(path) == file_engine::volume_fat;
        if (!stream_fat) file_engine::upload_name(stream_tmp, stream_size, stream_crc);
        else if (!file_client::fat_temp_path(path, fat_temp, stream_tmp)) code = P::s_refused;
        if (code == P::s_ok) {
            say("Writing a file...", path, "Do not unplug or power off.");
            code = file_client::open_write(stream_tmp, stream_fd, mounted); // op 8, mkdir -p, open "wb"
        }
        if (code == P::s_ok && (code = file_client::make_folders(path, mounted)) != P::s_ok) {
            if (mounted != file_client::mounted_stale) file_client::close_write(stream_fd, mounted);
        }
        if (code == P::s_ok) {
            stream_open = 1;
            stream_received = 0;
            stream_running = 0;
            stream_hash().reset();
        }
        writes_due = 1;
        writes_ms = stream_ms = now();
    }
    result.last_status = code;
    status_only(P::t_write_begin, seq, code);
}

// FILE_WRITE_DATA: u32 offset + bytes, written to the tmp file: left out on A (its answer collected at the next
// piece or before any other request, a failure reported there), else awaited before the reply. Reply: u32 status,
// u32 received.
void write_data(uint8_t seq, const uint8_t* payload, U32 length) {
    if (!stream_open || length < 5) {
        status_only(P::t_write_data, seq, stream_failed ? stream_failed : P::s_state);
        return;
    }
    const U32 offset = P::get32(payload), n = length - 4;
    U32 code = P::s_ok, taken = 0;
    if (offset < stream_received && offset + n <= stream_received) {
    } // a resend: file.write_end checks the file
    else if (offset != stream_received || offset + n > stream_size)
        code = P::s_range;
    else {
        code = stream_collect(); // the piece before
        if (code == P::s_ok && n <= file_client::piece_max && !file_client::left_out()) {
            const file_client::Reply w = file_client::write_start(stream_fd, payload + 4, n); // op 0x2b, left out
            if (!w.outcome) stream_left = n;
            else {
                mounted = file_client::mounted_stale; // as write_more's failure
                code = file_client::status(w.outcome);
            }
        } else if (code == P::s_ok) { // another's request is out (an MTP write): this piece awaited, as before
            uint32_t written = 0;
            code = file_client::write_more(stream_fd, payload + 4, n, written, mounted);
        }
        if (code == P::s_ok) {
            stream_received += n;
            taken = n;
        } else stream_abandon();
        writes_due = 1;
        writes_ms = stream_ms = now();
    }
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_write_data, seq, code);
        return;
    }
    uint8_t p[8];
    P::put32(p, code);
    P::put32(p + 4, stream_received);
    send(P::t_write_data, seq, p, 8);
    if (taken) { // while A writes them and the host sends on: both of the same bytes
        stream_running = xyf::crc::update(stream_running, payload + 4, taken);
        stream_hash().update(payload + 4, taken);
    }
}

// FILE_WRITE_END: close, the received bytes' CRC-32, the read-back's, the received bytes' SHA-256, then A's rename_over
// onto the target (/fat32: file_client::replace). Any failure removes the tmp file, unless it is the only copy left.
// Reply: u32 status, u32 written, u32 read-back CRC, u32 A's error, the file's SHA-256 (1.40).
void write_end(uint8_t seq) {
    U32 code = P::s_ok;
    if (stream_done) {
    } // a retry after a lost reply
    else if (!stream_open || stream_received != stream_size)
        code = stream_failed ? stream_failed : P::s_state;
    else {
        stream_open = 0;
        stream_ending = 1;
        stream_back = 0;
        stream_error = 0;
        for (U32 i = 0; i != 32; ++i) stream_back_sha[i] = 0;
        xyf_core::hash::Digest digest;
        code = stream_collect(); // the last piece's write
        if (mounted != file_client::mounted_stale) {
            const U32 closed = file_client::close_write(stream_fd, mounted);
            if (code == P::s_ok) code = closed;
        }
        if (code == P::s_ok && stream_running != stream_crc) code = P::s_crc;
        uint32_t total = 0;
        // A reads the next 8 KiB while B checks these (read_crc_ahead), when the read-ahead buffer is free (no
        // MTP operation in flight: a package session's write may run beside one); else 4 KiB reads into the reply
        // buffer (free until the reply), one after another.
        if (code == P::s_ok && !mtp_busy() && !file_client::left_out())
            code = file_client::read_crc_ahead(stream_tmp, stream_size, total, stream_back, mounted, 0);
        else if (code == P::s_ok)
            code = file_client::read_crc(stream_tmp, stream_size, total, stream_back, mounted, files + 64);
        if (code == P::s_ok && (total != stream_size || stream_back != stream_running)) code = P::s_crc;
        if (code == P::s_ok) { // the received bytes against write_begin's SHA-256
            if (!stream_hash().finish(digest)) code = P::s_sha;
            else {
                for (U32 i = 0; i != 32; ++i) stream_back_sha[i] = digest.bytes[i];
                if (!sha_equal(digest.bytes, stream_sha)) code = P::s_sha;
            }
        }
        bool gone = false; // /fat32: the old target removed, the temporary file the only copy (kept)
        if (code == P::s_ok && stream_fat)
            code = file_client::replace(stream_tmp, stream_target, stream_error, mounted, gone);
        else if (code == P::s_ok) code = file_client::rename(stream_tmp, stream_target, stream_error, mounted, true);
        if (code != P::s_ok && !gone && mounted != file_client::mounted_stale)
            file_client::remove_partial(stream_tmp, mounted);
        stream_done = code == P::s_ok;
        if (stream_done) inbox_put(stream_target);
        stream_ending = 0;
        writes_due = 1;
        writes_ms = now();
        say(code == P::s_ok ? "File written and verified." : "File write FAILED.", stream_target);
    }
    uint8_t p[48];
    P::put32(p, code);
    P::put32(p + 4, stream_received);
    P::put32(p + 8, stream_back);
    P::put32(p + 12, stream_error);
    for (U32 i = 0; i != 32; ++i) p[16 + i] = stream_back_sha[i];
    result.last_status = code;
    send(P::t_write_end, seq, p, 48);
}

// FILE_HASH: path NUL. The file read to its end and hashed on B, so a host checks a stored file (a package's
// staged files before publishing) without reading it back over USB. The requests are file.read's (file_client: the
// same path policy, mount, open, read and close; no new stock call). A read ends at EOF, or with finish_read's 1-byte
// probe before the close, as file.read's. Reply: u32 status, u32 size, 32-byte SHA-256.
// A job of the menu loop's, so a file of any size is hashed with the menu running: the request opens the file, and
// each pass (hash_turn) reads and hashes for hash_slice_ms, then the loop goes on (frames, keys, MTP, the serial
// requests: those that read RAM only answer, every other one busy, home_receive). The reply goes out at the end.
// The reads: as write_end's read-back's (read_ahead), A reads the next 8 KiB into the read-ahead buffer's other half
// while B hashes these. A's read stays out across the rest of the pass (hash_out), so A reads while the loop runs: while
// it is left out, nothing else can take the buffer (read_start and write_start answer busy) and every other request
// collects it first and keeps its answer for this job. Before an MTP operation runs, mtp_pump has the job take that
// answer and close its file (hash_suspend), and while one is in flight the job waits, as serial file requests do then
// (storage_held); then it opens the file again where it stopped. With another owner's request left out
// and no MTP operation, 4 KiB reads, one by one. The open handle is used only while no op 8 or op 9 went out since the open
// (file_client::mount_epoch, as file.read_stream's); the menu loop's own file work waits meanwhile (transfer_held).
// Its size counts in 32 bits: too_large past hash_max.
static const U32 hash_max = 0xffff0000u, hash_slice_ms = 20;
volatile U32 hash_active XYF_DATA = 0;
static U32 hash_seq XYF_DATA = 0;
static int hash_fd XYF_DATA = -1;
static U32 hash_epoch XYF_DATA = 0; // file_client::mount_epoch() at the open
static uint32_t hash_size XYF_DATA = 0; // the bytes hashed so far
static char hash_path[file_engine::max_path] XYF_DATA = {0};
static U32 hash_out XYF_DATA = 0; // a read left out on A, into the half hash_half
static U32 hash_half XYF_DATA = 0;
static U32 hash_storage[(sizeof(xyf_core::hash::Sha256) + 3) / 4] XYF_DATA = {0};
static xyf_core::hash::Sha256& hash_sha() { return *reinterpret_cast<xyf_core::hash::Sha256*>(hash_storage); }

// A's answer to the read left out (busy: none left; mounted stale past its bound, as file.read's).
static file_client::Reply hash_take() {
    namespace fc = file_client;
    if (!hash_out) return fc::Reply{fc::busy, 0, 0};
    hash_out = 0;
    const fc::Reply r = fc::left_poll(true); // bounded (op 0x2a's bound)
    if (r.outcome == fc::link) mounted = fc::mounted_stale; // A may still answer it
    return r;
}
// an MTP operation is about to run (mtp_pump): the job lets go of its file, so the operation has A, the file
// client and the read-ahead buffer to itself (A opens its read-write window only with nothing of B's open). The read
// left out is taken and hashed, then the file closed (finish_read's probe: not at EOF); hash_turn opens it again at
// hash_size once no MTP operation is in flight.
static void hash_end(U32 code, bool probe);
void hash_suspend() {
    namespace fc = file_client;
    if (!hash_active || hash_fd < 0) return;
    if (hash_out) {
        const U32 at = hash_half * fc::stream_piece;
        const fc::Reply r = hash_take();
        if (r.outcome) return hash_end(fc::status(r.outcome), false);
        if (r.value < 0 || U32(r.value) > fc::stream_piece) return hash_end(P::s_storage, false);
        const U32 n = U32(r.value);
        if (!n) return hash_end(P::s_ok, false); // EOF
        hash_sha().update(fc::stream(at, n), n); // its lines invalidated
        hash_size += n;
    }
    if (mounted == 1 && fc::mount_epoch() == hash_epoch) fc::finish_read(fc::Open{hash_fd, true}, mounted);
    hash_fd = -1;
}
// The reply, and the file closed (probe: the reads stopped before EOF) while its handle is still A's.
static void hash_end(U32 code, bool probe) {
    namespace fc = file_client;
    hash_take(); // a read still out: its answer no longer matters
    hash_active = 0;
    if (hash_fd >= 0 && mounted == 1 && fc::mount_epoch() == hash_epoch)
        fc::finish_read(fc::Open{hash_fd, probe}, mounted);
    hash_fd = -1;
    xyf_core::hash::Digest digest;
    if (code == P::s_ok && !hash_sha().finish(digest)) code = P::s_storage;
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_hash_file, uint8_t(hash_seq), code);
        return;
    }
    P::put32(files, code);
    P::put32(files + 4, hash_size);
    for (U32 i = 0; i != 32; ++i) files[8 + i] = digest.bytes[i];
    send(P::t_hash_file, uint8_t(hash_seq), files, 40);
}

// One pass of the menu loop's: the job's reads and hashing for hash_slice_ms. done: the end of the file.
void hash_turn() {
    namespace fc = file_client;
    if (!hash_active) return;
    if (hash_fd < 0) { // let go for an MTP operation (hash_suspend): opened again at hash_size once it ended
        if (mtp_busy()) return;
        U32 code = fc::mount_ready(mounted);
        if (code != P::s_ok) return hash_end(code, false);
        const fc::Reply o = fc::open(hash_path, 0); // op 0x29, O_RDONLY
        if (o.outcome == fc::link) mounted = fc::mounted_stale; // A may still answer it
        if (o.outcome || o.value < 0) return hash_end(o.outcome ? fc::status(o.outcome) : U32(P::s_storage), false);
        hash_fd = o.value;
        hash_epoch = fc::mount_epoch();
        hash_half = 0;
        if (hash_size > 0x7fffffffu) return hash_end(P::s_too_large, true); // (lseek's offset: an int)
        const fc::Reply k = fc::seek(hash_fd, int(hash_size)); // op 0x2c, SEEK_SET
        if (k.outcome == fc::link) mounted = fc::mounted_stale;
        if (k.outcome || k.value != int(hash_size))
            return hash_end(k.outcome ? fc::status(k.outcome) : U32(P::s_storage), true);
    }
    if (mounted != 1 || fc::mount_epoch() != hash_epoch) // the handle is gone (op 9): A closed the file
        return hash_end(mounted == fc::mounted_stale ? U32(P::s_link) : U32(P::s_storage), false);
    const U32 start = now();
    U32 code = P::s_ok;
    bool done = false;
    const bool ahead = !mtp_busy();
    if (hash_out || (ahead && !fc::left_out())) {
        for (;;) {
            if (!hash_out) {
                const fc::Reply s = fc::read_start(hash_fd, hash_half * fc::stream_piece, fc::stream_piece); // op 0x2a
                if (s.outcome) {
                    if (s.outcome == fc::link) mounted = fc::mounted_stale;
                    code = fc::status(s.outcome);
                    break;
                }
                hash_out = 1;
            }
            const fc::Reply r = hash_take();
            if (r.outcome) {
                code = fc::status(r.outcome);
                break;
            }
            if (r.value < 0 || U32(r.value) > fc::stream_piece) {
                code = P::s_storage;
                break;
            }
            const U32 n = U32(r.value), at = hash_half * fc::stream_piece;
            if (!n) {
                done = true; // EOF
                break;
            }
            hash_half ^= 1u;
            if (ahead && hash_size <= hash_max) { // A reads on while B hashes these (and while the loop runs)
                const fc::Reply s = fc::read_start(hash_fd, hash_half * fc::stream_piece, fc::stream_piece);
                if (s.outcome == fc::link) mounted = fc::mounted_stale;
                if (s.outcome) code = fc::status(s.outcome);
                else hash_out = 1;
            }
            hash_sha().update(fc::stream(at, n), n); // its lines invalidated
            hash_size += n;
            if (code != P::s_ok || !hash_out || now() - start >= hash_slice_ms) break;
        }
    }
    if (code == P::s_ok && !done && !hash_out && ahead && hash_size <= hash_max && now() - start < hash_slice_ms) {
        uint8_t* const piece = files + 64; // the reply buffer: free within the pass
        while (code == P::s_ok && hash_size <= hash_max && now() - start < hash_slice_ms) {
            const fc::Reply g = fc::read(hash_fd, piece, fc::piece_max); // op 0x2a
            if (g.outcome) {
                if (g.outcome == fc::link) mounted = fc::mounted_stale; // A may still answer it
                code = fc::status(g.outcome);
            } else if (g.value < 0 || U32(g.value) > fc::piece_max) code = P::s_storage;
            else if (!g.value) {
                done = true; // EOF
                break;
            } else {
                hash_sha().update(piece, U32(g.value));
                hash_size += U32(g.value);
            }
        }
    }
    const bool large = code == P::s_ok && !done && hash_size > hash_max;
    if (code != P::s_ok || done || large) hash_end(large ? U32(P::s_too_large) : code, large);
}

void hash_file(uint8_t seq, const uint8_t* payload, U32 length) {
    namespace fc = file_client;
    U32 n = 0;
    while (n < length && payload[n]) ++n;
    const char* path = reinterpret_cast<const char*>(payload);
    U32 code = P::s_ok;
    if (n + 1 != length || !storage_server::valid_path(path)) code = P::s_bad_request;
    else if (file_engine::decide_engine(file_engine::op_read, path) != file_engine::allow) code = P::s_refused;
    else if (!a_serving()) code = P::s_link;
    else if ((code = fc::mount_ready(mounted)) == P::s_ok) {
        const fc::Reply o = fc::open(path, 0); // op 0x29, O_RDONLY
        if (o.outcome) {
            if (o.outcome == fc::link) mounted = fc::mounted_stale; // A may still answer it
            code = fc::status(o.outcome);
        } else if (o.value < 0) code = o.error == fc::emfile ? P::s_storage : P::s_not_found;
        else {
            for (U32 i = 0; i <= n; ++i) hash_path[i] = path[i]; // (n < max_path: valid_path)
            hash_active = 1;
            hash_seq = seq;
            hash_fd = o.value;
            hash_epoch = fc::mount_epoch();
            hash_size = 0;
            hash_out = 0;
            hash_half = 0;
            hash_sha().reset();
            return hash_turn(); // the first slice now; the reply once the reads reach the end
        }
    }
    result.last_status = code;
    status_only(P::t_hash_file, seq, code);
}
}
