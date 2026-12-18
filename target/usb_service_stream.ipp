// Part of usb_service.cpp, included there at this point: not compiled alone.
// #4: streamed, replace-safe file writes (file.write_begin / write_data / write_end, protocol 1.18). The bytes go
// straight into A's storage, a piece at a time, as /yaffs2/xy-forever/tmp/put-<size>-<crc> (file_engine::upload_name):
// no staging, so any size fits. At the end B checks the received bytes' CRC-32, reads the file back over the read path
// and compares its CRC-32 and SHA-256 (#419: one read-back giving both, the SHA-256 in the reply, so a host needs no
// file.hash after it; A gets no new stock call), then asks A to rename it onto the target with
// rename_over: A checks the upload's size against its name and replaces the target in one yaffs rename
// (storage_server_marker.ipp rename_now). A cut cable or a power cut leaves the target old or new; only the tmp file
// can be left, and it is removed when the abandoned write is noticed (stream_turn, the next write_begin) or at the
// next USB start (boot_sweep_turn).
volatile U32 stream_open __attribute__((section(".data"))) = 0;       // a streamed write is in progress
volatile U32 stream_done __attribute__((section(".data"))) = 0;       // the last write_end succeeded (its retry: ok)
volatile U32 stream_ms __attribute__((section(".data"))) = 0;         // now() at the last piece
volatile U32 stream_ending __attribute__((section(".data"))) = 0; // #416: write_end's checks run (the screen moves)
int stream_fd __attribute__((section(".data"))) = -1;
uint32_t stream_size __attribute__((section(".data"))) = 0, stream_crc __attribute__((section(".data"))) = 0;
uint32_t stream_received __attribute__((section(".data"))) = 0, stream_running __attribute__((section(".data"))) = 0;
uint32_t stream_back __attribute__((section(".data"))) = 0, stream_error __attribute__((section(".data"))) = 0;
uint8_t stream_sha[32] __attribute__((section(".data"))) = {0};
uint8_t stream_back_sha[32] __attribute__((section(".data"))) = {0}; // #419: the read-back's (zero: not read)
char stream_tmp[file_engine::upload_bytes] __attribute__((section(".data"))) = {0};
char stream_target[file_engine::max_path] __attribute__((section(".data"))) = {0};
U32 stream_hash_storage[(sizeof(xyf_core::hash::Sha256) + 3) / 4] __attribute__((section(".data"))) = {0};
xyf_core::hash::Sha256& stream_hash() { return *reinterpret_cast<xyf_core::hash::Sha256*>(stream_hash_storage); }
static const U32 stream_idle_ms = 5000; // below window_settle_ms: B abandons first
// #327: the last piece's write left out on A (file_client::write_start: its bytes), so B takes the next piece from
// USB while A writes, as MTP's writes (#144). Collected (stream_collect) at the next piece, at write_end, before any
// other request (home_receive_chunk) and at the end of home_receive: never left out past the serial requests.
// stream_failed: a left write's failure found after its piece was answered, reported by the next write_data or
// write_end instead of s_state.
#if defined(XYF_MTP_SESSION)
bool mtp_busy(); // usb_service_mtp_session.ipp
#endif
uint32_t stream_left __attribute__((section(".data"))) = 0;
uint32_t stream_failed __attribute__((section(".data"))) = 0;

// An upload is in progress: a staging still receiving, or a streamed write.
bool uploading() { return (put_expected && result.put_received != put_expected) || stream_open; }

