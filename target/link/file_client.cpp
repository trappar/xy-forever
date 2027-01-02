#if defined(XYF_SIM)
#include "link/ble_journal.hpp"
#endif
#include "link/file_client.hpp"
#include "platform/hw.hpp"
#include "link/file_engine.hpp"
#include "usb/usb_proto.hpp"
#include "link/managed_blob_link.hpp"
#include "../../native/hash.hpp"
#include "platform/boot_services.hpp"
// Processor B's file client (see file_client.hpp).
namespace xy_forever { namespace file_client {
uint32_t bound_ms(uint32_t op, uint32_t argument) {
    const bool change = op == 8 || op == 9 || op == 0x25 || op == 0x26 || op == 0x27 || op == 0x2b || op == 0x2d ||
                        (op == 0x29 && argument) ||
                        (op == 0x21 && (argument == file_engine::rename_to || argument == file_engine::rename_over ||
                                        argument == file_engine::rename_upload));
    return change ? change_ms : request_ms;
}
uint32_t status(uint32_t outcome) { return outcome == refused ? xyf::usbp::s_refused : xyf::usbp::s_link; }
uint32_t change_status(uint32_t error) {
    return error == enoent    ? xyf::usbp::s_not_found :
           error == eacces    ? xyf::usbp::s_refused :
           error == enotempty ? xyf::usbp::s_state :
                                xyf::usbp::s_storage;
}
uint32_t rename_status(uint32_t error) { return error == eexist ? xyf::usbp::s_state : change_status(error); }
uint32_t list_entry(const uint8_t* entry, bool have_record, const uint8_t* record, uint8_t* out, uint32_t room) {
    uint32_t n = 0;
    while (n != max_name && entry[11 + n]) ++n;
    if (6 + n > room) return 0;
    uint32_t kind = entry[10] == 4 ? 1 : entry[10] == 8 ? 0 : 2;          // yaffs DT_DIR, DT_REG
    uint32_t size = 0;
    if (have_record) {
        const uint32_t mode = xyf::usbp::get32(record + 8) & 0xf000u;
        kind = entry[10] == 10 ? 2 : mode == 0x4000u ? 1 : mode == 0x8000u ? 0 : 2;   // a link (DT_LNK) stays
    }                                                                     // other: stat follows it, removals never do
    if (have_record && !kind) size = xyf::usbp::get32(record + 0x1c);
    out[0] = uint8_t(kind);
    xyf::usbp::put32(out + 1, size);
    out[5] = uint8_t(n);
    for (uint32_t i = 0; i != n; ++i) out[6 + i] = entry[11 + i];
    return 6 + n;
}
uint32_t readdir_result(int32_t value) { return !value ? folder_end : value == -1 ? folder_error : folder_entry; }
bool child_path(const char* folder, const char* name, char* out) {
    uint32_t k = 0;
    for (; folder[k]; ++k) {
        if (k + 1 >= file_engine::max_path) return false;
        out[k] = folder[k];
    }
    if (!k || out[k - 1] != '/') {
        if (k + 1 >= file_engine::max_path) return false;
        out[k++] = '/';
    }
    for (uint32_t i = 0; name[i]; ++i) {
        if (k + 1 >= file_engine::max_path) return false;
        out[k++] = name[i];
    }
    out[k] = 0;
    return true;
}
bool fat_temp_path(const char* target, const char* name, char* out) {
    uint32_t slash = 0, n = 0;
    for (; target[n]; ++n)
        if (target[n] == '/') slash = n;
    if (!n || slash + 1 == n) return false; // no file name
    uint32_t i = 0; // the target's name is the temporary one (FAT: ASCII case aside)
    for (; name[i] && slash + 1 + i < n; ++i) {
        const char a = target[slash + 1 + i], b = name[i];
        if ((a >= 'A' && a <= 'Z' ? char(a + 32) : a) != b) break;
    }
    if (!name[i] && slash + 1 + i == n) return false;
    for (uint32_t k = 0; k != slash; ++k) out[k] = target[k];
    out[slash] = 0;
    return child_path(out, name, out); // the target's folder, in place
}
}}

