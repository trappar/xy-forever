// XY Forever USB service (usb_menu.hpp): The job slot every job shares and its pump; the storage reads and writes jobs use; the save-time log.
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_menu_log.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_content.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_uninstall.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "menu/usb_menu_reports.hpp"
#include "platform/copy.hpp"
namespace usb_service {
// ContentIo (usb_menu_job_slot.hpp): the storage reads and writes every job uses.
// read_on's file.
static struct {
    int fd;
    file_client::ReadAhead reads;
} ahead XYF_DATA = {-1, {0, 0, 0, 0, 0}};
int ContentIo::fail(const file_client::Reply& r) {
    if (r.outcome == file_client::link) mounted = file_client::mounted_stale;
    if (r.outcome != file_client::refused) link = 1; // nothing more is sent
    return -1;
}
bool ContentIo::writable(const char* p) { return storage_server::own_area(p) && storage_server::valid_write_path(p); }
int ContentIo::open(const char* p, bool write) {
    if (link || !storage_server::valid_path(p) || (write && !writable(p))) return -1;
    const file_client::Reply r = file_client::open(p, write ? storage_server::write_open_flags : 0u);
    if (r.outcome) return fail(r);
    if (r.value == ahead.fd) ahead.fd = -1; // (never closed here: op 9 did)
    return r.value >= 0 ? r.value : !write && r.error == file_client::enoent ? -2 : -1;
}
int ContentIo::read(int fd, uint8_t* out, U32 n) {
    if (link || fd < 0 || !n || n > file_client::piece_max) return -1;
    const file_client::Reply r = file_client::read(fd, out, n);
    if (r.outcome) return fail(r);
    return r.value < 0 || U32(r.value) > n ? -1 : r.value;
}
static_assert(sizeof(xyf::blob::Copy::spare) >= file_client::piece_max &&
                  xyf::blob::write_piece <= file_client::piece_max,
              "a copy's spare buffer takes a single read, and it sends whole pieces");
int ContentIo::read_on(int fd, const uint8_t*& bytes, uint8_t* spare, U32 most) {
    namespace fc = file_client;
    if (link || fd < 0) return -1;
    if (fd != ahead.fd) {
        ahead.fd = fd;
        if (pack_import_active) ahead.reads.begin(fc::import_piece, fc::import_base);
        else ahead.reads.begin(most);
    }
    const fc::Reply r = ahead.reads.next(fd, true, bytes, spare);
    return r.outcome ? fail(r) : r.value;
}
int ContentIo::read_keep(int fd, xyf_core::hash::Sha256& sha, uint8_t* spare, const uint8_t*& bytes) {
    const int n = read_on(fd, bytes, spare);
    return n >= 0 && sha.update(bytes, U32(n)) ? n : -1;
}
int ContentIo::read_hash(int fd, xyf_core::hash::Sha256& sha, uint8_t* out, U32 room) {
    const uint8_t* bytes;
    const int n = read_on(fd, bytes, 0, out ? file_client::stream_piece : file_client::stream_max);
    if (out && n > 0 && U32(n) <= room) xyf::bytes::copy(out, bytes, U32(n));
    return n >= 0 && sha.update(bytes, U32(n)) ? n : -1;
}
int ContentIo::write(int fd, const uint8_t* data, U32 n) {
    if (link || fd < 0 || !n || n > file_client::piece_max) return -1;
    const file_client::Reply r = file_client::write(fd, data, n);
    if (r.outcome) return fail(r);
    return r.value < 0 || U32(r.value) > n ? -1 : r.value;
}
int ContentIo::close(int fd) {
    if (fd >= 0 && fd == ahead.fd) {
        ahead.fd = -1;
        const file_client::Reply r = ahead.reads.drop(); // its answer first
        if (r.outcome) return fail(r);
    }
    if (link || fd < 0) return -1;
    const file_client::Reply r = file_client::close(fd);
    if (r.outcome) return fail(r);
    return r.value ? -1 : 0;
}
int ContentIo::unlink(const char* p) {
    if (link || !writable(p)) return -1;
    const file_client::Reply r = file_client::unlink(p);
    if (r.outcome) return fail(r);
    return r.value >= 0 ? 0 : r.error == file_client::enoent ? 1 : -1;
}
int ContentIo::rmdir(const char* p) {
    if (link || !writable(p)) return -1;
    const file_client::Reply r = file_client::rmdir(p);
    if (r.outcome) return fail(r);
    return r.value >= 0 || r.error == file_client::enoent ? 0 : r.error == file_client::enotempty ? 1 : -1;
}
int ContentIo::mkdir(const char* p) {
    if (link || !writable(p)) return -1;
    const file_client::Reply r = file_client::mkdir(p);
    if (r.outcome) return fail(r);
    if (r.value >= 0) return 0;
    if (r.error != file_client::eexist) return -1;
    uint8_t record[file_client::record_bytes]; // there already: a folder?
    const file_client::Reply q = file_client::stat(p, record);
    if (q.outcome) return fail(q);
    return q.value == 0 && (P::get32(record + 8) & 0xf000u) == 0x4000u ? 0 : -1;
}
int ContentIo::rename(const char* from, const char* to, bool over) {
    if (link) return -1;
    uint32_t error = 0;
    const U32 code = file_client::rename(from, to, error, mounted, over);
    if (code == P::s_link || code == P::s_state) link = 1;
    return code == P::s_ok ? 0 : -1;
}
int ContentIo::stat_asset(const char* path, xyf::managed_asset::File& file) {
    if (link || !storage_server::valid_path(path)) return -1;
    uint8_t record[file_client::record_bytes];
    const file_client::Reply r = file_client::stat(path, record);
    if (r.outcome) return fail(r);
    if (r.value) return r.error == file_client::enoent ? 1 : -1;
    if ((P::get32(record + 8) & 0xf000u) != 0x8000u) return -1;
    file.device = P::get32(record);
    file.inode = P::get32(record + 4);
    file.size = P::get32(record + 28);
    file.sealed = !(P::get32(record + 8) & 0222u);
    file.blob = (P::get32(record + 8) & 0777u) == 0444u;
    return 0;
}
int ContentIo::stage_blob_link(const char* temporary, const uint8_t* hash) {
    if (link || !writable(temporary)) return -1;
    const file_client::Reply r = file_client::stage_blob_link(temporary, hash);
    if (r.outcome) return fail(r);
    if (r.value == P::s_not_found) return 1;
    if (r.value == P::s_state) return 2;
    return r.value == P::s_ok ? 0 : -1;
}
int ContentIo::create_blob(const char* path, bool ordinary) {
    if (link || !writable(path)) return -1;
    const file_client::Reply r = file_client::create_blob(path, ordinary);
    if (r.outcome) return fail(r);
    return r.value == P::s_ok ? 0 : -1;
}
int ContentIo::put_blob(const uint8_t* data, U32 n) {
    if (link || !n || n > file_client::piece_max) return -1;
    const file_client::Reply r = file_client::put_blob(data, n);
    if (r.outcome) return fail(r);
    return r.value == P::s_ok && r.error == n ? 0 : -1;
}
int ContentIo::close_blob() {
    if (link) return -1;
    const file_client::Reply r = file_client::close_blob();
    if (r.outcome) return fail(r);
    return r.value == P::s_ok && r.error == 1 ? 0 : -1;
}
int ContentIo::publish_blob_link(const char* from, const char* to) {
    return writable(from) && writable(to) ? rename(from, to, true) : -1;
}
int ContentIo::list_one(const char* folder, U32 skip, char* name, uint32_t& kind) {
    if (link || file_engine::decide_engine(file_engine::op_list, folder) != file_engine::allow) return -1;
    uint8_t page[6 + file_client::max_name];
    uint32_t count = 0, more = 0, bytes = 0;
    const U32 code = file_client::list(folder, skip, page, sizeof(page), count, more, bytes, mounted);
    if (code == P::s_not_found) return 0;
    if (code != P::s_ok) {
        if (code == P::s_link) link = 1;
        return -1;
    }
    if (!count) return 0;
    kind = page[0];
    const U32 n = page[5];
    for (U32 i = 0; i != n; ++i) name[i] = char(page[6 + i]);
    name[n] = 0;
    return 1;
}
int ContentIo::open_dir(const char* folder, uint32_t& dir) {
    dir = 0;
    if (link || file_engine::decide_engine(file_engine::op_list, folder) != file_engine::allow) return -1;
    const U32 ready = file_client::mount_ready(mounted);
    if (ready != P::s_ok) {
        if (ready == P::s_link) link = 1;
        return -1;
    }
    const file_client::Reply r = file_client::opendir(folder);
    if (r.outcome) return fail(r);
    if (!r.value || r.value == -1) { // as file_client::list
        const U32 code = file_client::open_failed(folder, true, r.error, mounted);
        if (code == P::s_link) link = 1;
        return code == P::s_not_found ? 0 : -1;
    }
    dir = U32(r.value);
    return 1;
}
int ContentIo::read_dir(uint32_t dir, char* name, uint32_t& kind) {
    if (link || !dir) return -1;
    uint8_t entry[file_client::entry_bytes + 4];
    const file_client::Reply r = file_client::readdir(dir, entry);
    if (r.outcome) return fail(r);
    const U32 got = file_client::readdir_result(r.value);
    if (got == file_client::folder_end) return 0;
    if (got != file_client::folder_entry) return -1;
    U32 n = 0;
    for (; n != file_client::max_name && entry[11 + n]; ++n) name[n] = char(entry[11 + n]);
    name[n] = 0;
    kind = entry[10] == 8 ? 0u : entry[10] == 4 ? 1u : 2u; // yaffs DT_REG, DT_DIR (file_client::list_entry)
    return 1;
}
int ContentIo::close_dir(uint32_t dir) {
    if (link || !dir) return -1;
    const file_client::Reply r = file_client::closedir(dir);
    if (r.outcome) return fail(r);
    return r.value ? -1 : 0;
}
int ContentIo::absent(const char* path) {
    if (link) return -1;
    const U32 code = file_client::missing(path, mounted);
    if (code == P::s_link) link = 1;
    return code == P::s_not_found ? 1 : code == P::s_storage ? 0 : -1;
}

static_assert(menu_log_area + menu_log_bytes == mtp_slot, "the menu log's slot, then the MTP session's");
extern const char job_tmp[] = "/yaffs2/xy-forever/tmp";

static_assert(sizeof(JobSlot) <= job_slot_bytes, "the job's state fits before its work region");
volatile U32 job_state XYF_DATA = job_none;
volatile U32 job_counter XYF_DATA = 0;
volatile U32 job_kind XYF_DATA = 0; // 0 none, 1 content switch, 2 config, 3 adoption, 4 workspace swap, uninstall_kind
volatile U32 job_usb XYF_DATA = 0; // the job was started over USB
// the boot plan's progress (xyf_mods_io's converge sequence sets it through plan_progress): step of steps (0: no
// plan runs) and the step's label. Every job.status reply ends with it (job_status_reply).
U32 plan_step_now XYF_DATA = 0;
U32 plan_steps_now XYF_DATA = 0;
char plan_label_now[32] XYF_DATA = {};
// The slot's job ended (its step or stage says how): the slot free, the idle collector's wait from now.
void job_finish(U32& ended_ms) {
    job_state = job_ended;
    ended_ms = gc_defer_ms = now();
}
// A job.status reply of a job (values[0]: its id) for the id asked (want, 0: any): not_found, or its 80 bytes
// (the status, the values, detail), then the plan's 40.
void job_status_reply(uint8_t seq, U32 want, const U32 (&values)[11], const char* detail) {
    if (want && want != values[0]) return (void)status_only(P::t_job_status, seq, P::s_not_found);
    uint8_t* const p = files;
    P::put32(p, result.last_status = P::s_ok);
    for (U32 i = 0; i != 11; ++i) P::put32(p + 4 + 4 * i, values[i]);
    for (U32 i = 0; i != 32; ++i) p[48 + i] = 0;
    for (U32 i = 0; i != 31 && detail[i]; ++i) p[48 + i] = uint8_t(detail[i]);
    P::put32(p + 80, plan_step_now);
    P::put32(p + 84, plan_steps_now);
    bool end = false;
    for (U32 i = 0; i != 32; ++i) {
        if (!plan_label_now[i] || i == 31) end = true;
        p[88 + i] = end ? 0 : uint8_t(plan_label_now[i]);
    }
    send(P::t_job_status, seq, p, 120);
}
volatile U32 blob_collecting XYF_DATA = 0;
volatile U32 package_active XYF_DATA = 0;
volatile U32 package_file XYF_DATA = 0;
volatile U32 package_ms XYF_DATA = 0;
// Only a completed package window can authorize a startup change, once. Opening another
// window invalidates the previous confirmation even if it publishes to the same slot.
volatile U32 package_closed XYF_DATA = 0;
uint8_t package_token[32] XYF_DATA = {0};
bool external_change_blocked() {
    if (startup_busy()) return true;
    package_closed = 0;
    return false;
}
// A change a host makes over serial: it takes back a closed package window's confirmation (package_closed), so
// only a save right after the window may name its upload (menu.converge mode 3).
bool serial_change(U32 type) {
    return type == P::t_file_write || type == P::t_delete_file || type == P::t_remove_dir || type == P::t_make_dir ||
           type == P::t_rename_file || type == P::t_copy_file || type == P::t_write_begin || type == P::t_write_data ||
           type == P::t_write_end || type == t_prepare || type == P::t_config_set || type == P::t_install ||
           type == P::t_uninstall || type == P::t_uninstall_start;
}
volatile U32 recovery_pending XYF_DATA = 1;
volatile U32 journal_present XYF_DATA = 0;
volatile U32 reporting XYF_DATA = 0;
bool journal_kept() {
    if (journal_present || recovery_pending) return true;
    uint8_t record[file_client::record_bytes];
    const char* paths[2] = {xyf::journal::path, xyf::journal::old};
    for (U32 i = 0; i != 2; ++i) {
        const file_client::Reply r = file_client::stat(paths[i], record);
        if (r.outcome || r.value == 0 || r.error != file_client::enoent) return true;
    }
    return false;
}
volatile U32 pack_import_active XYF_DATA = 0;
// a boot plan's pack step that writes or collects (usb_menu_pack_plan.cpp): no other job starts meanwhile.
volatile U32 pack_holding XYF_DATA = 0;
// a take-over's file read or copied (usb_menu_pack_take.cpp) turns the USB: its requests answer busy.
volatile U32 pack_taking XYF_DATA = 0;
bool job_running_not_gc() {
    return pack_import_active || job_state == job_busy || package_active || reporting || pack_holding;
}
bool job_running() { return job_running_not_gc() || blob_collecting; }
// The file client held by a transfer: an MTP operation in flight, or a serial read stream's open file or
// listing's open folder (usb_menu_file_write.cpp). storage_held takes only MTP's: a request continues its own stream
// or listing, and every other request ends it before it runs (home_receive).

#define XYF_AND_NOT_MTP_ONLY &&!mtp_busy()
#define XYF_OR_MTP_ONLY || mtp_busy()

using xy_forever::usb_menu::content_holds;
// Whether the storage is held for a request the busy rule refuses (busy_refuses): a job, the write window closing
// after one, the start-up check for an interrupted job (recovery_pending), an MTP operation in flight,
// the Sound packs page's own change left out on A (content_holds: its write window opened, a duplicate .tfw
// removed; another request would wait for its answer, up to its bound, and the USB with it). The idle collection
// gives way instead. Two holders let their own requests through: a package session, those marked in_package
// (protocol/v1.json), and the start-up check, before anything runs, the reads and (nothing written, the link idle) the
// boots.
bool storage_held(U32 type) {
    stop_idle_gc();
    if (package_active && P::in_package(type)) {
        package_ms = now();
        package_file = 1;
        return false;
    }
    if (recovery_pending && !job_running() && !closing XYF_AND_NOT_MTP_ONLY) {
        if (type == P::t_read_file || type == P::t_hash_file || type == P::t_read_stream || type == P::t_list_dir)
            return false;
        if (!writes_due && mounted != file_client::mounted_stale && !file_client::left_out() && menu_link::usb_idle() &&
            (type == P::t_reboot || type == P::t_continue || type == P::t_library_boot))
            return false;
    }
    return job_running() || recovery_pending || closing || content_holds() XYF_OR_MTP_ONLY;
}
// The busy rule (protocol/v1.json, rule busy): a request whose while_busy does not answer answers busy while any work
// holds the device: a file.hash, an uninstall, a pack import or take-over (their file work serves USB from inside), a
// startup firmware being saved, or the storage held (storage_held). One saved later (later: it changes only what is
// saved at the next quiet moment, a setting or a pick) waits only for the first three.
bool busy_refuses(U32 type, bool later) {
    if (hash_active || uninstall_active() || pack_import_active || pack_taking) return true;
    if (!later) return startup_busy() || storage_held(type);
    stop_idle_gc(); // the idle collection gives way, as to any change
    return false;
}
// String helpers (no library calls).
bool join(char* out, const char* a, const char* b, const char* c) {
    const char* parts[3] = {a, b, c};
    U32 n = 0;
    for (U32 k = 0; k != 3; ++k)
        for (const char* s = parts[k]; *s; ++s) {
            if (n + 1 >= file_engine::max_path) return false;
            out[n++] = *s;
        }
    out[n] = 0;
    return true;
}
U32 decimal_text(char* at, U32 v) { // no division (no libgcc)
    static const U32 tens[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u, 1u};
    U32 n = 0;
    for (U32 k = 0; k != 10; ++k) {
        char d = '0';
        while (v >= tens[k]) {
            v -= tens[k];
            ++d;
        }
        if (d != '0' || n || k == 9) at[n++] = d;
    }
    at[n] = 0;
    return n;
}
static bool inside(const char* path, const char* folder) { // folder/... (folder without its '/')
    U32 i = 0;
    for (; folder[i]; ++i)
        if (path[i] != folder[i]) return false;
    return path[i] == '/' && path[i + 1];
}
const U32 sweep_cap = 600;
static const char gone_head[] = "pkg-v1-delete-"; // a deleted pack's or firmware's folder in tmp/ (pj_move)
static bool gone_folder(const char* name) {
    U32 i = 0;
    while (gone_head[i] && name[i] == gone_head[i]) ++i;
    return !gone_head[i];
}
// out: the first of these names that is free (they outlive a start), with "-records" after it too.
U32 gone_path(char* out) {
    const U32 ready = file_client::mount_ready(mounted);
    if (ready) return ready;
    for (U32 n = 1;; ++n) {
        char digits[12], records[file_engine::max_path];
        decimal_text(digits, n);
        if (!join(out, job_tmp, "/", gone_head) || !join(out, out, digits) || !join(records, out, "-records"))
            return P::s_bad_request;
        bool taken = false;
        for (U32 i = 0; i != 2 && !taken; ++i) {
            uint8_t record[file_client::record_bytes];
            const file_client::Reply r = file_client::stat(i ? records : out, record);
            if (r.outcome) return P::s_link;
            if (r.value && r.error != file_client::enoent) return P::s_storage;
            taken = !r.value;
        }
        if (!taken) return P::s_ok;
    }
}
static bool tmp_ok(const char* path) {
    return storage_server::valid_path(path) && inside(path, job_tmp) && storage_server::valid_write_path(path);
}
bool tree_begin(Tree& t, const char* folder) {
    if (!tmp_ok(folder) || !join(t.path, folder, "")) return false;
    t.root = xt::length(t.path);
    t.left = t.single = 0;
    return true;
}
U32 tree_change(U32 op, const char* path) {
    uint32_t error = 0;
    U32 code = enter_writes();
    if (code == P::s_ok) code = file_client::change(op, path, error, mounted);
    writes_due = 1;
    writes_ms = now();
    return code;
}
// One step, depth first, the root last: the next entry's unlink, the empty folder's rmdir or nothing (a folder: into
// it). At most one change per call; only paths under tmp/. kept: page's size, if nothing else writes to it until the
// tree is gone: read full, its entries used up over the next steps. 0: only this call's, one entry of it used.
U32 tree_step(Tree& t, uint8_t* page, bool uninstall, U32* files, U32 kept) { // files: one more per file unlinked
    U32 n = xt::length(t.path);
    if (!kept) t.left = 0;
    if (!t.left) {
        uint32_t count = 0, more = 0, bytes = 0;
        if (file_client::list(t.path, 0, page, kept && !t.single ? kept : one_entry, count, more, bytes, mounted) !=
            P::s_ok)
            return tree_failed;
        t.at = 0;
        t.left = count;
    }
    if (!t.left) {
        if (tree_change(0x27u, t.path) != P::s_ok) return tree_failed; // rmdir
        if (n == t.root) return tree_done;
        while (n > t.root && t.path[n] != '/') --n;
        t.path[n] = 0;
        t.single = 1;
        return tree_more;
    }
    const uint8_t* const entry = page + t.at;
    const U32 name = entry[5];
    if (!name || n + 1 + name + 1 > file_engine::max_path) return tree_failed;
    t.path[n] = '/';
    for (U32 i = 0; i != name; ++i) t.path[n + 1 + i] = char(entry[6 + i]);
    t.path[n + 1 + name] = 0;
    if (uninstall) {
        if ((!inside(t.path, "/yaffs2/xy-forever") && !inside(t.path, "/yaffs2/open-xy") &&
             !inside(t.path, "/fat32/xy-forever/workspaces")) ||
            !storage_server::valid_write_path(t.path))
            return tree_failed;
    } else if (!tmp_ok(t.path)) return tree_failed;
    t.single = 0;
    if (entry[0] == 1) { // a folder: into it
        t.left = 0;
        return tree_more;
    }
    t.at += 6 + name;
    --t.left;
    const U32 code = tree_change(0x25u, t.path); // unlink
    t.path[n] = 0;
    if (code == P::s_ok && files) ++*files;
    return code == P::s_ok ? tree_more : tree_failed;
}
void walk_begin(Walk& w, const char* root) {
    join(w.path, root, "");
    w.root = xt::length(w.path);
    w.depth = w.files = w.skip[0] = w.dir = w.pass = 0;
}
static bool walk_close(Walk& w) {
    const U32 dir = w.dir;
    w.dir = 0;
    return !dir || !file_client::closedir(dir).outcome;
}
// The next page of w.path, its folder left open while there is more.
static U32 walk_page(Walk& w, uint8_t* page, uint32_t& count, uint32_t& more, uint32_t& bytes) {
    if (!w.dir) {
        ContentIo io = {};
        if (io.open_dir(w.path, w.dir) != 1) return P::s_storage;
        w.pass = w.skip[w.depth];
    }
    const U32 code = file_client::list_more(w.dir, w.path, page, read_range_max, count, more, bytes, mounted);
    if (code == P::s_link) w.dir = 0; // (nothing more is sent)
    if (code != P::s_ok || !more) walk_close(w);
    return code;
}
U32 walk_step(Walk& w, uint8_t* page, U32 room, bool kept) {
    uint32_t count = 0, more = 0, bytes = 0;
    const U32 code = kept ? walk_page(w, page, count, more, bytes) :
                            file_client::list(w.path, w.skip[w.depth], page, room, count, more, bytes, mounted);
    if (code != P::s_ok) return tree_failed;
    for (U32 i = 0, at = 0; i != count; ++i, at += 6 + page[at + 5]) {
        if (kept && w.pass) { // seen before a folder of this one was walked
            --w.pass;
            continue;
        }
        ++w.skip[w.depth];
        if (page[at] != 1) { // a file (or a link: tree_step unlinks it as one)
            ++w.files;
            continue;
        }
        if (!walk_close(w)) return tree_failed;
        const U32 n = xt::length(w.path), name = page[at + 5];
        if (w.depth + 1 == walk_depth || n + 1 + name + 1 > file_engine::max_path) return tree_failed;
        w.path[n] = '/';
        for (U32 k = 0; k != name; ++k) w.path[n + 1 + k] = char(page[at + 6 + k]);
        w.path[n + 1 + name] = 0;
        w.skip[++w.depth] = 0;
        return tree_more;
    }
    if (more) return tree_more;
    if (!w.depth) return tree_done;
    U32 n = xt::length(w.path);
    while (n > w.root && w.path[n] != '/') --n;
    w.path[n] = 0;
    --w.depth;
    return tree_more;
}
// the boot plan's resumable work in tmp/: an import's staging pkg-r-<16 hex> (usb_menu_pack_import.cpp), a
// folder; the import's progress records pkg-r-<16 hex>.p0 and .p1, files.
bool resumable(const char* name, bool folder) {
    U32 n = 0;
    while (name[n]) ++n;
    if (n != (folder ? 22u : 25u) || name[3] != '-' || name[4] != 'r' || name[5] != '-') return false;
    if (!(name[0] == 'p' && name[1] == 'k' && name[2] == 'g')) return false;
    for (U32 i = 6; i != 22; ++i)
        if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f'))) return false;
    return folder || (name[22] == '.' && name[23] == 'p' && (name[24] == '0' || name[24] == '1'));
}
// A folder of tmp/ whose work is over once the sweep runs: pkg-*, mtp-* (a firmware upload the website cut short when
// 0.5.0 was current, which 0.5.0 leaves), rename-* (a website's rename of a firmware: its copy).
static bool swept_folder(const char* name) {
    static const char* const heads[3] = {"pkg-", "mtp-", "rename-"};
    for (U32 k = 0; k != 3; ++k) {
        U32 i = 0;
        while (heads[k][i] && name[i] == heads[k][i]) ++i;
        if (!heads[k][i] && name[i]) return true;
    }
    return false;
}
// The leftover sweep: tmp/'s entries one per call; a swept_folder (not keep) is removed by tree_step, an upload's file put-* (file_engine::upload_size) unlinked. The boot plan's
// resumable work (resumable()) too, unless w.resumable asks to keep it (the startup sweep while the plan is unfinished:
// plan_running, read when the first one is met). tree_done: nothing left, or sweep_cap calls.
// w.gone (deleted_sweep): only the gone_folders, however many steps they take. The others leave those: they go after
// their blobs (boot_sweep_turn), so the folder says until the end that there is something to clean up.
static U32 sweep_step(Sweep& w, uint8_t* page) {
    if (!w.gone && ++w.calls > sweep_cap) return tree_done;
    if (w.removing) {
        const U32 t = tree_step(w.tree, page, false, w.gone, read_range_max);
        if (t != tree_done) return t;
        w.removing = 0;
        return tree_more;
    }
    uint32_t count = 0, more = 0, bytes = 0;
    if (file_client::list(job_tmp, w.skip, page, one_entry, count, more, bytes, mounted) != P::s_ok) return tree_failed;
    if (!count) return tree_done;
    char path[file_engine::max_path], name[file_client::max_name + 1];
    const U32 n = page[5];
    for (U32 i = 0; i != n; ++i) name[i] = char(page[6 + i]);
    name[n] = 0;
    const bool gone = page[0] == 1 && gone_folder(name);
    if (gone || w.gone) {
        if (gone && w.gone && join(path, job_tmp, "/", name) && tree_begin(w.tree, path)) w.removing = 1;
        else ++w.skip;
        if (gone && !cleanup_due) cleanup_later();
        return tree_more;
    }
    const bool found = resumable(name, page[0] == 1);
    if (found && w.resumable == 3) w.resumable = xy_forever::usb_menu::plan_running() ? 1u : 0u; // (one read)
    const bool kept = found && w.resumable;
    if (kept) w.resumable = 2;
    uint32_t size; // an upload's tmp file left behind; a progress record not kept
    if (page[0] == 0 && join(path, job_tmp, "/", name) &&
        (file_engine::upload_size(path, size) || (!kept && resumable(name, false))))
        return tree_change(0x25u, path) == P::s_ok ? tree_more :
                                                     tree_failed; // unlink (uploading(): never the open one)
    if (page[0] == 1 && swept_folder(name) && !kept && join(path, job_tmp, "/", name) && !xt::same(path, w.keep) &&
        tree_begin(w.tree, path))
        w.removing = 1;
    else ++w.skip;
    return tree_more;
}
static void sweep_begin(Sweep& w, const char* keep, bool resumable = false) {
    w.removing = w.skip = w.calls = 0;
    w.resumable = resumable ? 3u : 0u;
    w.gone = 0;
    join(w.keep, keep, "");
}
void deleted_sweep_begin(U32* files) {
    static U32 uncounted XYF_DATA = 0;
    Sweep& w = slot().leftovers;
    const U32 kept = w.resumable; // the startup sweep's, asked before a later collection
    sweep_begin(w, "");
    w.resumable = kept;
    w.gone = files ? files : &uncounted;
}
U32 deleted_sweep_step() { return sweep_step(slot().leftovers, slot().page); }
// Anything in tmp/ but the deleted packs' own folders: a paused import or a computer's staging, whose blobs no list
// names yet. Unreadable: as if there were.
bool cleanup_blocked() {
    ContentIo io = {0};
    char name[file_client::max_name + 1];
    uint32_t kind = 0;
    int n;
    for (U32 i = 0; (n = io.list_one(job_tmp, i, name, kind)) > 0; ++i)
        if (kind == 1 && !gone_folder(name)) return true;
    return n < 0;
}
U32 system_free(U32& kib, U32* bytes) {
    uint8_t space[file_client::space_bytes];
    const auto r = file_client::statfs("/yaffs2", space);
    if (r.outcome) return file_client::status(r.outcome);
    if (r.value || !P::get32(space)) return P::s_storage;
    U32 hi = 0, lo = 0;
    storage_space_product(P::get32(space), P::get32(space + 8), hi, lo);
    kib = hi >= 0x400u ? 0xffffffffu : (lo >> 10) | (hi << 22);
    if (bytes) *bytes = hi ? 0xffffffffu : lo;
    return P::s_ok;
}
// leftover tmp/ folders (swept_folder) and tmp/put-* files (a cut cable, a power cut, a cleanup
// that failed) are removed when the USB service starts. Once the library is ready (A serves), A is asked once (a_serving), then one sweep_step per
// menu pass while nothing else uses the files (no job, upload, window close or MTP operation); the job
// slot's sweep and page are free then. A job that starts ends it. Bounded: sweep_cap calls, the first failure ends it.
volatile U32 gc_defer_ms XYF_DATA = 0;
volatile U32 boot_sweep XYF_DATA =
    0; // 0 waiting, 1 running, 2 ended, 3 the collection due, 4 the deleted packs' folders
// A deleted pack's cleanup (docs/storage/deleted-packs.md): its folder waits in tmp/ (pj_move). While the menu
// sits idle the blobs nothing refers to go first, then the folder. cleanup_rest: not before this is over (now() at the
// last try that could not run, 0 none); cleanup_failed: that one failed, so nobody waits for the cleanup until the next
// try; cleanup_free: free space to be looked at (after a transfer).
volatile U32 cleanup_due XYF_DATA = 0;
volatile U32 cleanup_ask XYF_DATA = 0;
static U32 cleanup_rest XYF_DATA = 0, cleanup_failed XYF_DATA = 0, cleanup_free XYF_DATA = 0;
volatile U32 input_ms XYF_DATA = 0; // the last key's or knob's now() | 1
volatile U32 mtp_files_ms XYF_DATA = 0; // the last MTP operation's end, the same
static const U32 cleanup_rest_ms = 30000, cleanup_quiet_ms = 1000, cleanup_slice_ms = 3;
void cleanup_later() {
    cleanup_due = cleanup_free = 1;
    cleanup_rest = cleanup_failed = 0;
}
static bool mtp_within(U32 ms) { return mtp_files_ms && now() - (mtp_files_ms & ~1u) < ms; }
// A key, a knob, a request or an MTP operation a moment ago: they come first.
static bool cleanup_held() {
    const U32 t = now();
    return hash_active || !menu_link::usb_idle() || t - rx_quiet_from < 100u || (input_ms && t - input_ms < 500u) ||
           mtp_within(500);
}
bool cleanup_works() { return cleanup_due && (blob_collecting || boot_sweep == 4) && !cleanup_held(); }
// A computer stages something of its own (MTP's first change, a file.mkdir or file.copy in tmp/): a sweep not over
// ends here, so it never takes the new folder for a leftover. The next start or package session's end sweeps again.
void sweep_yield() {
    if (boot_sweep < 2) boot_sweep = 2;
}
void sweep_yield_to(const char* path) {
    if (inside(path, job_tmp)) sweep_yield();
}
// Background collection yields only between completed IO calls. Foreground
// jobs may then reuse the workspace; deletion was based on a complete snapshot.
void stop_idle_gc() {
    if (!blob_collecting) return;
    xyf::blob::Collect& g = slot().garbage;
    ContentIo io = {0};
    xyf::blob::collect_close(g, io);
    blob_collecting = 0;
    boot_sweep = 3;
    gc_defer_ms = now();
}
// Ended, but deleted packs are left: again from the collection on (every list read anew), once nothing runs. Not while a
// firmware's delete mark waits: its plan compares the blobs with the live files first.
static void cleanup_again() {
    if (!cleanup_due) return;
    const bool transfer = uploading() XYF_OR_MTP_BUSY;
    if (transfer) cleanup_free = 1;
    if (transfer || (cleanup_rest && now() - cleanup_rest < cleanup_rest_ms) || job_running() || closing ||
        xy_forever::mods_io::setup_or_plan() || xy_forever::mods_io::marks_wait())
        return;
    cleanup_failed = 0;
    boot_sweep = 3;
}
static void cleanup_put_off() {
    boot_sweep = 2;
    cleanup_rest = now() | 1u;
}
void cleanup_fail() {
    cleanup_ask = 0;
    cleanup_failed = 1;
    cleanup_put_off();
}
// Whether it can run now, on the screen too (a content journal suspends every blob deletion).
bool cleanup_can() { return cleanup_due && !cleanup_failed && !cleanup_blocked() && !journal_kept(); }
// The collection's next slice (some 15,000 short steps for 2,700 blobs: one a pass took over a minute); with a cleanup
// due the folders after it.
static __attribute__((noinline)) void collect_turn() {
    if (job_running_not_gc() || uploading()) return stop_idle_gc(); // (each stops it before it starts)
    if (cleanup_held()) return;
    xyf::blob::Collect& g = slot().garbage;
    GarbageIo io;
    io.link = 0;
    const U32 start = now();
    int done;
    do done = xyf::blob::collect_step(g, io);
    while (!done && now() - start < cleanup_slice_ms);
    if (!done) return;
    xyf::blob::collect_close(g, io);
    blob_collecting = 0;
    boot_sweep = 2;
    if (cleanup_due && done < 0) cleanup_fail();
    else if (cleanup_due) {
        deleted_sweep_begin();
        boot_sweep = 4;
        return;
    }
    settle_begin();
}
// A slice of the deleted packs' folders, their blobs gone.
static __attribute__((noinline)) void folders_turn() {
    const U32 start = now();
    U32 t;
    do t = deleted_sweep_step();
    while (t == tree_more && now() - start < cleanup_slice_ms);
    if (t == tree_more) return;
    if (t == tree_failed) cleanup_fail();
    else {
        boot_sweep = 2;
        cleanup_due = cleanup_ask = 0;
        xy_forever::usb_menu::content_stale(); // the free space
    }
    settle_quiet = 1;
    settle_begin();
}
static bool quiet_for(U32 ms) {
    return menu_link::usb_idle() && now() - rx_quiet_from >= ms && now() - gc_defer_ms >= ms && !mtp_within(ms);
}
// The free space after a transfer: too little for the next upload, the cleanup is asked for now, on the screen.
static __attribute__((noinline)) void cleanup_space() {
    U32 kib;
    if (!cleanup_free || !quiet_for(cleanup_quiet_ms) || !a_serving() || file_client::mount_ready(mounted) != P::s_ok ||
        system_free(kib))
        return;
    cleanup_free = 0;
    if (!cleanup_ask && kib < cleanup_reserve_kib && cleanup_can()) cleanup_ask = 1;
}
static __attribute__((noinline)) void collect_due() {
    // nor while the sweep kept resumable work: an import cut between its member's rename into the blob and
    // the link back holds that blob alone
    if (journal_present || slot().leftovers.resumable == 2) return cleanup_put_off();
    if (!quiet_for(cleanup_due ? cleanup_quiet_ms : storage_server::window_settle_ms)) return;
    if (writes_due) {
        if (cleanup_due) settle_begin();
        return;
    }
    // A cut after a firmware deletion leaves only its live aliases and blob names.
    // The resumed plan needs both to compare their identities before pruning.
    if (!a_serving() || xy_forever::usb_menu::plan_running() || (cleanup_due && cleanup_blocked()))
        return cleanup_put_off();
    xyf::blob::collect_begin(slot().garbage, XYF_PTR(uint8_t*, job_work_end - xyf::blob::index_bytes),
                             xyf::blob::index_bytes, true);
    blob_collecting = 1;
}
// The first new name in blobs/ after a start makes yaffs read the header of every file there, about 1 s at 2,650 files
// (storage_server_blobs.ipp load_blobs): read here instead, a slice a pass while the menu sits idle. A goes on where it
// was, so whatever comes between costs nothing. It only reads.
static U32 blobs_unread XYF_DATA = 1;
static __attribute__((noinline)) bool blobs_turn() {
    if (!blobs_unread || !boot_sweep || blob_collecting || cleanup_ask || job_running() || closing ||
        uploading() XYF_OR_MTP_BUSY || cleanup_held() || xy_forever::mods_io::setup_or_plan())
        return false;
    if (!a_serving() || file_client::mount_ready(mounted) != P::s_ok) {
        blobs_unread = 0;
        return false;
    }
    const file_client::Reply r = file_client::load_blobs();
    if (r.outcome == file_client::link) mounted = file_client::mounted_stale;
    if (r.outcome || r.value != 1) blobs_unread = 0;
    return true;
}
void boot_sweep_turn() {
    if (mounted == file_client::mounted_stale) {
        if (boot_sweep == 2) return;
        blob_collecting = 0;
        boot_sweep = 2;
        return;
    }
    if (blobs_turn()) return;
    if (boot_sweep == 2) return cleanup_again();
    if (blob_collecting) return collect_turn();
    if (job_running()) {
        if (boot_sweep < 3) boot_sweep = 2;
        else if (boot_sweep == 4) boot_sweep = 3; // the lists may change: from the collection on
        return;
    }
    if (closing) return;
    if (uploading() XYF_OR_MTP_BUSY) {
        cleanup_free = 1;
        return;
    }
    if (!boot_sweep && xyf_boot::storage_view() != xyf::menu::storage_ready) return;
    if (boot_sweep >= 3 && cleanup_due) {
        if (cleanup_held() || xy_forever::mods_io::setup_or_plan()) return;
        cleanup_space();
    }
    if (boot_sweep == 4) return folders_turn();
    if (boot_sweep == 3) return collect_due();
    JobSlot& s = slot();
    if (!boot_sweep) {
        boot_sweep = a_serving() ? 1u : 2u;
        sweep_begin(s.leftovers, "", boot_sweep == 1); // kept while the plan is unfinished (plan_running)
        return;
    }
    if (sweep_step(s.leftovers, s.page) != tree_more) {
        boot_sweep = 3;
        gc_defer_ms = now();
    }
}
// ---- The save-time log (save_log.hpp): the times of the running Save or switch ----------

xl::Times save_times XYF_DATA = {};
volatile U32 save_active XYF_DATA = 0; // a menu Save holds save_times
void save_lap(U32 part) { xl::lap(save_times, now(), part); }

void job_pump() {
    // The slot's job only (job_running() also covers the pack import).
    if (package_active || blob_collecting || job_state != job_busy) return;
    if (job_kind == uninstall_kind) return; // uninstall_turn owns the outer job
    if (job_kind == 2) return config_pump(); // the config job
    if (job_kind == 3) return adopt_pump(); // the stock entry's adoption
    if (job_kind == 4) return workspace_pump(); // workspace swapper
    if (job_kind) return content_pump();
}
}
