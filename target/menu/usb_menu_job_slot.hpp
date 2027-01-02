// The USB service's job_slot unit (usb_menu_job_slot.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_JOB_SLOT_HPP
#define XYF_USB_MENU_JOB_SLOT_HPP
#include "menu/usb_menu_internal.hpp"
#include "platform/decimal.hpp"
#include "records/replace.hpp"
#include "../../native/shared_const.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_menu_log.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
namespace usb_service {
U32 restore_catalog(uint8_t* t, U32 n);
struct ContentIo {
    U32 link;
    int fail(const file_client::Reply& r);
    static bool writable(const char* p);
    int open(const char* p, bool write);
    int read(int fd, uint8_t* out, U32 n);
    // The next bytes of a file read only this way, at bytes: their count, 0 at the end, -1 failed. A reads ahead into
    // file_client's stream buffer meanwhile, also across menu passes, and close() takes the read still out. The bytes
    // stay until the file's next read or close, as nobody else reads into that buffer while a job runs (mtp_prepare holds
    // MTP's operations); read singly, while another's request is out, only with a spare (piece_max bytes). Beside a pack
    // import's source the buffer is the part the source leaves free.
    int read_on(int fd, const uint8_t*& bytes, uint8_t* spare = 0, U32 most = file_client::stream_max);
    // The same, hashed (and copied to out: more than room is returned, not copied). With out in 8 KiB pieces: with
    // 32 KiB ones, a USB answer took 0.9 s in both first stock checks timed after a start.
    int read_hash(int fd, xyf_core::hash::Sha256& sha, uint8_t* out = 0, U32 room = 0);
    // The same for a copy, whose bytes stay.
    int read_keep(int fd, xyf_core::hash::Sha256& sha, uint8_t* spare, const uint8_t*& bytes);
    int write(int fd, const uint8_t* data, U32 n);
    int close(int fd);
    int unlink(const char* p);
    int rmdir(const char* p);
    int mkdir(const char* p);
    int rename(const char* from, const char* to, bool over = false);
    // File metadata from the existing stat RPC. Return 1 for an absent name.
    int stat_asset(const char* path, xyf::managed_asset::File& file);
    int stage_blob_link(const char* temporary, const uint8_t* hash);
    // One new scratch file at a time. Sealed except during stock restore. Close also closes a local copy source.
    int create_blob(const char* path, bool ordinary = false);
    int put_blob(const uint8_t* data, U32 n);
    int close_blob();
    int publish_blob_link(const char* from, const char* to);
    // op1_factory.json with another tool's additions dropped, in place (the content switch checks the
    // SHA-256): its new length, 0 when it cannot be put back.
    U32 put_back(uint8_t* t, U32 n) { return restore_catalog(t, n); }
    int list_one(const char* folder, U32 skip, char* name, uint32_t& kind);
    // one folder read in order through one open folder, a readdir per entry (list_one reads past skip entries
    // every call). open_dir: 1 open (dir), 0 absent, -1 failed; read_dir: 1 an entry (kind as list_one's, by the
    // entry's type: 0 file, 1 folder, 2 other), 0 the end, -1 failed.
    int open_dir(const char* folder, uint32_t& dir);
    int read_dir(uint32_t dir, char* name, uint32_t& kind);
    int close_dir(uint32_t dir);
    int absent(const char* path); // 1 no such name in its folder, 0 there (a link to nothing too), -1 failed
    U32 pack_files(const char* id); // the files pack id's record counts, 0 not known
    bool lost() const { return link != 0; }
};
bool journal_kept();
struct GarbageIo : ContentIo {
    int prepare_write() {
        if (link || journal_kept()) return -1;
        const U32 code = enter_writes();
        if (code != P::s_ok) {
            if (code == P::s_link) link = 1;
            return -1;
        }
        return 0;
    }
    int open(const char* p, bool write) { return write && prepare_write() ? -1 : ContentIo::open(p, write); }
    int unlink(const char* p) { return prepare_write() ? -1 : ContentIo::unlink(p); }
};

// ---- B's job slot: the state every job shares (the region, the busy gate, tmp/'s sweep, the idle collector) -----
// A content switch, the config job, an adoption, a workspace swap and the uninstall run in XYF_JOB_REGION
// (cold_layout.hpp: 8 MiB on B), each with its own slot after this one (usb_menu_content.cpp and the rest). One job
// at a time; while it runs, a request the busy rule refuses answers busy (busy_refuses, storage_held).
// Every file call is one bounded file-client request. The boot sweep removes tmp/'s leftovers (sweep_step) and then
// collects unreferenced blobs (the idle collector, boot_sweep_turn).
const U32 job_slot_bytes = 0x40000u, job_slice_ms = 20, job_say_ms = 1000;
// the menu log's slot (usb_menu_menu_log.cpp) above the work, then the MTP session's slot at the top.
const U32 job_work_end = menu_log_area;
const U32 mtp_slot_bytes = 0x10000u, mtp_slot = XYF_JOB_REGION_END - mtp_slot_bytes;
using xyf::records::scratch_folder;
XYF_SHARED_CONST const char* firmware_root = "/yaffs2/xy-forever/firmware";
bool resumable(const char* name, bool folder);
const U32 uninstall_kind = 5;
void uninstall_view(JobView& view);
enum JobState : U32 { job_none = 0, job_busy, job_ended };
// Removing one folder tree under tmp/ in bounded steps (tree_step), and the sweep of leftovers.
struct Tree {
    char path[file_engine::max_path];
    U32 root;
    U32 at, left; // a kept page's next entry, and how many are left
    U32 single;   // the next page of one entry: back from a folder, the next is likely one too
};
// a folder tree's files counted before it is removed (the uninstall's count: tree_step's files of these): a
// page of entries per call, into a folder as it is met; skip[d]: the entries of depth d's folder seen. tree_more,
// tree_done, or tree_failed (deeper than walk_depth, a path too long, a list refused).
// kept (page: 1 KiB or more; the caller's to walk to its end): a folder stays open from page to page, so each entry is
// read once. Opened again for each page, 2,670 stored files in one folder cost about 330,000 reads: 93 s (2026-12-25).
const U32 walk_depth = 16;
struct Walk {
    char path[file_engine::max_path];
    U32 root, depth, files, skip[walk_depth];
    uint32_t dir; // the folder open (0: none)
    U32 pass; // its entries seen before it was opened again
};
struct Sweep {
    Tree tree;
    U32 removing, skip, calls;
    U32* gone; // only the deleted packs' folders (deleted_sweep_begin), their files counted here; 0: the leftovers
    U32 resumable; // the boot plan's resumable work (sweep_step): 1 keep it; 2 it kept some; 3 ask when met
    char keep[file_engine::max_path];
};
struct PackPeek {
    char tfw[file_client::max_name + 1];
    char name[32], folder[xyf::packs::name_bytes];
    U32 bytes, status, done;
};
struct JobSlot {
    uint8_t page[read_range_max]; // the tree steps' listing
    xyf::blob::Collect garbage;
    Sweep leftovers;
    // Persistent across jobs. The Sound packs page shows one scan while the other fills.
    xpk::Actual pack_lists[2];
    mods_io::Buffers mods; // stays separate from both scans, also while a job owns the work region
    // The serial's and the pack step's paths. Here, not in the module's window, where every byte counts. Nothing clears
    // them: each is written before the state beside its user says that it is in use.
    struct Paths {
        char read[file_engine::max_path], list[file_engine::max_path], hash[file_engine::max_path];
        char write_tmp[file_engine::max_path], write_target[file_engine::max_path];
        char pack_from[2][file_engine::max_path], pack_to[2][file_engine::max_path];
    } paths;
    PackPeek peek;
    U32 hashes[4][(sizeof(xyf_core::hash::Sha256) + 3) / 4]; // hashing()
    union {
        Tree tree;
        Walk walk; // a firmware's files counted (pj_count), before its tree goes (pj_tree)
    } pack; // the pack step's
    struct {
        Tree tree;
        Walk walk;
        // The line on the screen that names the OS ("Restoring OP-XY 1.2.1 content"; named(): two in turn, so each new
        // one is a new pointer for the screen's change checks), and a text of its end.
        char said[2][128], end[128];
        char upload[file_engine::upload_bytes];
    } uninstall;
};
extern volatile U32 job_state;
extern volatile U32 job_counter;
extern volatile U32 job_kind;
extern volatile U32 job_usb;
extern U32 plan_step_now;
extern U32 plan_steps_now;
extern char plan_label_now[32];
void job_finish(U32& ended_ms);
void job_status_reply(uint8_t seq, U32 want, const U32 (&values)[11], const char* detail);
static inline JobSlot& slot() { return *XYF_PTR(JobSlot*, XYF_JOB_REGION_BEGIN); }
extern volatile U32 blob_collecting;
extern volatile U32 package_active;
extern volatile U32 package_file;
extern volatile U32 package_ms;
extern volatile U32 package_closed;
extern uint8_t package_token[32];
// Keep the verified upload stable until the choice is committed. Only external writers
// participate: the menu's own log and the save's content and config jobs also use enter_writes.
static inline bool startup_busy() { return xy_forever::mods_io::saving_startup(); }
bool external_change_blocked();
bool serial_change(U32 type);
extern volatile U32 recovery_pending;
extern volatile U32 journal_present;
extern volatile U32 reporting;
extern volatile U32 pack_import_active;
extern volatile U32 pack_holding;
extern volatile U32 pack_taking;
bool job_running_not_gc();
bool job_running();
bool mtp_busy();
// an MTP operation in flight
bool mtp_or_stream(); // or a read stream open (transfer_held)
bool storage_used(); // by a job, its window's close, an MTP operation, a read stream or an upload
#define XYF_OR_MTP_BUSY || mtp_or_stream()
#define XYF_AND_NOT_MTP_BUSY &&!mtp_or_stream()
void stop_idle_gc();
bool storage_held(U32 type);
bool busy_refuses(U32 type, bool later);
bool join(char* out, const char* a, const char* b, const char* c);
bool join(char* out, const char* a, const char* b);
bool join_name(char* out, const char* folder, const char* name); // folder/name
using xyf::decimal_text;
// ---- Bounded tree removal under tmp/, the leftover sweep, the target id and the commit
const U32 one_entry = 6 + file_client::max_name; // a file.list page of one entry
enum TreeStep : U32 { tree_more = 0, tree_done, tree_failed };
bool tree_begin(Tree& t, const char* folder);
U32 tree_change(U32 op, const char* path);
U32 tree_step(Tree& t, uint8_t* page, bool uninstall = false, U32* files = 0, U32 kept = 0);
void walk_begin(Walk& w, const char* root);
U32 walk_step(Walk& w, uint8_t* page, U32 room, bool kept = false);
extern volatile U32 gc_defer_ms;
extern volatile U32 boot_sweep;
void sweep_yield();
void sweep_yield_to(const char* path);
void boot_sweep_turn();
// The deleted packs' cleanup: a plan's delete leaves the folder in tmp/ (cleanup_later), the idle menu does the rest.
// cleanup_ask: do it now, on the screen (mods_io, why_free); 2: an upload waits for it. While it is due the system storage keeps
// cleanup_reserve_kib free, more than the largest .tfw, so an upload always fits; else it is asked for.
const U32 cleanup_reserve_kib = (xyf_core::tfw::max_package_bytes >> 10) + (32u << 10);
extern volatile U32 cleanup_due;
extern volatile U32 cleanup_ask;
extern volatile U32 input_ms, mtp_files_ms;
void cleanup_later();
void cleanup_fail(); // again after a pause
bool cleanup_can();
U32 gone_path(char* out);
bool cleanup_blocked();
bool cleanup_works();
U32 system_free(U32& kib, U32* bytes = 0);
void deleted_sweep_begin(U32* files = 0);
U32 deleted_sweep_step(); // a TreeStep
extern xl::Times save_times;
extern volatile U32 save_active;
void save_lap(U32 part);
void content_pump();
void config_pump();
void adopt_pump();
void workspace_pump();
void job_pump();
}
#endif
