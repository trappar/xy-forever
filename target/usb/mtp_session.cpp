#include "usb/mtp_session.hpp"
#include "link/file_client.hpp"
#include "link/storage_server.hpp"
#include "platform/clock.hpp"
#include "usb/usb_proto.hpp"
// The responder's FileOps over B's timed file client (mtp_session.hpp). One request per call (list:
// one file.list page, which is opendir + readdirs + stats + closedir, as the serial file.list's page).
// A request past its bound (link) or a lost link sets link: every later call answers f_link at once.
namespace xy_forever { namespace mtp_session {
namespace C = file_client;
namespace P = xyf::usbp;
uint32_t phase_room(const InPhase& p, uint32_t room) {
    const uint32_t left = p.sent < 4 ? 4 - p.sent : p.length > p.sent ? p.length - p.sent : 0;
    return left && left < room ? left : room;
}
bool phase_zlp(InPhase& p, const uint8_t* data, uint32_t n) {
    bool zlp = false;
    for (uint32_t i = 0; i != n;) {
        if (p.sent < 4) {
            p.head[p.sent++] = data[i++];
            if (p.sent == 4)
                p.length = uint32_t(p.head[0]) | uint32_t(p.head[1]) << 8 | uint32_t(p.head[2]) << 16 |
                           uint32_t(p.head[3]) << 24;
            continue;
        }
        const uint32_t left = p.length > p.sent ? p.length - p.sent : 0;
        const uint32_t take = n - i < left ? n - i : left;
        p.sent += take;
        i += take;
        if (p.sent >= p.length) {                               // the container ended
            zlp = (p.length & (packet_bytes - 1)) == 0;
            p.sent = 0;
            p.length = 0;
        }
    }
    if (p.sent >= 4 && p.sent >= p.length) {                    // a container of only its header (length 4)
        zlp = (p.length & (packet_bytes - 1)) == 0;
        p.sent = 0;
        p.length = 0;
    }
    return zlp;
}
void files_init(Files& f, volatile uint32_t* mounted, uint32_t (*on_change)()) {
    f.mounted = mounted;
    f.on_change = on_change;
    f.link = f.window = f.writing = f.last_change_ms = f.requests = f.data_requests = f.data_bytes = 0;
    f.write_fd = -1;
    f.write_n = 0;
    f.ahead_fd = -1;
    f.ahead_left = f.ahead_half = f.ahead_at = f.ahead_end = f.ahead_asked = 0;
    f.put[0] = 0;
    f.fat = 0;
    f.dir = f.dir_epoch = f.dir_next = f.dir_at = f.dir_end = f.dir_more = 0;
    f.dir_path[0] = 0;
    for (uint32_t i = 0; i != max_open; ++i) {
        f.open[i] = -1;
        f.open_write[i] = 0;
    }
}
#if defined(__bfin__) || defined(XYF_SIM)
namespace {
static_assert(sizeof(Files::page) == M::page * (6 + C::max_name) && sizeof(Files::page) >= file_engine::list_bytes,
              "a page");
static_assert(sizeof(Files::dir_path) == file_engine::max_path, "a folder's path");
Files& of(void* c) {
    ++static_cast<Files*>(c)->requests;
    list_end(*static_cast<Files*>(c)); // (list itself goes on: listing)
    return *static_cast<Files*>(c);
}
bool dir_valid(const Files& f) { return f.dir && *f.mounted == 1 && C::mount_epoch() == f.dir_epoch; }
// The folder of f.page's entries, open where the last page ended: the same path at the next skip.
bool listing(const Files& f, const char* folder, uint32_t skip) {
    if (!f.dir_path[0] || skip != f.dir_next || (f.dir_more && !dir_valid(f))) return false;
    uint32_t i = 0;
    while (folder[i] && folder[i] == f.dir_path[i]) ++i;
    return folder[i] == f.dir_path[i];
}
int fail(Files& f, const C::Reply& r) {
    if (r.outcome == C::link || r.outcome == C::lost || r.outcome == C::busy) {
        if (r.outcome == C::link) *f.mounted = C::mounted_stale;
        f.link = 1;
        return M::f_link;
    }
    return M::f_refused;                                            // refused: B's policy, nothing was sent
}
int from_status(Files& f, uint32_t code) {
    if (code == P::s_ok) return 0;
    if (code == P::s_link) {
        f.link = 1;
        return M::f_link;
    }
    return code == P::s_not_found ? M::f_not_found : code == P::s_refused ? M::f_refused : M::f_storage;
}
int errno_result(uint32_t error) {
    return error == C::enoent    ? M::f_not_found :
           error == C::eacces    ? M::f_refused :
           error == C::eexist    ? M::f_exists :
           error == C::enotempty ? M::f_not_empty :
                                   M::f_storage;
}
// The write rule and the engine's policy for this change (the depth rule binds writes, mkdir and
// renames, never removals), then A's window. to: a rename's target.
bool may_change(Files& f, const char* path, file_engine::Operation op, const char* to = 0) {
    if (!M::writable(path) || (to && !M::writable(to))) return false;
    if (to ? !storage_server::valid_rename(path, to) : !storage_server::valid_change_path(path, op)) return false;
    f.last_change_ms = xyf::clock::ms();
    if (f.window) return true;
    if (f.on_change() != P::s_ok) {
        f.link = 1;
        return false;
    }
    f.window = 1;
    return true;
}
void name_copy(char* out, const uint8_t* name, uint32_t n) {
    if (n > M::max_name) n = M::max_name;
    for (uint32_t i = 0; i != n; ++i) out[i] = char(name[i]);
    out[n] = 0;
}
// Opens folder for a listing from its start: P::s_ok, else the status (as file_client::list's).
uint32_t list_begin(Files& f, const char* folder) {
    if (file_engine::decide_engine(file_engine::op_list, folder) != file_engine::allow) return P::s_refused;
    const uint32_t ready = C::mount_ready(*f.mounted);
    if (ready != P::s_ok) return ready;
    const C::Reply d = C::opendir(folder);                          // op 0x2e
    if (d.outcome == C::link) *f.mounted = C::mounted_stale;
    if (d.outcome) return C::status(d.outcome);
    if (!d.value || d.value == -1) return d.error == C::emfile ? P::s_storage : P::s_not_found;
    f.dir = uint32_t(d.value);
    f.dir_epoch = C::mount_epoch();
    f.dir_more = 1;
    uint32_t i = 0;
    for (; folder[i]; ++i) f.dir_path[i] = folder[i];               // < max_path: decide_engine checked
    f.dir_path[i] = 0;
    return P::s_ok;
}
int list(void* c, const char* folder, xyf_core::U32 skip, M::Entry* out, xyf_core::U32 room, xyf_core::U32& count,
         xyf_core::U32& more) {
    Files& f = *static_cast<Files*>(c);
    ++f.requests;
    count = more = 0;
    const bool goes_on = listing(f, folder, skip);
    if (!goes_on) list_end(f);
    if (f.link) return M::f_link;
    uint32_t n = 0, bytes = 0, more_out = 0, code = P::s_ok;
    if (!goes_on && skip) {                                         // from the middle: a page of its own
        code = C::list(folder, skip, f.page, sizeof(f.page), n, more_out, bytes, *f.mounted);
        if (code != P::s_ok) return from_status(f, code);
        f.dir_end = bytes;
    } else {
        if (!goes_on) code = list_begin(f, folder);
        if (code == P::s_ok && f.dir_at == f.dir_end && f.dir_more) {
            f.dir_at = f.dir_end = 0;
            code = C::list_more(f.dir, folder, f.page, sizeof(f.page), n, more_out, bytes, *f.mounted, room);
            f.dir_end = bytes;
            f.dir_more = more_out;
        }
        if (code != P::s_ok) {
            list_end(f);
            return from_status(f, code);
        }
    }
    while (count != room && f.dir_at + 6 <= f.dir_end) {
        const uint8_t* e = f.page + f.dir_at;
        const uint32_t name_bytes = e[5];
        if (f.dir_at + 6 + name_bytes > f.dir_end) break;
        out[count].kind = e[0];
        out[count].size = P::get32(e + 1);
        name_copy(out[count].name, e + 6, name_bytes);
        ++count;
        f.dir_at += 6 + name_bytes;
    }
    more = f.dir_at != f.dir_end || more_out || f.dir_more;
    f.dir_next = skip + count;
    if (!more || (!goes_on && skip)) list_end(f);
    return 0;
}
int stat(void* c, const char* path, M::Entry& out) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    uint8_t record[C::record_bytes];
    const C::Reply r = C::stat(path, record);
    if (r.outcome) return fail(f, r);
    if (r.value != 0) return errno_result(r.error);
    const uint32_t mode = P::get32(record + 8) & 0xf000u;
    out.kind = mode == 0x4000u ? 1u : mode == 0x8000u ? 0u : 2u;
    out.size = out.kind == 0 ? P::get32(record + 0x1c) : 0u;
    out.name[0] = 0;
    return 0;
}
// statfs's 0x0c-byte record read as {block size, total blocks, free blocks} (the stock layout is not yet
// proven on the device; a zero block answers storage, so the responder reports no capacity).
int space(void* c, const char* path, xyf_core::U32& block, xyf_core::U32& blocks, xyf_core::U32& free_blocks) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    uint8_t record[C::space_bytes];
    const C::Reply r = C::statfs(path, record);
    if (r.outcome) return fail(f, r);
    if (r.value != 0) return errno_result(r.error);
    block = P::get32(record);
    blocks = P::get32(record + 4);
    free_blocks = P::get32(record + 8);
    return block ? 0 : M::f_storage;
}
int open(void* c, const char* path, bool write) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    uint32_t slot = 0;
    while (slot != max_open && f.open[slot] >= 0) ++slot;
    if (slot == max_open) return M::f_storage;
    if (write && !may_change(f, path, file_engine::op_write)) return f.link ? M::f_link : M::f_refused;
    const C::Reply r = C::open(path, write ? storage_server::write_open_flags : 0u);   // op 0x29
    if (r.outcome) return fail(f, r);
    if (r.value < 0) return errno_result(r.error);
    f.open[slot] = r.value;
    f.open_write[slot] = write ? 1 : 0;
    if (write) ++f.writing;
    return r.value;
}
// read-ahead: C::stream_buffer in two halves. The responder's reads take the bytes of one half while the
// request for the next ones (C::read_start, left out) fills the other: A reads while USB sends.
const uint32_t half_bytes = C::stream_capacity / 2;
static_assert(C::stream_piece <= half_bytes && half_bytes % 32 == 0, "one request fills at most a half");
void ask(Files& f) {                                                // the next bytes into the half not being read
    if (f.ahead_asked || !f.ahead_left || f.link) return;
    const uint32_t n = f.ahead_left < C::stream_piece ? f.ahead_left : C::stream_piece;
    const C::Reply r = C::read_start(f.ahead_fd, (f.ahead_half ^ 1u) * half_bytes, n);   // op 0x2a, left out
    if (r.outcome) {
        f.ahead_left = 0;
        return;
    }                    // nothing sent: the reads go on one by one
    f.ahead_asked = n;
    f.ahead_left -= n;
}
int take(Files& f) {                                                // the request out, awaited: its half is next
    const uint32_t n = f.ahead_asked;
    f.ahead_asked = 0;
    const C::Reply r = C::left_poll(true);                          // bounded (request_ms)
    if (r.outcome) {
        f.ahead_left = 0;
        return fail(f, r);
    }
    if (r.value < 0 || uint32_t(r.value) > n) {
        f.ahead_left = 0;
        return M::f_storage;
    }
    if (uint32_t(r.value) < n) f.ahead_left = 0;                    // the file ended early: nothing more to ask
    ++f.data_requests;
    f.data_bytes += uint32_t(r.value);
    f.ahead_half ^= 1u;
    f.ahead_at = 0;
    f.ahead_end = uint32_t(r.value);
    C::stream(f.ahead_half * half_bytes, f.ahead_end);              // its cache lines invalidated
    return 0;
}
void ahead(void* c, int fd, xyf_core::U32 count) {
    Files& f = of(c);
    drop_ahead(f);
    if (f.link || f.write_fd >= 0 || C::left_out()) return;         // another request is left out: none
    f.ahead_fd = fd;
    f.ahead_left = count;
    f.ahead_half = 1;
    f.ahead_at = f.ahead_end = 0;
    ask(f);                                                         // into half 0
    if (!f.ahead_asked) f.ahead_fd = -1;
}
int read(void* c, int fd, xyf_core::Byte* out, xyf_core::U32 n) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    if (fd >= 0 && fd == f.ahead_fd) {
        if (f.ahead_at == f.ahead_end && f.ahead_asked) {
            const int r = take(f);
            if (r < 0) return r;
            ask(f);                                                 // into the half just emptied
        }
        if (f.ahead_at != f.ahead_end) {
            const uint32_t k = n < f.ahead_end - f.ahead_at ? n : f.ahead_end - f.ahead_at;
            const uint8_t* from = C::stream(f.ahead_half * half_bytes + f.ahead_at, 0);
            for (uint32_t i = 0; i != k; ++i) out[i] = from[i];
            f.ahead_at += k;
            return int(k);
        }
        f.ahead_fd = -1;                                            // all taken, none asked: one by one again
    }
    if (n > C::piece_max) n = C::piece_max;
    const C::Reply r = C::read(fd, out, n);                        // op 0x2a
    if (r.outcome) return fail(f, r);
    if (r.value < 0 || uint32_t(r.value) > n) return M::f_storage;
    ++f.data_requests;
    f.data_bytes += uint32_t(r.value);
    return r.value;
}
}
void list_end(Files& f) {
    const uint32_t dir = f.dir;
    const bool valid = dir_valid(f);
    f.dir = f.dir_at = f.dir_end = f.dir_more = 0;
    f.dir_path[0] = 0;
    if (dir && valid && !f.link && C::closedir(dir).outcome == C::link) *f.mounted = C::mounted_stale; // op 0x30
}
void drop_ahead(Files& f) {
    if (f.ahead_asked) {
        f.ahead_asked = 0;
        const C::Reply r = C::left_poll(true);                      // bounded; its bytes are not needed
        if (r.outcome) fail(f, r);
    }
    f.ahead_fd = -1;
    f.ahead_left = f.ahead_at = f.ahead_end = 0;
}
int collect(Files& f) {
    list_end(f);
    drop_ahead(f);
    if (f.write_fd < 0) return 0;
    const uint32_t n = f.write_n;
    f.write_fd = -1;
    f.write_n = 0;
    const C::Reply r = C::left_poll(true);
    if (r.outcome) return fail(f, r);
    if (r.value < 0 || uint32_t(r.value) != n) return M::f_storage;
    ++f.data_requests;
    f.data_bytes += n;
    return 0;
}
namespace {
// the piece goes out (op 0x2b) and the call returns: B receives the next one while A writes. A's answer is
// collected at the next write or the close (collect), whose failure fails the upload (then removed).
int write(void* c, int fd, const xyf_core::Byte* data, xyf_core::U32 n) {
    Files& f = of(c);
    const int was = collect(f);
    if (was < 0) return was;
    if (f.link) return M::f_link;
    if (n > C::piece_max) n = C::piece_max;
    f.last_change_ms = xyf::clock::ms();
    const C::Reply r = C::write_start(fd, data, n);                // op 0x2b, left out
    if (r.outcome) return fail(f, r);
    f.write_fd = fd;
    f.write_n = n;
    return int(n);
}
int seek(void* c, int fd, xyf_core::U32 offset) {
    Files& f = of(c);
    if (fd == f.ahead_fd) drop_ahead(f);                            // A's position moves past the read-ahead
    if (f.link) return M::f_link;
    const C::Reply r = C::seek(fd, int(offset));                   // op 0x2c, SEEK_SET
    if (r.outcome) return fail(f, r);
    return r.value < 0 ? M::f_storage : 0;
}
int close(void* c, int fd) {
    Files& f = of(c);
    const int was = collect(f);                                     // the last piece's answer (or read-ahead) first
    bool wrote = false;
    for (uint32_t i = 0; i != max_open; ++i)
        if (f.open[i] == fd) {
            f.open[i] = -1;
            if (f.open_write[i]) {
                f.open_write[i] = 0;
                --f.writing;
                wrote = true;
            }
        }
    if (wrote) f.last_change_ms = xyf::clock::ms();
    if (f.link) return M::f_link;
    const C::Reply r = C::close(fd);                               // op 0x2d (also after a failed piece)
    if (r.outcome) return fail(f, r);
    return was < 0 ? was : r.value ? M::f_storage : 0;
}
int change(void* c, uint32_t op, const char* path) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    const file_engine::Operation policy = op == 0x25u ? file_engine::op_unlink :
                                          op == 0x27u ? file_engine::op_rmdir :
                                                        file_engine::op_mkdir;
    if (!may_change(f, path, policy)) return f.link ? M::f_link : M::f_refused;
    const C::Reply r = op == 0x25u ? C::unlink(path) : op == 0x27u ? C::rmdir(path) : C::mkdir(path);
    if (r.outcome) return fail(f, r);
    return r.value >= 0 ? 0 : errno_result(r.error);
}
int mkdir(void* c, const char* path) { return change(c, 0x26u, path); }
int unlink(void* c, const char* path) { return change(c, 0x25u, path); }
int rmdir(void* c, const char* path) { return change(c, 0x27u, path); }
int move(void* c, const char* from, const char* to, bool over) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    if (!may_change(f, from, file_engine::op_rename, to)) return f.link ? M::f_link : M::f_refused;
    uint32_t error = 0;
    const uint32_t code = C::rename(from, to, error, *f.mounted, over);
    if (code == P::s_ok) return 0;
    if (code == P::s_link) {
        f.link = 1;
        return M::f_link;
    }
    return error ? errno_result(error) : from_status(f, code);
}
int rename(void* c, const char* from, const char* to) { return move(c, from, to, false); }
// /fat32's commit: the upload onto path (file_client::replace). After the old file went, a failed rename keeps the
// upload (the only copy; the responder's commit gets no second call).
int replace(Files& f, const char* path) {
    if (!may_change(f, f.upload, file_engine::op_rename, path)) return f.link ? M::f_link : M::f_refused;
    uint32_t error = 0;
    bool gone = false;
    const uint32_t code = C::replace(f.upload, path, error, *f.mounted, gone);
    if (code == P::s_ok) return 0;
    if (code == P::s_link) {
        f.link = 1;
        return M::f_link;
    }
    if (!gone && !f.link) change(&f, 0x25u, f.upload);
    return error ? errno_result(error) : from_status(f, code);
}
// SendObject: the upload is tmp/put-<size>-<handle> (file_engine::upload_name; its folders made as FILE_WRITE's),
// renamed onto path with rename_over (A checks its size against the name), or unlinked. On /fat32 (another
// volume: no rename from tmp/) it is fat_temp in path's own folder, put onto path by file_client::replace (unlink,
// then rename: FatFs never renames over a file); a failed one is removed, path untouched. A power cut can leave it
// (one per folder, dot-named): the next upload into that folder takes it over.
static const char fat_temp[] = ".xyf-upload";
static_assert(sizeof(Files::upload) == file_engine::max_path, "an upload's path");
int upload(void* c, const char* path, xyf_core::U32 size, xyf_core::U32 tag) {
    Files& f = of(c);
    if (f.link) return M::f_link;
    uint32_t slot = 0;
    while (slot != max_open && f.open[slot] >= 0) ++slot;
    if (slot == max_open) return M::f_storage;
    f.fat = file_engine::volume(path) == file_engine::volume_fat;
    if (!f.fat) file_engine::upload_name(f.upload, size, tag);
    else if (!C::fat_temp_path(path, fat_temp, f.upload)) return M::f_refused;
    if (!may_change(f, path, file_engine::op_write) || !may_change(f, f.upload, file_engine::op_write))
        return f.link ? M::f_link : M::f_refused;
    int fd = -1;
    const uint32_t code = C::open_write(f.upload, fd, *f.mounted);   // mkdir -p, op 0x29 "wb"
    if (code == P::s_link) {
        f.link = 1;
        return M::f_link;
    }
    if (code != P::s_ok) return from_status(f, code);
    f.open[slot] = fd;
    f.open_write[slot] = 1;
    ++f.writing;
    return fd;
}
int commit(void* c, const char* path, bool keep) {
    Files& f = of(c);
    if (!keep) return change(c, 0x25u, f.upload);
    const int code = f.fat ? replace(f, path) : move(c, f.upload, path, true);
    static const char inbox[] = "/yaffs2/xy-forever/inbox/";
    uint32_t n = 0;
    while (inbox[n] && path[n] == inbox[n]) ++n;
    if (!code && !inbox[n]) {
        uint32_t k = 0;
        while (path[n + k] && path[n + k] != '/' && k + 1 < sizeof(f.put)) f.put[k] = path[n + k], ++k;
        f.put[path[n + k] ? 0 : k] = 0; // a name that fits, else none
    }
    return code;
}
}
M::FileOps file_ops(Files& f) {
    M::FileOps ops = {&f,    list,   stat,  space,  open, read, write,  seek,   close,
                      mkdir, unlink, rmdir, rename, 0,    0,    upload, commit, ahead};
    return ops;
}
#endif
}}
