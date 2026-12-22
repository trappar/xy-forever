// The USB service's adopt unit (usb_menu_adopt.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_ADOPT_HPP
#define XYF_USB_MENU_ADOPT_HPP
#include "menu/usb_menu_internal.hpp"
#include "../../native/shared_const.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_list.hpp"
namespace usb_service {
// ---- The stock entry's adoption as the job slot's fourth kind (job_kind 3) ---------------------
// A library with no stock entry and no default (the first start after Track 5 wrote XY Forever): the converge
// sequence (mods_io check) asks for it. The stock updater's own os.ldr (/yaffs2/upgrade/..., only read) is
// hashed first, before anything is written: it must be the exact stock 1.2.1 image (stock_os_bytes, stock_os_sha256,
// as boot.uninstall admits). Then, in A's write window: tmp/adopt-ID/ swept and made, os.ldr copied and read back
// (its SHA-256 the one hashed first; the copy itself is not hashed), manifest.json and files.sha256 written and
// read back (as `xyf_host.py library-add` and a package
// publish write them), the folder renamed in as firmware/ID (one rename: a cut leaves only tmp/, which the next
// adoption sweeps), A's window closed (A rescans), then the default (default_commit). copy 0: the entry is there,
// only the default. The same single-job rule as every job (busy_refuses answers busy); job.status reports it: phase 1
// hashing, 5 copying, 6 reading back (done/total: bytes), 7 the entry's texts, rename and default; 8 done with detail
// the id, 9 failed (error 4 the file is missing, 10 not the stock image, 17 firmware/ID is there already, else
// 16 write, 18 read back, 21 link; 8 the library unread: no catalog, or firmware/ID there but not in A's catalog, as
// after A's scan failed, code storage; 17 with code state only for an entry A listed); detail "adopt ID" while it runs
// and when it failed.
// the content set's mode (adopt_content, job_kind 3 too): an OS 1.2.1 entry without content.sha256 gets its
// content set from the live content, as `xyf_host.py library-add --content` writes it from the owner's copy. Only read,
// before anything is written: the content state must be official (no other firmware's content installed); /yaffs2/content/ is
// listed (dlc/ and user/ aside: sound packs and the owner's), its official paths sorted bytewise
// (official_content.hpp; other files stay where they are, outside the set) and each file hashed: the content as
// found, whatever its bytes (a link, a path too long for a list or past the list's bound is left out, and stays). An
// op1_factory.json that is not the official one is put back by keeping only the official lists' official entries
// (xo::restore) when that gives the official SHA-256, else it is listed as found. Then, in A's write window:
// firmware/ID/firmware.version written and read back, the put-back catalog (only when it was put back) through an
// upload's name (tmp/put-...), read back and renamed over the live file (a cut leaves the old file or the new one),
// then the list written to tmp/cset-ID, read back and renamed in as firmware/ID/content.sha256: the list last, so it is
// never there without its version. Nothing is removed. Phases: 1 reading (done/total: the content's bytes, as listed),
// 7 writing; detail "content ID". The same one-job rule, slices and window as the adoption.
// the previous OS (adopt_previous): /yaffs2/previous-os.ldr, the os.ldr the device ran before XY Forever (the
// install page moves it there), hashed first; missing (error 4), the stock 1.2.1 image or an XY Forever image (one holding
// "/yaffs2/xy-forever/"; error 9): no entry. An Open-XY build (its boot label "OPEN <version>-1.2.1") is named "Open-XY
// <version>", anything else "Previous OS". Then the content is listed: its files that are not official content (regular
// files at most two folders deep with a path a list holds, through xyf::content::allowed) and op1_factory.json are the
// entry's own content. In A's write window tmp/adopt-ID/ (and its content/) is made (a cut one's files are written over),
// os.ldr moved into it (renamed: no second copy; a cut first start's is found there; not read back, a rename moves
// no bytes); the kept files stay where they are, each hashed (its folders made in content/, where the
// content switch moves it before it removes it: content_job.hpp st_keep), so the first start needs no room for
// them; only op1_factory.json, which every switch writes over, is copied to content/ and read back. Then manifest.json
// ("content":"found": the entry carries its own content) and files.sha256 (its content/ lines, manifest.json, os.ldr)
// written and read back, the folder renamed in as firmware/ID and made the default. Not installed for it (a cut
// switch, or not the official state): only the catalog is its own.
// a stock previous-os.ldr is no previous OS; once the OS 1.2.1 entry holds that image it is removed (pv_drop).
// upgrade/'s OS (adopt_upgrade): upgrade/'s os.ldr when it is neither stock 1.2.1 nor an XY Forever image, copied as
// the stock entry is, named from upgrade/'s os.version (upgrade_name); not hashed again when this boot found it stock
// 1.2.1 already (upgrade_stock).
// the first start's content (adopt_found): adopt_content's set for the OS 1.2.1 entry (when there is one) and
// whether it differs from official (a file changed or missing: the list's SHA-256 is not the official one). With the
// previous entry there
// and not yet installed, its files are hashed too, and the live content stays as it is: content-official/ gets the list
// and the official op1_factory.json (put back, else as found), content-state.json says installed for the previous entry
// (its files), then xy-forever/found.json ({"differs":true|false}) and the list last. Without it, found.json comes before the list.
// adopt_uninstall_tidy: before an uninstall, with every official path in the restored 1.2.1 set, only
// op1_factory.json is read (cs_catalog) and put back when Open-XY added to it; the other files are removed (cs_extras:
// regular files only, a link stays), then each folder whose every entry went, deepest first (cs_folders: never content/
// itself, nor a folder that was empty). Its detail is "tidy ID".
namespace xa {
XYF_SHARED_CONST char source[] = "/yaffs2/upgrade/firmware/blackfin/bin/os.ldr";
// the OS 1.2.1 entry's copies, in order: the first whose bytes are stock 1.2.1 is adopted, so the entry is made
// when upgrade/firmware/blackfin/bin/os.ldr is missing (an uninstall, or its rehearsal, leaves stock 1.2.1 as the root
// os.ldr).
const char* const stock_sources[3] = {source, "/yaffs2/os.ldr", "/yaffs2/previous-os.ldr"};
const U32 stock_count = 3;
// the previous entry's: previous-os.ldr (the install page moved the OS there), its copy a cut first start moved
// into tmp/adopt-previous/ already, then the root os.ldr itself (an uninstall rehearsal leaves the OS it restored
// there, with XY Forever still in the boot partition). The first that is another OS (not stock 1.2.1, not an XY Forever
// image) is moved in.
// Last, with no OS 1.2.1 entry, upgrade/'s os.ldr (copied: upgrade/ is never changed), named as the upgrade entry is: the
// developer's rule takes whatever OS file there is, and this one boots with the content as found.
const char* const previous_sources[4] = {"/yaffs2/previous-os.ldr", "/yaffs2/xy-forever/tmp/adopt-previous/os.ldr",
                                         "/yaffs2/os.ldr", source};
const U32 previous_count = 4, previous_moved = 1, previous_upgrade = 3;
XYF_SHARED_CONST char previous_source[] = "/yaffs2/previous-os.ldr", previous_id[] = "previous",
                      stock_id[] = "opxy-121";
XYF_SHARED_CONST char upgrade_id[] = "upgrade";
// the OS copies the uninstall checks, in its order (usb_menu_uninstall.cpp; adopt_check the same): upgrade/'s,
// the library's OS 1.2.1 entry's, then the previous entry's, then the upgrade entry's (each as its manifest's SHA-256)
const char* const check_sources[4] = {source, "/yaffs2/xy-forever/firmware/opxy-121/os.ldr",
                                      "/yaffs2/xy-forever/firmware/previous/os.ldr",
                                      "/yaffs2/xy-forever/firmware/upgrade/os.ldr"};
const U32 check_count = 4, check_previous = 2, check_upgrade = 3;
const char* const check_ids[2] = {previous_id, upgrade_id}; // check_sources[2], [3]
const char* const check_manifests[2] = {"/yaffs2/xy-forever/firmware/previous/manifest.json",
                                        "/yaffs2/xy-forever/firmware/upgrade/manifest.json"};
// upgrade/'s os.ldr's own version text ("1.2.5+0@<commit>"), for the upgrade entry's name
XYF_SHARED_CONST char upgrade_version[] = "/yaffs2/upgrade/firmware/blackfin/bin/os.version";
XYF_SHARED_CONST char root[] = "/yaffs2/xy-forever", tmp[] = "/yaffs2/xy-forever/tmp",
                      firmware[] = "/yaffs2/xy-forever/firmware";
const char* const names[3] = {"os.ldr", "manifest.json", "files.sha256"};
XYF_SHARED_CONST char content[] = "/yaffs2/content", state_old[] = "/yaffs2/xy-forever/content-state.json.old";
XYF_SHARED_CONST char live_catalog[] = "/yaffs2/content/op1_factory.json";
// The list's bounds (docs/storage/packages.md: files.sha256's 4096 entries of at most 160 path bytes). An entry's own
// content: at most kept_max files beside op1_factory.json, manifest.json and os.ldr.
const U32 max_files = 4096, max_folders = 1024, max_rel = 160, pool_bytes = 0x40000u, text_bytes = 0x100000u;
const U32 kept_max = max_files - 3, max_image = 0x1000000u;
const U32 line_bytes = 64 + 2 + max_rel + 1;
// each file read in halves of file_client's read-ahead buffer (as the pack import): one left out while
// B hashes the other.
const U32 half_bytes = file_client::stream_max;
static_assert(2 * half_bytes <= file_client::stream_capacity, "two halves");
}
enum AdoptStep : U32 {
    ad_find = 0,
    ad_open,
    ad_hash,
    pv_drop, // previous-os.ldr, stock 1.2.1 that the OS 1.2.1 entry holds, removed
    ad_window,
    ad_sweep,
    ad_rmdir,
    ad_mkdir,
    ad_copy_open,
    ad_copy,
    ad_copy_close,
    ad_back,
    ad_kept, // a kept file's lines
    pv_file, // the previous entry's own content, one file at a time: its folders made, opened (then ad_copy)
    ad_rename,
    cs_entry, // the content set's steps
    cs_state,
    cs_root,
    cs_list,
    cs_open,
    cs_read,
    cs_catalog, // the uninstall's check reads only op1_factory.json
    cs_keep, // only the saved official copies: the set's list, then the live catalog
    cs_compare,
    cs_window,
    cs_sweep,
    cs_write,
    cs_back,
    cs_rename,
    cs_extras, // another tool's files removed (an uninstall), then the folders they leave empty
    cs_folders,
    ad_closing,
    ad_ended
};
// The content set's outputs (a.sub; cs_out) and its plan's other steps (AdoptSlot::plan).
// the outputs a job writes (a.sub; cs_out), each through an upload's name, read back and renamed over its place,
// in its plan's order (AdoptSlot::plan); do_rename: the adoption's folder renamed in as the entry.
enum CsOutput : U32 {
    out_catalog = 0, // the official op1_factory.json put back over the live one (only when it was)
    out_list, // firmware/ID/content.sha256 (the set's last file)
    out_saved_list, // content-official/content.sha256, op1_factory.json (a.record, a.keep)
    out_saved_catalog,
    out_record, // content-state.json: installed for the previous entry
    out_manifest, // tmp/adopt-ID/manifest.json, files.sha256
    out_files,
    out_version, // firmware/ID/firmware.version
    out_note, // xy-forever/found.json
    do_rename
};
struct AdoptSlot {
    ContentIo io;
    int in, out;
    U32 id, step, at, error, code, started_ms, ended_ms, hash, crc, bytes, copy, sub, text_n, debris, total, half,
        ahead;
    U32 removed, restored; // what the uninstall's check did (files removed; 1: op1_factory.json put back)
    // the image the hash pass found (its copy is read back against it); its marks (the XY Forever path matched so
    // far, Open-XY's label: "OPEN " matched so far, then its text); the previous entry's next kept file; the content
    // set's OS 1.2.1 entry due (stock), the previous entry's: its record due (previous: adopt_previous) or the saved
    // official copies (adopt_found); the live catalog may be put back (live: the official state); whether the set
    // differs from official; the plan of outputs (CsOutput), the next one.
    U32 image_bytes, mark_xyf, mark_open, label_n, label_on, kept_at, stock, record, live, differ, plan_n, plan_at;
    // XY Forever's saved official copies due from the stock set (the official state, the catalog its list's)
    U32 keep;
    U32 leg; // what ad_copy copies: 0 os.ldr, 1 the previous entry's kept file kept_at
    U32 moved; // the previous os.ldr is in tmp/adopt-previous/ already (a cut first start moved it)
    U32 from, differs; // the copy checked (xa::stock_sources, xa::previous_sources); upgrade/'s was there and not
    // stock 1.2.1 (the previous entry: one was there and not another OS)
    U32 plan[10];
    uint8_t image[32], got[32];
    char label[24], version[16];
    xyf_core::hash::Sha256 sha;
    char target[32], detail[40], folder[96], temp[64], path[file_engine::max_path];
    char text[512];
    uint8_t piece[file_client::piece_max];
};
// In the content switch's work region, as the config job (one job at a time).
static inline AdoptSlot& aslot() {
    return *XYF_PTR(AdoptSlot*, XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes);
}
// the content set's listing and list, above the save log's text (as the pack import's work: one job at a time).
struct ContentSetWork {
    U32 files, folders, pool_n, text_n, folder_at, skip, file_at;
    U32 dir; // the folder being listed, open (0: none)
    // op1_factory.json as read (catalog_n over catalog_max: too large to keep), then the official bytes put back
    // (restored, restored_n; 0: none); catalog_ref: its path in the pool (~0u: none found).
    U32 catalog_n, restored_n, catalog_ref;
    // the files that are not official content (extras; sorted, but for an uninstall's: each with its folder's
    // index), the next one hashed; per folder: its parent's index, its entries and how many of them were removed (all:
    // it goes too). record_n: the content state record made (record).
    U32 extras, extra_at, record_n;
    uint8_t catalog[xyf::official::catalog_max], restored[xyf::official::catalog_max];
    U32 file_ref[xa::max_files]; // pool offsets of the files' paths (relative to content/), sorted bytewise
    U32 folder_ref[xa::max_folders]; // the folders still to list, in the order found ("" the root)
    U32 extra_ref[xa::max_files], extra_in[xa::max_files];
    U32 folder_up[xa::max_folders], folder_n[xa::max_folders], folder_gone[xa::max_folders];
    xyf_core::hash::Sha256 list; // over text, as it grows
    char pool[xa::pool_bytes];
    char text[xa::text_bytes]; // content.sha256 (or the previous entry's files.sha256)
    char record[xa::text_bytes]; // content-state.json, installed for the previous entry
    uint8_t page[file_client::piece_max];
};
constexpr U32 content_set_work = XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes + 0x20000u;
static inline ContentSetWork& cwork() { return *XYF_PTR(ContentSetWork*, content_set_work); }
bool hex_digest(const char* t, uint8_t* out);
// The official set's digests: in the simulator, XYF_SIM_OFFICIAL_CONTENT="<list hex> <catalog hex>" (its tests'
// synthetic content) replaces them.
// The stock image the adoption takes (usb_menu.hpp stock_os_bytes, stock_os_sha256): in the simulator,
// XYF_SIM_STOCK_OS="<sha256 hex> <bytes>" replaces it, so a test's synthetic stock, which its synthetic mod packages
// need, can be set up from the stock updater's place.
static inline const uint8_t* stock_sha() {
#if defined(XYF_SIM)
    static uint8_t sim[32];
    const char* e = getenv("XYF_SIM_STOCK_OS");
    if (e && hex_digest(e, sim) && e[64] == ' ') return sim;
#endif
    return usb_menu::stock_os_sha256;
}
static inline U32 stock_bytes() {
#if defined(XYF_SIM)
    const char* e = getenv("XYF_SIM_STOCK_OS");
    if (e && e[64] == ' ') {
        U32 n = 0;
        for (const char* p = e + 65; *p >= '0' && *p <= '9'; ++p) n = n * 10 + U32(*p - '0');
        return n;
    }
#endif
    return usb_menu::stock_os_bytes;
}
// the most files the previous entry keeps beside op1_factory.json: in the simulator, XYF_SIM_KEPT_MAX="<n>"
// (smaller) replaces it, so a test proves the bound without copying four thousand files.
static inline U32 kept_max() {
#if defined(XYF_SIM)
    const char* e = getenv("XYF_SIM_KEPT_MAX");
    U32 n = 0;
    for (; e && *e >= '0' && *e <= '9'; ++e) n = n * 10 + U32(*e - '0');
    if (n && n < xa::kept_max) return n;
#endif
    return xa::kept_max;
}
static inline const uint8_t* official_digest(bool catalog) {
#if defined(XYF_SIM)
    static uint8_t sim[64];
    const char* e = getenv("XYF_SIM_OFFICIAL_CONTENT");
    if (e && hex_digest(e, sim) && e[64] == ' ' && hex_digest(e + 65, sim + 32)) return catalog ? sim + 32 : sim;
#endif
    return catalog ? usb_menu::official_catalog_sha256 : usb_menu::official_list_sha256;
}
// All official files' bytes, for a job's progress. In the simulator, XYF_SIM_OFFICIAL_BYTES="<n>" replaces it.
static inline U32 official_bytes() {
#if defined(XYF_SIM)
    const char* e = getenv("XYF_SIM_OFFICIAL_BYTES");
    U32 n = 0;
    for (; e && *e >= '0' && *e <= '9'; ++e) n = n * 10 + U32(*e - '0');
    if (n) return n;
#endif
    return usb_menu::official_files_bytes;
}
#if defined(XYF_SIM)
const char* sim_official();
#endif
static inline const uint32_t* official_paths(U32& n) {
#if defined(XYF_SIM)
    static uint32_t table[256];
    if (const char* p = sim_official()) {
        while (*p && *p != ' ') ++p;
        n = 0;
        for (; *p == ' ' && n != 256; p += 9, ++n) {
            table[n] = 0;
            for (U32 i = 1; i != 9; ++i) table[n] = table[n] << 4 | U32(p[i] <= '9' ? p[i] - '0' : p[i] - 'a' + 10);
        }
        return table;
    }
#endif
    n = xo::path_count;
    return xo::path_hashes;
}
bool official_path(const char* rel);
__attribute__((noinline)) U32 restore_catalog(uint8_t* t, U32 n);
bool catalog_put_back(ContentSetWork& w);
const xyf::catalog::Item* official_121(const char* id, bool& found);
void cs_begin(AdoptSlot& a);
U32 catalog_index(const char* id);
U32 adopt_begin(const char* id, U32 mode);
void adopt_fail(AdoptSlot& a, U32 error, U32 code);
void hex_text(char* out, const uint8_t* d);
bool record_sha(const char* path, uint8_t* out);
void check_stop();
bool upgrade_name(AdoptSlot& a);
bool adopt_list_tail(AdoptSlot& a, ContentSetWork& w);
}
#endif