#if defined(__bfin__) || defined(XYF_SIM)
#include "link/peer_services.hpp"
#include "link/storage_server.hpp"
#include "boot/boot.hpp"
#include "platform/crc32.hpp"
#include "platform/copy.hpp"
#include "spans/span_check.hpp"
#include "ui/key_ui.hpp"             // where B waits
namespace xy_forever { namespace file_client {
volatile uint32_t library_touched XYF_DATA = 0, mods_touched XYF_DATA = 0;
namespace {
using peer_services::Stock121PeerSession;
typedef unsigned int U32;
// The builder allows the five request builders only through this namespace's wrappers (xyf_build.py).
XYF_STOCK_WRAPPER
using xyf::hw::cache_lines;
uint8_t* data() { return XYF_PTR(uint8_t*, data_buffer); }
const char* path_copy() { return XYF_PTR(const char*, path_buffer); }
// The stock code the client's requests run through: the peer session's own spans 0 and 1 (the
// request builders and the master's request path 889f4d00..889f9300, the request class tables).
const U32 spans[][3] = {
    {0x889f4d00u, 0x4600u, 0x291f969du},
    {0x11906eecu, 0xbc8u, 0x05c25906u},
};

Reply outcome(uint32_t o) {
    const Reply r = {o, -1, 0};
    return r;
}
// the one request the client leaves out for its owner to collect (unmount_start, mkdir_start, write_start):
// its session, when it left and its bound (left_session 0: none). Any other request's claim collects it first
// (waiting up to its bound, as its owner would) and keeps its answer here (left_kept) until the owner asks: the slot
// and B's copy of the last answer (xyf_boot::link_answer) are reused by the next request.
Stock121PeerSession* volatile left_session XYF_DATA = 0;
volatile U32 left_start XYF_DATA = 0;
volatile U32 left_bound XYF_DATA = 0;
volatile U32 left_kept XYF_DATA = 0;
volatile uint32_t left_value XYF_DATA = 0;
volatile uint32_t left_error XYF_DATA = 0;
volatile U32 answers XYF_DATA = 0; // answered
volatile U32 a_rpc XYF_DATA = 0;  // A takes B's file requests (rpc_entered)
const U32 op_command = 0x18;                                  // the partition select that carries a command item
Reply await_answer(Stock121PeerSession& session, U32 bound, U32 start = xyf_boot::clock_ms());
// The session with its slot free and a zeroed request object, or why not.
U32* claim(Stock121PeerSession*& session, Reply& why, U32 op) {
    if (op != op_command && !a_rpc && serving() != xyf::usbp::s_ok) { // A back in its file requests first
        why = outcome(xyf_boot::link_lost() ? lost : link);
        session = 0;
        return 0;
    }
    if (left_session && !left_kept) { // the left one first, with its own bound: a slow card may take a second for it
        const Reply r = await_answer(*left_session, left_bound, left_start);
        if (r.outcome) {
            why = r;
            session = 0;
            return 0;
        }
        left_value = uint32_t(r.value); // kept for its owner
        left_error = r.error;
        left_kept = 1;
    }
    session = xyf_boot::link_claim(); // what else is out: an echo, a request past its bound (bounded: answer_ms)
    if (session && !session->filing()) count_answer();
    U32* request = session ? session->request_slot() : 0;
    if (!request) why = outcome(xyf_boot::link_lost() ? lost : busy);
    return request;
}
// Submit the built request (done: it left), or busy.
Reply submit(Stock121PeerSession& session, U32 op) {
    if (session.send_request(op) != peer_services::Result::waiting) return outcome(busy);
    xyf_boot::link_sent();
    const Reply r = {done, 0, 0};
    return r;
}
// A's answer once it came; else one poll: lost, link past bound ms since start
// (the request stays out), or busy (still waiting).
Reply answer(Stock121PeerSession& session, U32 start, U32 bound) {
    if (!session.filing()) {                                            // B's poll kept its answer
        uint32_t value, error;
        xyf_boot::link_answer(value, error);
        const Reply r = {done, int32_t(value), error};
        count_answer();
        return r;
    }
    return outcome(!xyf_boot::link_step() ? lost : xyf_boot::clock_ms() - start > bound ? link : busy);
}
// Wait for A's answer to the request that left at start (default: just now), at most bound ms after it.
Reply await_answer(Stock121PeerSession& session, U32 bound, U32 start) {
    const key_ui::Where where(xyf::where::file_answer);
    for (;;) {
        const Reply r = answer(session, start, bound);
        if (r.outcome != busy) return r;
        where.wait();
    }
}
// Submit the built request and wait for A's answer.
Reply send(Stock121PeerSession& session, U32 op, U32 bound) {
    const Reply s = submit(session, op);
    return s.outcome ? s : await_answer(session, bound);
}
bool allowed(const char* path, file_engine::Operation op) {
    return file_engine::decide_engine(op, path) == file_engine::allow;   // never sent otherwise
}
// The path into the client's buffer, only once the slot is claimed: a request left out after its
// bound still points at path_buffer, and the stock driver reads the path (and its length) only when
// it sends it, which may be later.
void place(const char* path) {
    char* to = XYF_PTR(char*, path_buffer);
    U32 k = 0;
    for (; path[k]; ++k) to[k] = path[k];                               // < max_path: decide_engine checked
    to[k] = 0;
}

// A partition-class request built and submitted (done), or why not.
volatile U32 mounts_sent XYF_DATA = 0;   // mount_epoch
volatile U32 sealed_open XYF_DATA = 0;   // blob_open
Reply partition_out(Stock121PeerSession*& session, U32 op, U32 a0, U32 a1, U32 a2) {
    Reply why;
    U32* request = claim(session, why, op);
    if (!request) return why;
    if (op == 8 || op == 9) mounts_sent = mounts_sent + 1;              // A's handles for B may change (mount_epoch)
    if (op == 9) sealed_open = 0;
    stock<0x889f87d4u, void>(request, op, a0, a1, a2);                  // partition class
    return submit(*session, op);
}
Reply partition(U32 op, U32 a0, U32 a1, U32 a2) {
    Stock121PeerSession* session = 0;
    const Reply s = partition_out(session, op, a0, a1, a2);
    return s.outcome ? s : await_answer(*session, bound_ms(op, a0));
}
// A request built and submitted, left out for its owner (left_poll), or why not (busy: one is left already).
Reply leave(Stock121PeerSession* session, const Reply& submitted, U32 bound) {
    if (!submitted.outcome) {
        left_session = session;
        left_start = xyf_boot::clock_ms();
        left_bound = bound;
        left_kept = 0;
    }
    return submitted;
}
// Whether a path-class request changes something: unlink, mkdir, rmdir, the renames and links (0x21), a write open.
bool changes(U32 op, U32 argument) { return op == 0x21u || (op >= 0x25u && op <= 0x27u) || (op == 0x29u && argument); }
// What A's library scan reads: the entries, the queued firmware, the startup firmware.
bool library_path(const char* path) {
    static const char* const names[3] = {"firmware", "inbox", "config.json"};
    static const char root[] = "/yaffs2/xy-forever/";
    const auto starts = [](const char* s, const char* with) {
        while (*with && *s == *with) ++s, ++with;
        return *with ? static_cast<const char*>(0) : s;
    };
    const char* name = starts(path, root);
    for (U32 i = 0; name && i != 3; ++i) {
        const char* rest = starts(name, names[i]);
        if (rest && (!*rest || *rest == '/')) return true;
    }
    return false;
}
// Open-XY's own folder, or what holds it (a folder renamed or removed).
bool mods_path(const char* path) {
    static const char root[] = "/yaffs2/open-xy";
    U32 i = 0;
    while (root[i] && path[i] == root[i]) ++i;
    return !root[i] && (!path[i] || path[i] == '/');
}
// A path-class request (the only call site of its builder, behind the policy check). left: only
// submitted (*left: its session; the caller polls the answer), else A's answer awaited. sent: the bytes that go
// instead of path (rename_upload's, file_engine::join_upload; path is its target, checked).
Reply path_request(const char* path, file_engine::Operation policy, U32 op, U32 argument,
                   Stock121PeerSession** left = 0, const char* sent = 0, U32 bound = 0) {
    if (!allowed(path, policy)) return outcome(refused);
    Stock121PeerSession* session;
    Reply why;
    U32* request = claim(session, why, op);
    if (!request) return why;
    if (changes(op, argument)) {
        if (library_path(path)) library_touched = 1;
        else if (mods_path(path)) mods_touched = 1;
    }
    if (sent) path = sent;                                              // (its target passed the check above)
    place(path);
    stock<0x889f8d22u, void>(request, op, path_copy(), argument, 0u);   // path class (flushes the path)
    if (left) {
        *left = session;
        return submit(*session, op);
    }
    return send(*session, op, bound ? bound : bound_ms(op, argument));
}
Reply query(const char* path, U32 op, uint8_t* out, U32 bytes) {
    if (!allowed(path, file_engine::op_stat)) return outcome(refused);
    Stock121PeerSession* session;
    Reply why;
    U32* request = claim(session, why, op);
    if (!request) return why;
    place(path);
    stock<0x889f8e36u, void>(request, op, path_copy(), 0u, 0u, data(), bytes);   // query class
    const Reply r = send(*session, op, bound_ms(op, 0));
    if (r.outcome == done) {
        cache_lines(data_buffer, bytes, true);
        xyf::bytes::copy(out, data(), bytes);
    }
    return r;
}
}

uint32_t answered() { return answers; }
void count_answer() { answers = answers + 1; }

uint32_t identity() { return xyf::spans::mismatch(spans); }

Reply mount() { return partition(8, 0, 0, 0); }
uint32_t mount_epoch() { return mounts_sent; }
Reply unmount() { return partition(9, 0, 0, 0); }
#if defined(XYF_SIM)
Reply close_ble_job() { return partition(9, ble_journal::flush_request, 0, 0); }
#endif
bool left_out() { return left_session != 0; }
bool left_ready() { return !left_session || left_kept || !left_session->filing(); }
Reply left_poll(bool wait) {
    Stock121PeerSession* session = left_session;
    if (!session) return outcome(refused);
    Reply r;
    if (left_kept) {
        r.outcome = done;
        r.value = int32_t(left_value);
        r.error = left_error;
    } else if (wait) r = await_answer(*session, left_bound, left_start);
    else r = answer(*session, left_start, left_bound);
    if (r.outcome != busy) {
        left_session = 0;
        left_kept = 0;
    }   // past its bound (link): out, no owner now
    return r;
}
Reply unmount_start() {
    if (left_session) return outcome(busy);
    Stock121PeerSession* session = 0;
    const Reply s = partition_out(session, 9, 0, 0, 0);
    return leave(session, s, bound_ms(9, 0));
}
Reply unmount_poll() { return left_poll(false); }
Reply mkdir_start(const char* path) {
    if (left_session) return outcome(busy);
    Stock121PeerSession* session = 0;
    const Reply s = path_request(path, file_engine::op_mkdir, 0x26, 0, &session);   // as mkdir, not awaited
    return leave(session, s, bound_ms(9, 0));                            // collected by unmount_poll
}
Reply unlink_start(const char* path) {
    if (left_session) return outcome(busy);
    Stock121PeerSession* session = 0;
    const Reply s = path_request(path, file_engine::op_unlink, 0x25, 0, &session); // as unlink, not awaited
    return leave(session, s, bound_ms(0x25, 0));                         // collected by unmount_poll
}
Reply seek(int fd, int offset) { return partition(0x2c, U32(fd), U32(offset), 0); }
Reply close(int fd) { return partition(0x2d, U32(fd), 0, 0); }
Reply closedir(uint32_t folder) { return partition(0x30, folder, 0, 0); }
Reply open(const char* path, uint32_t flags) {
    return path_request(path, flags ? file_engine::op_write : file_engine::op_read, 0x29, flags);
}
Reply mkdir(const char* path) { return path_request(path, file_engine::op_mkdir, 0x26, 0); }
Reply unlink(const char* path) { return path_request(path, file_engine::op_unlink, 0x25, 0); }
Reply rmdir(const char* path) { return path_request(path, file_engine::op_rmdir, 0x27, 0); }
Reply load_blobs() {
    return path_request(file_engine::blob_folder, file_engine::op_stat, 0x21, file_engine::load_blobs);
}
Reply opendir(const char* path) { return path_request(path, file_engine::op_list, 0x2e, 0); }
Reply stat(const char* path, uint8_t* record) { return query(path, 0x22, record, record_bytes); }
// A failed request's status. Past its bound (link) it stays out: A may still answer it (an open: a handle B never
// closes), so the mount is stale.
static uint32_t stale_if_link(const Reply& r, volatile uint32_t& mounted) {
    if (r.outcome == link) mounted = mounted_stale;
    return status(r.outcome);
}
uint32_t open_failed(const char* path, bool folder, uint32_t error, volatile uint32_t& mounted) {
    if (error == emfile) return xyf::usbp::s_storage;
    if (!folder && error == enoent) return xyf::usbp::s_not_found; // (opendir's errno may be an older one)
    uint8_t record[record_bytes];
    const Reply r = stat(path, record);
    if (r.outcome) return stale_if_link(r, mounted);
    if (!r.value || r.error != enoent) return xyf::usbp::s_storage;
    return folder ? missing(path, mounted) : xyf::usbp::s_not_found;
}
Reply statfs(const char* path, uint8_t* space) { return query(path, 0x23, space, space_bytes); }
// A read request into dest (count bytes, the client's own buffer: data_buffer or stream_buffer) built and submitted
// (done), or why not. A streams the reply back in 0x1000-byte bodies.
Reply read_out(Stock121PeerSession*& session, int fd, U32 dest, uint32_t count) {
    Reply why;
    U32* request = claim(session, why, 0x2au);
    if (!request) return why;
    cache_lines(dest, count, true);                                      // no dirty line over what A sends
    stock<0x889f6c5cu, void>(request, 0x2au, U32(fd), U32(count), XYF_PTR(uint8_t*, dest), 0x1000u);
    return submit(*session, 0x2a);
}
Reply read(int fd, uint8_t* out, uint32_t count) {
    if (!count || count > piece_max) return outcome(refused);
    Stock121PeerSession* session = 0;
    const Reply s = read_out(session, fd, data_buffer, count);
    const Reply r = s.outcome ? s : await_answer(*session, bound_ms(0x2a, 0));
    if (r.outcome == done && r.value > 0) {
        cache_lines(data_buffer, count, true);
        if (out) xyf::bytes::copy(out, data(), U32(r.value) < count ? U32(r.value) : count);
    }
    return r;
}
// A write request built and submitted (done), or why not.
Reply write_out(Stock121PeerSession*& session, int fd, const uint8_t* bytes, uint32_t count) {
    if (!count || count > piece_max) return outcome(refused);
    Reply why;
    U32* request = claim(session, why, 0x2bu);
    if (!request) return why;
    xyf::bytes::copy(data(), bytes, count);
    stock<0x889f8c10u, void>(request, 0x2bu, U32(fd), U32(count), data(), U32(count));   // write class (flushes)
    return submit(*session, 0x2b);
}
Reply write(int fd, const uint8_t* bytes, uint32_t count) {
    Stock121PeerSession* session = 0;
    const Reply s = write_out(session, fd, bytes, count);
    return s.outcome ? s : await_answer(*session, bound_ms(0x2b, 0));
}
Reply write_start(int fd, const uint8_t* bytes, uint32_t count) {
    if (left_session) return outcome(busy);
    Stock121PeerSession* session = 0;
    const Reply s = write_out(session, fd, bytes, count);
    return leave(session, s, bound_ms(0x2b, 0));                         // left_poll collects it
}
Reply read_start(int fd, uint32_t at, uint32_t count) {
    if (!count || count > stream_max || at % 32 || at > stream_capacity - count) return outcome(refused);
    if (left_session) return outcome(busy);
    Stock121PeerSession* session = 0;
    const Reply s = read_out(session, fd, stream_buffer + at, count);
    return leave(session, s, bound_ms(0x2a, 0));                         // left_poll collects it
}
const uint8_t* stream(uint32_t at, uint32_t count) {
    if (at <= stream_capacity && count <= stream_capacity - at) cache_lines(stream_buffer + at, count, true);
    return XYF_PTR(const uint8_t*, stream_buffer + at);
}
Reply ReadAhead::next(int fd, bool more, const uint8_t*& bytes, uint8_t* spare) {
    Reply r = {done, 0, 0};
    if (ended) return r;
    const bool single = !out && (!more || left_out());
    const U32 count = single ? piece_max : piece, at = base + half * piece;
    if (single) r = read(fd, spare, count);
    else {
        if (!out) r = read_start(fd, at, count);
        out = 0;
        if (!r.outcome) r = left_poll(true); // bounded (op 0x2a's bound)
    }
    if (r.outcome) return r;
    if (r.value < 0 || U32(r.value) > count) {
        r.value = -1;
        return r;
    }
    ended = U32(r.value) != count;
    if (single) {
        bytes = spare ? spare : data();
        return r;
    }
    half ^= 1u;
    if (more && !ended) { // A reads on while B takes these
        const Reply s = read_start(fd, base + half * piece, piece);
        if (s.outcome) return s;
        out = 1;
    }
    bytes = stream(at, U32(r.value)); // its lines invalidated
    return r;
}
Reply ReadAhead::drop() {
    const Reply r = out ? left_poll(true) : outcome(done);
    out = 0;
    return r;
}
Reply stage_blob_link(const char* temporary, const uint8_t* hash) {
    namespace ml = managed_blob_link;
    char frame[ml::frame_bytes];
    if (!ml::encode(temporary, hash, frame)) return outcome(refused);
    return path_request(temporary, file_engine::op_write, 0x21, ml::version << 24 | ml::tag | ml::stage, 0, frame,
                        change_ms);
}
Reply adopt_blob(const char* path, const uint8_t* hash) {
    namespace ml = managed_blob_link;
    char frame[file_engine::max_path];
    if (!ml::encode_adopt(path, hash, frame)) return outcome(refused);
    return path_request(path, file_engine::op_write, 0x21, ml::version << 24 | ml::tag | ml::adopt, 0, frame,
                        change_ms);
}
Reply close_blob() {
    namespace ml = managed_blob_link;
    const Reply r =
        path_request("/yaffs2", file_engine::op_stat, 0x21, ml::version << 24 | ml::tag | ml::close, 0, 0, change_ms);
    if (!r.outcome) sealed_open = 0;
    return r;
}
bool blob_open() { return sealed_open != 0; }
Reply create_blob(const char* path, bool writable) {
    namespace ml = managed_blob_link;
    if (!ml::scratch_path(path)) return outcome(refused);
    const Reply r = path_request(path, file_engine::op_write, 0x21,
                                 ml::version << 24 | ml::tag | (writable ? ml::restore : ml::create), 0, 0, change_ms);
    if (!r.outcome && r.value == xyf::usbp::s_ok) sealed_open = 1;
    return r;
}
Reply copy_source(const char* path) {
    namespace ml = managed_blob_link;
    return path_request(path, file_engine::op_read, 0x21, ml::version << 24 | ml::tag | ml::source);
}
// Sector 0x2f: a readdir (one entry or a page), or a stock copy. Every answer has the requested size.
static Reply page_request(uint32_t handle, U32 asked, U32 bytes, U32 buffer = data_buffer) {
    Stock121PeerSession* session;
    Reply why;
    U32* request = claim(session, why, 0x2fu);
    if (!request) return why;
    stock<0x889f88acu, void>(request, 0x2fu, handle, asked, XYF_PTR(uint8_t*, buffer),
                             bytes);      // sector class (invalidates)
    const Reply r = send(*session, 0x2f, bound_ms(0x2f, 0));
    if (r.outcome == done) cache_lines(buffer, bytes, true);
    return r;
}
Reply copy_piece(xyf_core::hash::Sha256& sha) {
    namespace ml = managed_blob_link;
    // Only between source and read-back, with no other user of the stream buffer.
    static_assert(ml::copy_bytes <= stream_capacity, "copy reply fits");
    Reply r = page_request(ml::copy_handle, ml::copy_page, ml::copy_bytes, stream_buffer);
    if (!r.outcome && r.value >= 0) {
        if (U32(r.value) > ml::copy_bytes || !sha.update(XYF_PTR(const uint8_t*, stream_buffer), U32(r.value)))
            return outcome(refused);
        if (U32(r.value) < ml::copy_bytes) r.value = 0; // short only at EOF
    }
    return r;
}
Reply put_blob(const uint8_t* data, uint32_t count) { return write(int(managed_blob_link::put_handle), data, count); }
Reply put_blob_start(const uint8_t* data, uint32_t count) {
    return write_start(int(managed_blob_link::put_handle), data, count);
}
Reply readdir(uint32_t folder, uint8_t* entry) {
    const Reply r = page_request(folder, 0, entry_bytes);
    if (r.outcome == done) xyf::bytes::copy(entry, data(), entry_bytes);
    return r;
}

volatile U32 command_sequence XYF_DATA = 0;
Reply serving_start(uint32_t& expected_ack) {
    if (left_session) return outcome(busy);
    const U32 value = peer_services::command_value(storage_server::command_item, ++command_sequence);
    expected_ack = peer_services::command_ack(value);
    Stock121PeerSession* session = 0;
    const Reply s = partition_out(session, op_command, value, 0, 0);
    return leave(session, s, request_ms);
}
uint32_t serving() {
    const U32 value = peer_services::command_value(storage_server::command_item, ++command_sequence);
    const Reply r = partition(op_command, value, 0, 0);                  // a command item, bounded
    a_rpc = !r.outcome && U32(r.value) == peer_services::command_ack(value);
    if (r.outcome) return status(r.outcome);
    return a_rpc ? xyf::usbp::s_ok : xyf::usbp::s_link;
}
void rpc_entered() { a_rpc = 1; }
void rpc_left() { a_rpc = 0; }

// B's op-8 state before a request: a request past its bound (stale) is closed first (op 9: A closes
// B's files and folders), then op 8 (A's read-only mount) when not mounted.
uint32_t mount_ready(volatile uint32_t& mounted) {
    if (mounted == mounted_stale) {                                      // a request ran out its bound
        const Reply u = unmount();                                       // op 9: A closes B's files and folders
        if (u.outcome) return status(u.outcome);
        mounted = 0;
    }
    if (!mounted) {
        const Reply m = mount();                                         // op 8 (a: read-only mount)
        if (m.outcome) return status(m.outcome);
        if (m.value) return xyf::usbp::s_storage;
        mounted = 1;
    }
    return xyf::usbp::s_ok;
}

uint32_t read_file(const char* path, uint32_t offset, bool ranged, uint8_t* out, uint32_t capacity, uint32_t& bytes,
                   volatile uint32_t& mounted, Open* left) {
    bytes = 0;
    if (left) {
        left->fd = -1;
        left->probe = false;
    }
    if (!storage_server::valid_path(path)) return xyf::usbp::s_bad_request;
    if (file_engine::decide_engine(file_engine::op_read, path) != file_engine::allow) return xyf::usbp::s_refused;
    const uint32_t ready = mount_ready(mounted);
    if (ready != xyf::usbp::s_ok) return ready;
    const Reply o = open(path, 0);                                       // op 0x29, O_RDONLY
    if (o.outcome) return stale_if_link(o, mounted);
    if (o.value < 0) return open_failed(path, false, o.error, mounted);
    const int fd = o.value;
    U32 code = xyf::usbp::s_ok;
    if (offset) {
        const Reply k = seek(fd, int(offset));                           // op 0x2c SEEK_SET
        if (k.outcome) return stale_if_link(k, mounted);
        if (k.value != int(offset)) code = xyf::usbp::s_range;
    }
    for (U32 guard = 0; guard != 4096 + (capacity >> 10) && code == xyf::usbp::s_ok; ++guard) {   // 7 MiB copies
        const U32 room = capacity - bytes;
        uint8_t probe[4];
        // Range full: the 1-byte probe still runs (ranged reads that closed right after
        // a full read hung a after four; reads ending with a probe or EOF never did). A ranged
        // read's probe decides nothing: with left, it runs in finish_read, before the close.
        if (!room && ranged && left) {
            left->fd = fd;
            left->probe = true;
            return code;
        }
        const U32 want = !room ? 1u : room < piece_max ? room : piece_max;
        const Reply g = read(fd, room ? out + bytes : probe, want);      // op 0x2a
        if (g.outcome) return stale_if_link(g, mounted);
        if (g.value < 0) {
            code = xyf::usbp::s_storage;
            break;
        }
        if (!g.value) break;
        if (!room) {
            code = ranged ? xyf::usbp::s_ok : xyf::usbp::s_too_large;
            break;
        }
        bytes += U32(g.value);
        if (U32(g.value) < want) break;                                  // short only at the end of the file
    }
    if (left) {
        left->fd = fd;
        return code;
    }                            // closed in finish_read
    const Reply c = close(fd);                                           // op 0x2d
    if (c.outcome) return stale_if_link(c, mounted);
    return code;
}
void finish_read(const Open& left, volatile uint32_t& mounted) {
    if (left.fd < 0) return;
    uint8_t probe[4];
    if (left.probe && read(left.fd, probe, 1).outcome == link) {
        mounted = mounted_stale;
        return;
    }   // op 0x2a
    if (close(left.fd).outcome == link) mounted = mounted_stale;                                       // op 0x2d
}

namespace {
// One page of an open folder in one request (file_engine::list_page), past its next skip entries. last: the caller closes
// the folder after it.
uint32_t folder_page(uint32_t folder, const char* path, uint32_t skip, bool last, uint8_t* out, uint32_t room,
                     uint32_t& count, uint32_t& bytes, uint32_t& more, volatile uint32_t& mounted) {
    namespace fe = file_engine;
    if (room > fe::list_bytes) room = fe::list_bytes;
    count = bytes = 0;
    const Reply r = page_request(
        folder, fe::list_page | (last ? fe::list_last : 0) | room << fe::list_room_shift | skip, fe::list_bytes);
    if (r.outcome) return stale_if_link(r, mounted);
    const U32 value = U32(r.value), n = value & 0xfffu, entries = value >> fe::list_count_shift & 0xfffu;
    if (r.value <= 0 || !(value & fe::list_page_ok) || n > room || entries > fe::list_count_max)
        return xyf::usbp::s_storage;
    more = !(value & fe::list_ended);
    xyf::bytes::copy(out, data(), n);
    for (U32 at = 0; count != entries; ++count) {
        if (at + 6 > n || at + 6 + out[at + 5] > n) return xyf::usbp::s_storage;
        uint8_t* const e = out + at;
        at += 6 + e[5];
        if (e[0]) continue;                  // not a file
        char name[max_name + 1], child[fe::max_path];
        for (U32 i = 0; i != e[5]; ++i) name[i] = char(e[6 + i]);
        name[e[5]] = 0;
        if (child_path(path, name, child) && allowed(child, fe::op_stat)) continue;
        e[0] = 0;                                                        // a file whose stat B would refuse: size 0
        xyf::usbp::put32(e + 1, 0);
    }
    bytes = n;
    return xyf::usbp::s_ok;
}
}

// Its folder's names, a page a request. A folder that does not open: is that one missing?
uint32_t missing(const char* path, volatile uint32_t& mounted) {
    char at[file_engine::max_path];
    U32 n = 0;
    for (; path[n] && n != sizeof(at) - 1; ++n) at[n] = path[n];
    for (;;) {
        while (n && at[n - 1] == '/') --n;
        at[n] = 0;
        while (n && at[n - 1] != '/') --n;
        if (n < 2) return xyf::usbp::s_storage; // (the volume itself)
        const char* const name = at + n;
        at[--n] = 0;
        const Reply d = opendir(at);
        if (d.outcome) return stale_if_link(d, mounted);
        if (!d.value || d.value == -1) continue;
        uint8_t page[2 * (6 + max_name)];
        uint32_t count = 0, more = 1, bytes = 0, code = xyf::usbp::s_ok;
        bool found = false;
        while (more && !found && code == xyf::usbp::s_ok) {
            code = folder_page(U32(d.value), at, 0, false, page, sizeof(page), count, bytes, more, mounted);
            for (U32 e = 0; e < bytes && !found; e += 6u + page[e + 5]) {
                U32 k = 0;
                while (k != page[e + 5] && name[k] && char(page[e + 6 + k]) == name[k]) ++k;
                found = k == page[e + 5] && !name[k];
            }
        }
        if (code == xyf::usbp::s_link) return code; // nothing more is sent
        const Reply c = closedir(U32(d.value));
        if (c.outcome) return stale_if_link(c, mounted);
        return code != xyf::usbp::s_ok ? code : found ? xyf::usbp::s_storage : xyf::usbp::s_not_found;
    }
}

uint32_t list(const char* path, uint32_t skip, uint8_t* out, uint32_t capacity, uint32_t& count, uint32_t& more,
              uint32_t& bytes, volatile uint32_t& mounted) {
    count = more = bytes = 0;
    if (file_engine::decide_engine(file_engine::op_list, path) != file_engine::allow) return xyf::usbp::s_refused;
    const uint32_t ready = mount_ready(mounted);
    if (ready != xyf::usbp::s_ok) return ready;
    const Reply d = opendir(path);                                      // op 0x2e
    if (d.outcome) return stale_if_link(d, mounted);
    if (!d.value || d.value == -1) return open_failed(path, true, d.error, mounted); // NULL
    // The whole skip in this one request: about 1 ms an entry the first time after a start, so only a folder of some
    // 5,000 entries read from deep inside could pass the request's bound.
    const U32 code = skip > file_engine::list_skip_max ?
                         U32(xyf::usbp::s_ok) :
                         folder_page(U32(d.value), path, skip, true, out, capacity, count, bytes, more, mounted);
    if (code == xyf::usbp::s_link) return code; // nothing more is sent
    const Reply c = closedir(U32(d.value)); // op 0x30
    if (c.outcome) return stale_if_link(c, mounted);
    return code;
}

uint32_t list_more(uint32_t folder, const char* path, uint8_t* out, uint32_t capacity, uint32_t& count, uint32_t& more,
                   uint32_t& bytes, volatile uint32_t& mounted, uint32_t enough) {
    count = bytes = 0;
    more = 1;
    while (more && count < enough && capacity - bytes >= 6 + max_name) { // room for any entry: none is read and lost
        uint32_t n = 0, got = 0;
        const U32 code = folder_page(folder, path, 0, false, out + bytes, capacity - bytes, n, got, more, mounted);
        if (code != xyf::usbp::s_ok) return code;
        bytes += got;
        count += n;
    }
    return xyf::usbp::s_ok;
}

void release(volatile uint32_t& mounted) {
    if (!mounted) return;
    unmount(); // op 9 (a link error: A closes on its own)
    mounted = 0;
}

#include "file_client_write.ipp" // the write commands
}}
#endif