// Closes the tmp file and removes it (bounded requests; a request left out: it stays for the sweep).
U32 stream_collect() {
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
void stream_abandon() {
    if (!stream_open) return;
    stream_open = 0;
    stream_collect(); // the write left out first: its answer no longer matters
    if (mounted == file_client::mounted_stale) return;
    file_client::close_write(stream_fd, mounted);
    file_client::remove_partial(stream_tmp, mounted);
    writes_due = 1;
    writes_ms = now();
}
void stream_turn() { // the menu loop: a write left without data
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
    else if ((code = enter_writes()) == P::s_ok) {
        storage_used = 1;
        stream_size = P::get32(payload + n + 1);
        stream_crc = P::get32(payload + n + 5);
        for (U32 i = 0; i != 32; ++i) stream_sha[i] = payload[n + 9 + i];
        for (U32 i = 0; i <= n; ++i) stream_target[i] = path[i];
        file_engine::upload_name(stream_tmp, stream_size, stream_crc);
        say("Writing a file...", path, "Do not unplug or power off.");
        code = file_client::open_write(stream_tmp, stream_fd, mounted); // op 8, mkdir -p, open "wb"
        if (code == P::s_ok && (code = file_client::make_folders(path, mounted)) != P::s_ok) {
            if (mounted != file_client::mounted_stale) file_client::close_write(stream_fd, mounted);
        }
        if (code == P::s_ok) {
            stream_open = 1;
            stream_received = 0;
            stream_running = 0;
        }
        writes_due = 1;
        writes_ms = stream_ms = now();
    }
    result.last_status = code;
    status_only(P::t_write_begin, seq, code);
}

// FILE_WRITE_DATA: u32 offset + bytes, written to the tmp file: left out on A (#327; its answer collected at the next
// piece or before any other request, a failure reported there), else awaited before the reply. Reply: u32 status,
// u32 received.
void write_data(uint8_t seq, const uint8_t* payload, U32 length) {
    if (!stream_open || length < 5) {
        status_only(P::t_write_data, seq, stream_failed ? stream_failed : P::s_state);
        return;
    }
    const U32 offset = P::get32(payload), n = length - 4;
    U32 code = P::s_ok;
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
            stream_running = xyf::crc::update(stream_running, payload + 4, n);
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
}

// FILE_WRITE_END: close, the received bytes' CRC-32, the read-back's CRC-32 and (#419) SHA-256, then A's rename_over
// onto the target. Any failure removes the tmp file. Reply: u32 status, u32 written, u32 read-back CRC, u32 A's error,
// the read-back's SHA-256 (1.40).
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
        stream_hash().reset();
        // #327: A reads the next 8 KiB while B hashes these (read_crc_ahead), when the read-ahead buffer is free (no
        // MTP operation in flight: a package session's write may run beside one); else 4 KiB reads into the reply
        // buffer (free until the reply), one after another.
#if defined(XYF_MTP_SESSION) // the buffer is the MTP slot's top (usb_service_mtp_session.ipp)
        if (code == P::s_ok && !mtp_busy() && !file_client::left_out())
            code = file_client::read_crc_ahead(stream_tmp, stream_size, total, stream_back, mounted, stream_hash());
        else
#endif
            if (code == P::s_ok)
            code =
                file_client::read_crc(stream_tmp, stream_size, total, stream_back, mounted, files + 64, &stream_hash());
        if (code == P::s_ok && (total != stream_size || stream_back != stream_crc)) code = P::s_crc;
        if (code == P::s_ok) { // #419: the stored bytes against write_begin's SHA-256
            if (!stream_hash().finish(digest)) code = P::s_sha;
            else {
                for (U32 i = 0; i != 32; ++i) stream_back_sha[i] = digest.bytes[i];
                if (!sha_equal(digest.bytes, stream_sha)) code = P::s_sha;
            }
        }
        if (code == P::s_ok) code = file_client::rename(stream_tmp, stream_target, stream_error, mounted, true);
        if (code != P::s_ok && mounted != file_client::mounted_stale) file_client::remove_partial(stream_tmp, mounted);
        stream_done = code == P::s_ok;
#if defined(XYF_CONTENT_SWITCH)
        if (stream_done) inbox_put(stream_target);
#endif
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

// FILE_HASH (#327): path NUL. The file read to its end and hashed on B, so a host checks a stored file (a package's
// staged files before publishing) without reading it back over USB. The requests are file.read's (file_client: the
// same path policy, mount, open, read and close; no new stock call), in piece_max reads as the adoption's and MTP's.
// Bounded: at most hash_max bytes (too_large past them), each request within its bound. A read ends at EOF, or with
// finish_read's 1-byte probe before the close (Test 041), as file.read's. Reply: u32 status, u32 size, 32-byte SHA-256.
// #327: when the read-ahead buffer is free (no MTP operation in flight, no request left out), the reads are
// write_end's read-back's (read_ahead): A reads the next 8 KiB while B hashes these. Else 4 KiB reads, one by one.
static const U32 hash_max = 64u << 20;
void hash_file(uint8_t seq, const uint8_t* payload, U32 length) {
    namespace fc = file_client;
    U32 n = 0;
    while (n < length && payload[n]) ++n;
    const char* path = reinterpret_cast<const char*>(payload);
    xyf_core::hash::Sha256 hash;
    xyf_core::hash::Digest digest;
    U32 size = 0, code = P::s_ok;
    auto failed = [](const fc::Reply& r) -> U32 {
        if (r.outcome == fc::link) mounted = fc::mounted_stale; // A may still answer it
        return fc::status(r.outcome);
    };
    if (n + 1 != length || !storage_server::valid_path(path)) code = P::s_bad_request;
    else if (file_engine::decide_engine(file_engine::op_read, path) != file_engine::allow) code = P::s_refused;
    else if (!a_serving()) code = P::s_link;
    else if ((code = fc::mount_ready(mounted)) == P::s_ok) {
        const fc::Reply o = fc::open(path, 0); // op 0x29, O_RDONLY
        if (o.outcome) code = failed(o);
        else if (o.value < 0) code = o.error == fc::emfile ? P::s_storage : P::s_not_found;
#if defined(XYF_MTP_SESSION) // the read-ahead buffer is the MTP slot's top, as write_end's read-back
        else if (!mtp_busy() && !fc::left_out()) {
            bool probe;
            uint32_t total = 0;
            code = fc::read_ahead(o.value, hash_max, total, 0, hash, probe, mounted);
            size = total;
            if (code == P::s_ok && size > hash_max) code = P::s_too_large;
            if (mounted != fc::mounted_stale) fc::finish_read(fc::Open{o.value, probe}, mounted);
            if (code == P::s_ok && !hash.finish(digest)) code = P::s_storage;
        }
#endif
        else {
            uint8_t* const piece = files + 64; // the reply buffer, free until the reply
            for (U32 guard = 0; code == P::s_ok; ++guard) {
                if (guard == hash_max / fc::piece_max + 1) {
                    code = P::s_too_large;
                    break;
                }
                const fc::Reply g = fc::read(o.value, piece, fc::piece_max); // op 0x2a
                if (g.outcome) {
                    code = failed(g);
                    break;
                }
                if (g.value < 0 || U32(g.value) > fc::piece_max) code = P::s_storage;
                else if (!g.value) break; // EOF
                else {
                    hash.update(piece, U32(g.value));
                    size += U32(g.value);
                }
            }
            if (mounted != fc::mounted_stale) fc::finish_read(fc::Open{o.value, code == P::s_too_large}, mounted);
            if (code == P::s_ok && !hash.finish(digest)) code = P::s_storage;
        }
    }
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_hash_file, seq, code);
        return;
    }
    P::put32(files, code);
    P::put32(files + 4, size);
    for (U32 i = 0; i != 32; ++i) files[8 + i] = digest.bytes[i];
    send(P::t_hash_file, seq, files, 40);
}
