// Part of usb_service.cpp, included there at this point: not compiled alone.
#if defined(XYF_CONTENT_SWITCH)
// ---- The stock entry's adoption (#178) as the job slot's fourth kind (job_kind 3) ---------------------
// A library with no stock entry and no default (the first start after Track 5 wrote XY Forever): the converge
// sequence (xyf_mods_io check) asks for it. The stock updater's own os.ldr (/yaffs2/upgrade/..., only read) is
// hashed first, before anything is written: it must be the exact stock 1.2.1 image (stock_os_bytes, stock_os_sha256,
// as boot.uninstall admits). Then, in A's write window: tmp/adopt-ID/ swept and made, os.ldr copied and read back
// (its SHA-256 the one hashed first; #419: the copy itself is not hashed), manifest.json and files.sha256 written and
// read back (as `xyf_host.py library-add` and a package
// publish write them), the folder renamed in as firmware/ID (one rename: a cut leaves only tmp/, which the next
// adoption sweeps), A's window closed (A rescans), then the default (default_commit). copy 0: the entry is there,
// only the default. The same single-job rule as every job (job_blocks answers busy); job.status reports it: phase 1
// hashing, 5 copying, 6 reading back (done/total: bytes), 7 the entry's texts, rename and default; 8 done with detail
// the id, 9 failed (error 4 the file is missing, 10 not the stock image, 17 firmware/ID is there already, else
// 16 write, 18 read back, 21 link; 8 the library unread: no catalog, or firmware/ID there but not in A's catalog, as
// after A's scan failed, code storage; 17 with code state only for an entry A listed); detail "adopt ID" while it runs
// and when it failed.
// #183, the content set's mode (adopt_content, job_kind 3 too): an OS 1.2.1 entry without content.sha256 gets its
// content set from the live content, as `xyf_host.py library-add --content` writes it from the owner's copy. Only read,
// before anything is written: the content state must be official (no other firmware's content installed); /yaffs2/content/ is
// listed (dlc/ and user/ aside: sound packs and the owner's), its official paths sorted bytewise (#331:
// xyf_official_content.hpp; other files stay where they are, outside the set) and each file hashed: #407, the content as
// found, whatever its bytes (a link, a path too long for a list or past the list's bound is left out, and stays). An
// op1_factory.json that is not the official one is put back by keeping only the official lists' official entries
// (xo::restore) when that gives the official SHA-256, else it is listed as found. Then, in A's write window:
// firmware/ID/firmware.version written and read back, the put-back catalog (only when it was put back) through an
// upload's name (tmp/put-...), read back and renamed over the live file (a cut leaves the old file or the new one),
// then the list written to tmp/cset-ID, read back and renamed in as firmware/ID/content.sha256: the list last, so it is
// never there without its version. Nothing is removed. Phases: 1 reading (done/total: the content's bytes, as listed),
// 7 writing; detail "content ID". The same one-job rule, slices and window as the adoption.
// #407, the previous OS (adopt_previous): /yaffs2/previous-os.ldr, the os.ldr the device ran before XY Forever (the
// install page moves it there), hashed first; missing (error 4), the stock 1.2.1 image or an XY Forever image (one holding
// "/yaffs2/xy-forever/"; error 9): no entry. An Open-XY build (its boot label "OPEN <version>-1.2.1") is named "Open-XY
// <version>", anything else "Previous OS". Then the content is listed: its files that are not official content (regular
// files at most two folders deep with a path a list holds, through xyf::content::allowed) and op1_factory.json are the
// entry's own content. In A's write window tmp/adopt-ID/ (and its content/) is made (a cut one's files are written over),
// os.ldr moved into it (renamed: no second copy; a cut first start's is found there; #419: not read back, a rename moves
// no bytes); the kept files stay where they are, each hashed (its folders made in content/, where the
// content switch moves it before it removes it: xyf_content_job.hpp st_keep), so the first start needs no room for
// them; only op1_factory.json, which every switch writes over, is copied to content/ and read back. Then manifest.json
// ("content":"found": the entry carries its own content) and files.sha256 (its content/ lines, manifest.json, os.ldr)
// written and read back, the folder renamed in as firmware/ID and made the default. Not installed for it (a cut
// switch, or not the official state): only the catalog is its own.
// #417: a stock previous-os.ldr is no previous OS; once the OS 1.2.1 entry holds that image it is removed (pv_drop).
// #417, upgrade/'s OS (adopt_upgrade): upgrade/'s os.ldr when it is neither stock 1.2.1 nor an XY Forever image, copied as
// the stock entry is, named from upgrade/'s os.version (upgrade_name); #419: not hashed again when this boot found it stock
// 1.2.1 already (upgrade_stock).
// #407, the first start's content (adopt_found): adopt_content's set for the OS 1.2.1 entry (when there is one) and
// whether it differs from official (a file changed or missing: the list's SHA-256 is not the official one). With the
// previous entry there
// and not yet installed, its files are hashed too, and the live content stays as it is: content-official/ gets the list
// and the official op1_factory.json (put back, else as found), content-state.json says installed for the previous entry
// (its files), then xy-forever/found.json ({"differs":true|false}) and the list last. Without it, found.json comes before the list.
// adopt_uninstall_tidy (#334): before an uninstall, in the official state with every official path there, only
// op1_factory.json is read (cs_catalog) and put back when Open-XY added to it; the other files are removed (cs_extras:
// regular files only, a link stays), then each folder whose every entry went, deepest first (cs_folders: never content/
// itself, nor a folder that was empty). Its detail is "tidy ID".
namespace xa {
const char source[] = "/yaffs2/upgrade/firmware/blackfin/bin/os.ldr";
// #417: the OS 1.2.1 entry's copies, in order: the first whose bytes are stock 1.2.1 is adopted, so the entry is made
// when upgrade/firmware/blackfin/bin/os.ldr is missing (an uninstall, or its rehearsal, leaves stock 1.2.1 as the root
// os.ldr).
const char* const stock_sources[3] = {source, "/yaffs2/os.ldr", "/yaffs2/previous-os.ldr"};
const U32 stock_count = 3;
// #417: the previous entry's: previous-os.ldr (the install page moved the OS there), its copy a cut first start moved
// into tmp/adopt-previous/ already, then the root os.ldr itself (an uninstall rehearsal leaves the OS it restored
// there, with XY Forever still in the boot partition). The first that is another OS (not stock 1.2.1, not an XY Forever
// image) is moved in.
// Last, with no OS 1.2.1 entry, upgrade/'s os.ldr (copied: upgrade/ is never changed), named as the upgrade entry is: the
// developer's rule takes whatever OS file there is, and this one boots with the content as found.
const char* const previous_sources[4] = {"/yaffs2/previous-os.ldr", "/yaffs2/xy-forever/tmp/adopt-previous/os.ldr",
                                         "/yaffs2/os.ldr", source};
const U32 previous_count = 4, previous_moved = 1, previous_upgrade = 3;
const char previous_source[] = "/yaffs2/previous-os.ldr", previous_id[] = "previous", stock_id[] = "opxy-121";
const char upgrade_id[] = "upgrade";
// #417: the OS copies the uninstall checks, in its order (usb_service_uninstall.ipp; adopt_check the same): upgrade/'s,
// the library's OS 1.2.1 entry's, then the previous entry's, then the upgrade entry's (each as its manifest's SHA-256)
const char* const check_sources[4] = {source, "/yaffs2/xy-forever/firmware/opxy-121/os.ldr",
                                      "/yaffs2/xy-forever/firmware/previous/os.ldr",
                                      "/yaffs2/xy-forever/firmware/upgrade/os.ldr"};
const U32 check_count = 4, check_previous = 2, check_upgrade = 3;
const char* const check_ids[2] = {previous_id, upgrade_id}; // check_sources[2], [3]
const char* const check_manifests[2] = {"/yaffs2/xy-forever/firmware/previous/manifest.json",
                                        "/yaffs2/xy-forever/firmware/upgrade/manifest.json"};
// #417: upgrade/'s os.ldr's own version text ("1.2.5+0@<commit>"), for the upgrade entry's name
const char upgrade_version[] = "/yaffs2/upgrade/firmware/blackfin/bin/os.version";
const char root[] = "/yaffs2/xy-forever", tmp[] = "/yaffs2/xy-forever/tmp", firmware[] = "/yaffs2/xy-forever/firmware";
const char* const names[3] = {"os.ldr", "manifest.json", "files.sha256"};
const char content[] = "/yaffs2/content", state_old[] = "/yaffs2/xy-forever/content-state.json.old";
const char live_catalog[] = "/yaffs2/content/op1_factory.json";
// The list's bounds (docs/storage/packages.md: files.sha256's 4096 entries of at most 160 path bytes). An entry's own
// content: at most kept_max files beside op1_factory.json, manifest.json and os.ldr.
const U32 max_files = 4096, max_folders = 1024, max_rel = 160, pool_bytes = 0x40000u, text_bytes = 0x100000u;
const U32 kept_max = max_files - 3, max_image = 0x1000000u;
const U32 line_bytes = 64 + 2 + max_rel + 1;
// #183: each file read in halves of file_client's read-ahead buffer (as the pack import, #279): one left out while
// B hashes the other.
const U32 half_bytes = file_client::stream_max;
static_assert(2 * half_bytes <= file_client::stream_capacity, "two halves");
}
enum AdoptStep : U32 {
    ad_find = 0,
    ad_open,
    ad_hash,
    pv_drop, // #417: previous-os.ldr, stock 1.2.1 that the OS 1.2.1 entry holds, removed
    ad_window,
    ad_sweep,
    ad_rmdir,
    ad_mkdir,
    ad_copy_open,
    ad_copy,
    ad_copy_close,
    ad_back,
    ad_kept, // #407: a kept file's lines
    pv_file, // #407: the previous entry's own content, one file at a time: its folders made, opened (then ad_copy)
    ad_rename,
    cs_entry, // #183: the content set's steps
    cs_state,
    cs_root,
    cs_list,
    cs_open,
    cs_read,
    cs_catalog, // #334: the uninstall's check reads only op1_factory.json
    cs_keep,    // #507: only the saved official copies: the set's list, then the live catalog
    cs_compare,
    cs_window,
    cs_sweep,
    cs_write,
    cs_back,
    cs_rename,
    cs_extras, // #334: another tool's files removed (an uninstall), then the folders they leave empty
    cs_folders,
    ad_closing,
    ad_ended
};
// The content set's outputs (a.sub; cs_out) and its plan's other steps (AdoptSlot::plan).
// #407: the outputs a job writes (a.sub; cs_out), each through an upload's name, read back and renamed over its place,
// in its plan's order (AdoptSlot::plan); do_rename: the adoption's folder renamed in as the entry.
enum CsOutput : U32 {
    out_catalog = 0,  // the official op1_factory.json put back over the live one (#331: only when it was)
    out_list,         // firmware/ID/content.sha256 (the set's last file)
    out_saved_list,   // content-official/content.sha256, op1_factory.json (a.record, a.keep)
    out_saved_catalog,
    out_record,       // content-state.json: installed for the previous entry
    out_manifest,     // tmp/adopt-ID/manifest.json, files.sha256
    out_files,
    out_version,      // firmware/ID/firmware.version
    out_note,         // xy-forever/found.json
    do_rename
};
struct AdoptSlot {
    ContentIo io;
    int in, out;
    U32 id, step, at, error, code, started_ms, ended_ms, hash, crc, bytes, copy, sub, text_n, debris, total, half,
        ahead;
    U32 removed, restored; // #334: what the uninstall's check did (files removed; 1: op1_factory.json put back)
    // #407: the image the hash pass found (its copy is read back against it); its marks (the XY Forever path matched so
    // far, Open-XY's label: "OPEN " matched so far, then its text); the previous entry's next kept file; the content
    // set's OS 1.2.1 entry due (stock), the previous entry's: its record due (previous: adopt_previous) or the saved
    // official copies (adopt_found); the live catalog may be put back (live: the official state); whether the set
    // differs from official; the plan of outputs (CsOutput), the next one.
    U32 image_bytes, mark_xyf, mark_open, label_n, label_on, kept_at, stock, record, live, differ, plan_n, plan_at;
    // #507: XY Forever's saved official copies due from the stock set (the official state, the catalog its list's)
    U32 keep;
    U32 leg; // #407: what ad_copy copies: 0 os.ldr, 1 the previous entry's kept file kept_at
    U32 moved; // #407: the previous os.ldr is in tmp/adopt-previous/ already (a cut first start moved it)
    U32 from, differs; // #417: the copy checked (xa::stock_sources, xa::previous_sources); upgrade/'s was there and not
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
AdoptSlot& aslot() { return *reinterpret_cast<AdoptSlot*>(XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes); }
static_assert(sizeof(AdoptSlot) < 0x10000u, "below the save log's text");
// #183: the content set's listing and list, above the save log's text (as the pack import's work: one job at a time).
struct ContentSetWork {
    U32 files, folders, pool_n, text_n, folder_at, skip, file_at;
    U32 dir; // #410: the folder being listed, open (0: none)
    // #331: op1_factory.json as read (catalog_n over catalog_max: too large to keep), then the official bytes put back
    // (restored, restored_n; 0: none); catalog_ref: its path in the pool (~0u: none found).
    U32 catalog_n, restored_n, catalog_ref;
    // the files that are not official content (extras; #407 sorted, but for an uninstall's: each with its folder's
    // index), the next one hashed; per folder: its parent's index, its entries and how many of them were removed (all:
    // it goes too). record_n: #407 the content state record made (record).
    U32 extras, extra_at, record_n;
    uint8_t catalog[xyf::official::catalog_max], restored[xyf::official::catalog_max];
    U32 file_ref[xa::max_files]; // pool offsets of the files' paths (relative to content/), sorted bytewise
    U32 folder_ref[xa::max_folders]; // the folders still to list, in the order found ("" the root)
    U32 extra_ref[xa::max_files], extra_in[xa::max_files];
    U32 folder_up[xa::max_folders], folder_n[xa::max_folders], folder_gone[xa::max_folders];
    xyf_core::hash::Sha256 list; // over text, as it grows
    char pool[xa::pool_bytes];
    char text[xa::text_bytes]; // content.sha256 (#407: or the previous entry's files.sha256)
    char record[xa::text_bytes]; // #407: content-state.json, installed for the previous entry
    uint8_t page[file_client::piece_max];
};
constexpr U32 content_set_work = XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes + 0x20000u;
static_assert(content_set_work + sizeof(ContentSetWork) <= job_work_end - mods_metadata_bytes, "below the page's work");
#if !defined(XYF_MTP_SESSION)
static_assert(content_set_work + sizeof(ContentSetWork) <= file_client::stream_buffer, "the read-ahead buffer is free");
#endif
ContentSetWork& cwork() { return *reinterpret_cast<ContentSetWork*>(content_set_work); }
// 64 lowercase hex digits as 32 bytes (#417: the uninstall's previous entry; the simulator's digests below).
bool hex_digest(const char* t, uint8_t* out) {
    for (U32 i = 0; i != 64; ++i) {
        const char c = t[i];
        const U32 v = c >= '0' && c <= '9' ? U32(c - '0') : c >= 'a' && c <= 'f' ? U32(c - 'a' + 10) : 16u;
        if (v == 16) return false;
        out[i / 2] = uint8_t(i & 1 ? (out[i / 2] << 4) | v : v);
    }
    return true;
}
// The official set's digests: in the simulator, XYF_SIM_OFFICIAL_CONTENT="<list hex> <catalog hex>" (its tests'
// synthetic content) replaces them.
// The stock image the adoption takes (usb_service.hpp stock_os_bytes, stock_os_sha256): in the simulator,
// XYF_SIM_STOCK_OS="<sha256 hex> <bytes>" replaces it, so a test's synthetic stock, which its synthetic mod packages
// need, can be set up from the stock updater's place (#289).
const uint8_t* stock_sha() {
#if defined(XYF_SIM)
    static uint8_t sim[32];
    const char* e = getenv("XYF_SIM_STOCK_OS");
    if (e && hex_digest(e, sim) && e[64] == ' ') return sim;
#endif
    return usb_service::stock_os_sha256;
}
U32 stock_bytes() {
#if defined(XYF_SIM)
    const char* e = getenv("XYF_SIM_STOCK_OS");
    if (e && e[64] == ' ') {
        U32 n = 0;
        for (const char* p = e + 65; *p >= '0' && *p <= '9'; ++p) n = n * 10 + U32(*p - '0');
        return n;
    }
#endif
    return usb_service::stock_os_bytes;
}
// #407: the most files the previous entry keeps beside op1_factory.json: in the simulator, XYF_SIM_KEPT_MAX="<n>"
// (smaller) replaces it, so a test proves the bound without copying four thousand files.
U32 kept_max() {
#if defined(XYF_SIM)
    const char* e = getenv("XYF_SIM_KEPT_MAX");
    U32 n = 0;
    for (; e && *e >= '0' && *e <= '9'; ++e) n = n * 10 + U32(*e - '0');
    if (n && n < xa::kept_max) return n;
#endif
    return xa::kept_max;
}
const uint8_t* official_digest(bool catalog) {
#if defined(XYF_SIM)
    static uint8_t sim[64];
    const char* e = getenv("XYF_SIM_OFFICIAL_CONTENT");
    if (e && hex_digest(e, sim) && e[64] == ' ' && hex_digest(e + 65, sim + 32)) return catalog ? sim + 32 : sim;
#endif
    return catalog ? usb_service::official_catalog_sha256 : usb_service::official_list_sha256;
}
// #331: is rel (relative to content/) an official path? In the simulator, XYF_SIM_OFFICIAL_CONTENT's further fields
// " <list>=<count>,... <path hash>..." (the catalog's lists with their official counts, at most 8; then the first four
// bytes of each path's SHA-256, sorted) replace the lists and the table.
namespace xo = xyf::official;
#if defined(XYF_SIM)
const char* sim_official() {
    const char* e = getenv("XYF_SIM_OFFICIAL_CONTENT");
    return e && text_bytes(e) > 130 && e[129] == ' ' ? e + 130 : 0;
}
#endif
const uint32_t* official_paths(U32& n) {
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
bool official_path(const char* rel) {
    U32 n = 0;
    const uint32_t* table = official_paths(n);
    return xo::listed(rel, table, n);
}
// The official catalog's lists (n: how many). In the simulator, the field's lists replace the firmware's.
const xo::List* official_lists(U32& n) {
#if defined(XYF_SIM)
    static xo::List lists[8];
    static char keys[8][24];
    if (const char* p = sim_official()) {
        for (n = 0; n != 8 && *p && *p != ' '; ++n) {
            U32 k = 0;
            for (; *p && *p != '=' && k != sizeof keys[n] - 1; ++p) keys[n][k++] = *p;
            keys[n][k] = 0;
            lists[n].key = keys[n];
            lists[n].count = 0;
            for (++p; *p >= '0' && *p <= '9'; ++p) lists[n].count = lists[n].count * 10 + U32(*p - '0');
            if (*p == ',') ++p;
        }
        return lists;
    }
#endif
    n = xo::list_count;
    return xo::lists;
}
// #331: op1_factory.json (n bytes) with another tool's additions dropped, in place: its new length, 0 when it cannot be.
// xo::restore's one call site (#507: the content switch's ContentIo::put_back too): an inline function is a register
// call on Blackfin.
__attribute__((noinline)) U32 restore_catalog(uint8_t* t, U32 n) {
    if (n > xo::catalog_max) return 0;
    U32 count = 0;
    const xo::List* lists = official_lists(count);
    return xo::restore(t, n, lists, count);
}
// #331: w.catalog (catalog_n bytes, not the official file) put back in place: true when that is the official file
// (restored_n its length).
bool catalog_put_back(ContentSetWork& w) {
    w.restored_n = 0;
    if (w.catalog_n > xo::catalog_max) return false;
    for (U32 i = 0; i != w.catalog_n; ++i) w.restored[i] = w.catalog[i]; // #407: the bytes as found stay
    const U32 n = restore_catalog(w.restored, w.catalog_n);
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    if (!n || !h.update(w.restored, n) || !h.finish(d) || !sha_equal(d.bytes, official_digest(true))) return false;
    w.restored_n = n;
    return true;
}
// An official OS 1.2.1 entry of A's catalog (its version 1.2.1, or 1.2.1+build)? 0: no catalog.
const xyf::catalog::Item* official_121(const char* id, bool& found) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    found = false;
    for (U32 i = 0; c && i != c->count; ++i) {
        const xyf::catalog::Item& item = c->items[i];
        if (!same_text(item.id, id)) continue;
        found = true;
        const char* v = item.version;
        const bool version = v[0] == '1' && v[1] == '.' && v[2] == '2' && v[3] == '.' && v[4] == '1' &&
                             (!v[5] || v[5] == '+' || v[5] == ' ');
        return item.kind == xyf::store::kind_official && version ? &item : 0;
    }
    return 0;
}
// The content's listing from the start: the root ("") its first folder.
void cs_begin(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    w.files = w.folders = w.pool_n = w.text_n = w.folder_at = w.skip = w.file_at = w.dir = 0;
    w.catalog_n = w.restored_n = w.extras = w.extra_at = w.record_n = 0;
    w.catalog_ref = ~0u;
    w.pool[0] = 0; // the root: ""
    w.pool_n = 1;
    w.folder_up[0] = w.folder_n[0] = w.folder_gone[0] = 0;
    w.folder_ref[w.folders++] = 0;
    w.list.reset();
    a.bytes = a.total = a.differ = 0;
    a.step = cs_state;
}
// Library entry id in A's catalog: its index, ~0u when it is not there.
U32 catalog_index(const char* id) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    for (U32 i = 0; c && i != c->count; ++i)
        if (same_text(c->items[i].id, id)) return i;
    return ~0u;
}
U32 adopt_begin(const char* id, U32 mode) {
    namespace us = usb_service;
    stop_idle_gc();
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (mode == us::adopt_uninstall_tidy && us::content_unfinished()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    if (!xyf::store::valid_id(id) || mode > us::adopt_check) return P::s_bad_request;
    const U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    AdoptSlot& a = aslot();
    U32 n = 0;
    for (; id[n] && n + 1 != sizeof(a.target); ++n) a.target[n] = id[n];
    a.target[n] = 0;
    join(a.detail, "adopt ", a.target);
    join(a.folder, xa::tmp, "/adopt-", a.target);
    a.io.link = 0;
    a.in = a.out = -1;
    a.at = a.error = a.code = a.bytes = a.crc = a.sub = a.debris = a.half = a.ahead = a.removed = a.restored = 0;
    a.image_bytes = a.mark_xyf = a.mark_open = a.label_n = a.label_on = a.kept_at = a.stock = a.record = 0;
    a.live = a.differ = a.plan_n = a.plan_at = a.from = a.differs = a.keep = 0;
    a.version[0] = 0;
    a.copy = mode;
    a.total = 0;
    const bool content = mode == us::adopt_content || mode == us::adopt_found;
    a.step = mode == us::adopt_check                                                           ? ad_open :
             mode == us::adopt_copy || mode == us::adopt_previous || mode == us::adopt_upgrade ? ad_find :
             content                                                                           ? cs_entry :
                                                                                                 ad_closing;
    if (content) join(a.detail, "content ", a.target);
    if (mode == us::adopt_uninstall_tidy) {
        join(a.detail, "tidy ", a.target);
        cs_begin(a);
    }
    a.hash = xyf::state_write::id_hash(a.target);
    a.id = ++job_counter;
    a.started_ms = a.ended_ms = now();
    job_kind = 3;
    job_state = job_busy;
    job_usb = 0;
    return P::s_ok;
}
void adopt_fail(AdoptSlot& a, U32 error, U32 code) {
    if (a.ahead) { // the read left out: its answer first (bounded), then the file can close
        a.ahead = 0;
        if (file_client::left_poll(true).outcome) a.io.link = 1;
    }
    a.error = a.io.lost() ? U32(xc::e_link) : error;
    a.code = a.io.lost() ? U32(P::s_link) : code;
    if (a.in >= 0) a.io.close(a.in);
    if (a.out >= 0) a.io.close(a.out);
    a.in = a.out = -1;
    a.step = ad_closing;
    settle_begin(); // only when a write was due
}
void hex_text(char* out, const uint8_t* d) { // 64 lowercase hex digits and a NUL
    static const char hex[] = "0123456789abcdef";
    for (U32 i = 0; i != 32; ++i) {
        out[2 * i] = hex[d[i] >> 4];
        out[2 * i + 1] = hex[d[i] & 15u];
    }
    out[64] = 0;
}
// #417: an entry's image SHA-256 from its manifest (path)'s "sha256":"<64 hex>" (a native record: the key once, its
// value 64 hex); false when it cannot be read.
bool record_sha(const char* path, uint8_t* out) {
    uint32_t got = 0;
    if (file_client::read_file(path, 0, true, files, 4096, got, mounted) != P::s_ok) return false;
    static const char key[] = "\"sha256\":\"";
    for (U32 i = 0; i + sizeof(key) - 1 + 64 <= got; ++i) {
        U32 k = 0;
        while (key[k] && files[i + k] == uint8_t(key[k])) ++k;
        if (key[k]) continue;
        char hex[65];
        for (U32 j = 0; j != 64; ++j) hex[j] = char(files[i + k + j]);
        hex[64] = 0;
        return hex_digest(hex, out);
    }
    return false;
}
// #417: the uninstall check (adopt_check) ended at once (the uninstall starts, or the page closed): nothing was written.
void check_stop() {
    AdoptSlot& a = aslot();
    if (job_state != job_busy || job_kind != 3 || a.copy != usb_service::adopt_check) return;
    if (a.in >= 0) a.io.close(a.in);
    a.in = -1;
    a.error = U32(xyf::content::e_cancelled);
    a.code = P::s_cancelled;
    a.step = ad_ended;
    a.ended_ms = now();
    job_state = job_ended;
}
// #417: the upgrade entry's version from upgrade/'s os.version ("1.2.5+0@<commit>": "1.2.5"), none when it is missing or
// not a dotted version; false after a failure (the job ended).
bool upgrade_name(AdoptSlot& a) {
    uint32_t got = 0;
    const U32 code = file_client::read_file(xa::upgrade_version, 0, true, a.piece, 64, got, mounted);
    a.version[0] = 0;
    if (code == P::s_not_found) return true;
    if (code != P::s_ok) {
        adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_read, code);
        return false;
    }
    U32 n = 0;
    while (n != got && n + 1 < sizeof(a.version) && ((a.piece[n] >= '0' && a.piece[n] <= '9') || a.piece[n] == '.'))
        a.version[n] = char(a.piece[n]), ++n;
    const bool end = n == got || a.piece[n] == '+' || a.piece[n] == '@' || a.piece[n] == '\n' || a.piece[n] == '\r';
    a.version[end && n && a.version[0] != '.' ? n : 0] = 0;
    return true;
}
// The entry's manifest.json (xyf_entry package metadata) into a.text: bytes. #407: the previous entry's carries
// "content":"found" (its own content), its name "Open-XY" with the label's version, else "Previous OS".
U32 adopt_manifest(AdoptSlot& a) {
    static const char hex[] = "0123456789abcdef";
    xg::Out o = {a.text, a.text + sizeof(a.text) - 1, true};
    char h[65], c[9], b[12];
    hex_text(h, a.image);
    for (U32 i = 0; i != 8; ++i) c[i] = hex[(a.crc >> (28 - 4 * i)) & 15u];
    c[8] = 0;
    decimal_text(b, a.image_bytes);
    // #417: upgrade/'s os.ldr (the upgrade entry, or the previous one taken from upgrade/) is named from os.version
    const bool previous = a.copy == usb_service::adopt_previous;
    const bool upgrade = a.copy == usb_service::adopt_upgrade || (previous && a.from == xa::previous_upgrade);
    const bool open_xy = previous && !upgrade && a.version[0], named = upgrade && a.version[0];
    xg::put(o, "{\"schema\":\"xy-forever.package\",\"schema_version\":1,\"type\":\"firmware\",\"name\":\"");
    xg::put(o, upgrade   ? (named ? "OP-XY" : "Official firmware") :
               !previous ? "OP-XY" :
               open_xy   ? "Open-XY" :
                           "Previous OS");
    if ((!previous && !upgrade) || open_xy || named) {
        xg::put(o, "\",\"version\":\"");
        xg::put(o, previous || upgrade ? a.version : "1.2.1");
    }
    // #417: upgrade/'s is custom: its bytes are not checked against an official release
    xg::put(o, upgrade   ? "\",\"kind\":\"custom" :
               !previous ? "\",\"kind\":\"official" :
               open_xy   ? "\",\"kind\":\"open-xy" :
                           "\",\"kind\":\"custom");
    xg::put(o, "\",\"bytes\":");
    xg::put(o, b);
    xg::put(o, ",\"crc32\":\"");
    xg::put(o, c);
    xg::put(o, "\",\"sha256\":\"");
    xg::put(o, h);
    xg::put(o, previous ? "\",\"content\":\"found\"}\n" : "\"}\n");
    return a.text_n = o.ok ? U32(o.at - a.text) : 0u;
}
// files.sha256's last lines (manifest.json, os.ldr) after the content/ lines already in w.text: false when too long.
bool adopt_list_tail(AdoptSlot& a, ContentSetWork& w) {
    xyf_core::hash::Sha256 s;
    xyf_core::hash::Digest d;
    const U32 n = adopt_manifest(a);
    if (!n || !s.update(reinterpret_cast<const uint8_t*>(a.text), n) || !s.finish(d)) return false;
    if (w.text_n + 2 * (64 + 2 + 14) > xa::text_bytes) return false;
    char* out = w.text + w.text_n;
    hex_text(out, d.bytes);
    join(out + 64, "  manifest.json\n", "");
    out += 64 + 16;
    hex_text(out, a.image);
    join(out + 64, "  os.ldr\n", "");
    w.text_n += 64 + 16 + 64 + 9;
    return true;
}
// #407: one byte more of a text that may hold mark (mark[0..s) matched so far): how much of it is matched now. Exact for
// marks whose only repeated starts are their first byte, or their first two after that byte (as both marks below).
U32 mark_step(const char* mark, U32 s, char c) {
    if (!mark[s]) return s;
    if (mark[s] == c) return s + 1;
    if (s && mark[s - 1] == mark[0] && mark[1] == c) return 2;
    return mark[0] == c ? 1u : 0u;
}
// #407: the previous os.ldr's pieces, for its marks: an XY Forever image holds "/yaffs2/xy-forever/"; an Open-XY build
// its boot label, "OPEN <version>-1.2.1" and a NUL (Open-XY tooling/startup_label.py). The first label's version kept.
void adopt_scan(AdoptSlot& a, const uint8_t* p, U32 n) {
    for (U32 i = 0; i != n; ++i) {
        const char c = char(p[i]);
        a.mark_xyf = mark_step("/yaffs2/xy-forever/", a.mark_xyf, c);
        if (!a.label_on) {
            a.mark_open = mark_step("OPEN ", a.mark_open, c);
            if (a.mark_open == 5) a.label_on = 1, a.label_n = a.mark_open = 0;
        } else if (((c >= '0' && c <= '9') || c == '.' || c == '-') && a.label_n + 1 < sizeof(a.label)) {
            a.label[a.label_n++] = c;
        } else {
            a.label_on = 0;
            U32 k = 0; // "<version>-<the stock OS it extends>": the version, a dotted one
            while (k != a.label_n && a.label[k] != '-') ++k;
            if (c || a.version[0] || !k || k == a.label_n || k >= sizeof(a.version) || a.label[0] == '.') continue;
            for (U32 j = 0; j != k; ++j) a.version[j] = a.label[j];
            a.version[k] = 0;
        }
    }
}
// #183 helpers. Bytewise order of two NUL-ended paths (as LC_ALL=C sort).
int path_order(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const uint8_t x = uint8_t(*a), y = uint8_t(*b);
        if (x != y || !x) return int(x) - int(y);
    }
}
// rel's bytes into the pool: its offset, ~0u when it does not fit.
U32 pool_put(ContentSetWork& w, const char* folder, const char* name, U32 n) {
    const U32 at = w.pool_n, f = text_bytes(folder);
    if (f + 1 + n + 1 > xa::max_rel + 1 || at + f + 1 + n + 1 > xa::pool_bytes) return ~0u;
    char* out = w.pool + at;
    for (U32 i = 0; i != f; ++i) *out++ = folder[i];
    if (f) *out++ = '/';
    for (U32 i = 0; i != n; ++i) *out++ = name[i];
    *out++ = 0;
    w.pool_n = U32(out - w.pool);
    return at;
}
// A path into refs (count of them), kept sorted (a binary search, then one move). Full (cap): #407 the bytewise first
// ones stay (false: this one is not among them).
bool sorted_insert(ContentSetWork& w, U32* refs, U32& count, U32 cap, U32 at) {
    if (count == cap && path_order(w.pool + refs[count - 1], w.pool + at) < 0) return false;
    if (count == cap) --count;
    U32 lo = 0, hi = count;
    while (lo < hi) {
        const U32 mid = (lo + hi) >> 1;
        if (path_order(w.pool + refs[mid], w.pool + at) < 0) lo = mid + 1;
        else hi = mid;
    }
    for (U32 i = count; i != lo; --i) refs[i] = refs[i - 1];
    refs[lo] = at;
    ++count;
    return true;
}
bool same_folded(const char* a, U32 n, const char* b) { // ASCII case folded
    for (U32 i = 0; i != n; ++i) {
        const char x = a[i] >= 'A' && a[i] <= 'Z' ? char(a[i] + 32) : a[i];
        if (!b[i] || x != b[i]) return false;
    }
    return !b[n];
}
// "/yaffs2/content" or "/yaffs2/content/<rel>" into out.
bool content_path(char* out, const char* rel) {
    return rel[0] ? join(out, xa::content, "/", rel) : join(out, xa::content, "");
}
// #407: may rel (not official content) be an entry's own content? A path files.sha256 holds as content/<rel>, at most two
// folders deep (6 below /yaffs2 in firmware/ID/content/), that the content switch may install (xyf::content::allowed). Anything else stays where it is, outside every entry's content.
bool keepable(const char* rel) {
    U32 n = 0, folders = 0;
    for (; rel[n]; ++n) folders += rel[n] == '/';
    if (n + 8 > xa::max_rel || folders > 2) return false;
    char path[file_engine::max_path];
    return content_path(path, rel) && xyf::content::allowed(xyf::content::Use::install, path, false);
}
// One page of folder folder_ref[folder_at]: its files and folders taken, the next page or folder next. #407: but for an
// uninstall's check, what does not fit (a long path, past a bound) is left out, as a link is: it stays where it is.
// #410: the folder stays open from its first page to its last (file_client::list_more), so each entry is read once.
void list_fail(AdoptSlot& a, ContentSetWork& w, U32 error, U32 code) { // the open folder closed first
    if (w.dir) file_client::closedir(w.dir);
    w.dir = 0;
    adopt_fail(a, error, code);
}
void content_list_page(AdoptSlot& a, ContentSetWork& w) {
    const bool tidy = a.copy == usb_service::adopt_uninstall_tidy;
    const char* rel = w.pool + w.folder_ref[w.folder_at];
    if (!content_path(a.path, rel)) return adopt_fail(a, xc::e_size, P::s_refused);
    if (!w.dir) {
        const U32 ready = file_client::mount_ready(mounted);
        if (ready != P::s_ok) return adopt_fail(a, ready == P::s_link ? xc::e_link : xc::e_list, ready);
        if (file_engine::decide_engine(file_engine::op_list, a.path) != file_engine::allow)
            return adopt_fail(a, xc::e_list, P::s_refused);
        const file_client::Reply d = file_client::opendir(a.path); // op 0x2e
        if (d.outcome) {
            a.io.fail(d);
            return adopt_fail(a, xc::e_link, file_client::status(d.outcome));
        }
        if (!d.value || d.value == -1) // as LIST's
            return adopt_fail(a, xc::e_list, d.error == file_client::emfile ? P::s_storage : P::s_not_found);
        w.dir = U32(d.value);
    }
    uint32_t count = 0, more = 0, bytes = 0;
    const U32 code = file_client::list_more(w.dir, a.path, w.page, sizeof(w.page), count, more, bytes, mounted);
    if (code != P::s_ok) {
        if (code != P::s_link) file_client::closedir(w.dir);
        w.dir = 0;
        return adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_list, code);
    }
    for (U32 at = 0, k = 0; k != count && at + 6 <= bytes; ++k) {
        const uint8_t kind = w.page[at];
        const U32 size = P::get32(w.page + at + 1), n = w.page[at + 5];
        const char* name = reinterpret_cast<const char*>(w.page + at + 6);
        at += 6 + n;
        if (!n || (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.')) continue;
        if (!rel[0] && (same_folded(name, n, "dlc") || same_folded(name, n, "user"))) continue; // packs, the owner's
        ++w.folder_n[w.folder_at];
        const U32 ref = pool_put(w, rel, name, n);
        if (ref == ~0u) {
            if (tidy) return list_fail(a, w, xc::e_size, P::s_refused);
            continue;
        }
        if (kind == 1) {
            if (w.folders == xa::max_folders) {
                if (tidy) return list_fail(a, w, xc::e_size, P::s_refused);
                w.pool_n = ref;
                continue;
            }
            w.folder_up[w.folders] = w.folder_at;
            w.folder_n[w.folders] = w.folder_gone[w.folders] = 0;
            w.folder_ref[w.folders++] = ref;
            continue;
        }
        if (!official_path(w.pool + ref)) { // #331: another tool's file, left out of the set
            if (kind == 0 && tidy) { // #334: removed before an uninstall (a link or a device stays)
                if (w.extras == xa::max_files) return list_fail(a, w, xc::e_size, P::s_refused);
                w.extra_in[w.extras] = w.folder_at;
                w.extra_ref[w.extras++] = ref;
            } else if (!(kind == 0 && a.copy == usb_service::adopt_previous && keepable(w.pool + ref) &&
                         sorted_insert(w, w.extra_ref, w.extras, kept_max(), ref)))
                w.pool_n = ref; // #407: kept by the previous entry, else left where it is
            continue;
        }
        if (kind > 1) { // #407: a link or a device at an official path: left out (missing from the set)
            w.pool_n = ref;
            continue;
        }
        if (!sorted_insert(w, w.file_ref, w.files, xa::max_files, ref))
            return list_fail(a, w, xc::e_size, P::s_refused);
        if (same_text(w.pool + ref, xyf::content::catalog)) w.catalog_ref = ref;
        if (!tidy) a.total += size; // the uninstall's check reads only the catalog
    }
    if (more) return;
    const file_client::Reply c = file_client::closedir(w.dir); // op 0x30
    w.dir = 0;
    if (c.outcome) {
        a.io.fail(c);
        return adopt_fail(a, xc::e_link, file_client::status(c.outcome));
    }
    ++w.folder_at;
}
// The next half of file a.in asked into half a.half, left out (read_start); false: not sent (a.io.link: the link).
bool content_ask(AdoptSlot& a) {
    const file_client::Reply r = file_client::read_start(a.in, a.half * xa::half_bytes, xa::half_bytes);
    if (r.outcome) {
        a.io.fail(r);
        return false;
    }
    a.ahead = 1;
    return true;
}
// One line of the list ("<hex>  <prefix><path>\n") for rel, whose SHA-256 is d, appended to text (n bytes).
bool content_line(char* text, U32& n, const char* prefix, const char* rel, const uint8_t* d) {
    const U32 p = text_bytes(prefix), r = text_bytes(rel);
    if (n + 64 + 2 + p + r + 1 > xa::text_bytes) return false;
    char* out = text + n;
    hex_text(out, d);
    out += 64;
    *out++ = ' ';
    *out++ = ' ';
    for (U32 i = 0; i != p; ++i) *out++ = prefix[i];
    for (U32 i = 0; i != r; ++i) *out++ = rel[i];
    *out++ = '\n';
    n = U32(out - text);
    return true;
}
// #407: text onto the record (content-state.json, its exact layout: xyf_content.hpp); false when it does not fit.
bool record_put(ContentSetWork& w, const char* s) {
    for (; *s; ++s) {
        if (w.record_n == xa::text_bytes) return false;
        w.record[w.record_n++] = *s;
    }
    return true;
}
// Output a.sub's bytes (CsOutput).
struct CsOut {
    const uint8_t* data;
    U32 n;
};
CsOut cs_out(const AdoptSlot& a) {
    ContentSetWork& w = cwork();
    const bool catalog = a.sub == out_catalog || a.sub == out_saved_catalog;
    const bool text = a.sub == out_manifest || a.sub == out_note;
    CsOut o;
    o.data = catalog && w.restored_n ? w.restored :
             catalog                 ? w.catalog :
             a.sub == out_record     ? reinterpret_cast<const uint8_t*>(w.record) :
             text                    ? reinterpret_cast<const uint8_t*>(a.text) :
             a.sub == out_version    ? reinterpret_cast<const uint8_t*>(usb_service::official_version) :
                                       reinterpret_cast<const uint8_t*>(w.text);
    o.n = catalog              ? (w.restored_n ? w.restored_n : w.catalog_n) :
          a.sub == out_record  ? w.record_n :
          text                 ? a.text_n :
          a.sub == out_version ? U32(sizeof(usb_service::official_version) - 1) :
                                 w.text_n;
    return o;
}
// Output a.sub's place into a.path, with the path rule's use for it (blob: none of the content's).
void cs_place(AdoptSlot& a, xyf::content::Use& use) {
    namespace c = xyf::content;
    use = a.sub == out_catalog ? c::Use::catalog : a.sub == out_record ? c::Use::record : c::Use::saved;
    if (a.sub == out_catalog) join(a.path, xa::live_catalog, "");
    else if (a.sub == out_saved_list) join(a.path, c::saved_list, "");
    else if (a.sub == out_saved_catalog) join(a.path, c::saved_catalog, "");
    else if (a.sub == out_record) join(a.path, c::record_path, "");
    else if (a.sub == out_note) join(a.path, c::found_note, ""), use = c::Use::blob;
    else if (a.sub == out_manifest || a.sub == out_files) {
        join(a.path, a.folder, a.sub == out_manifest ? "/manifest.json" : "/files.sha256");
        use = c::Use::blob;
    } else {
        join(a.path, xa::firmware, "/", a.target);
        join(a.path, a.path, a.sub == out_list ? "/content.sha256" : "/firmware.version");
        use = c::Use::blob;
    }
}
// The plan's next step, the job's end after the last.
void cs_next(AdoptSlot& a) {
    if (a.plan_at == a.plan_n) {
        a.step = ad_closing;
        settle_begin(); // op 9: A rescans, B fetches the catalog
        return;
    }
    a.sub = a.plan[a.plan_at++];
    a.step = a.sub == do_rename ? ad_rename : cs_sweep;
}
// The expected SHA-256 of output o (what its read back must hash to).
bool cs_digest(const CsOut& o, xyf_core::hash::Digest& d) {
    xyf_core::hash::Sha256 s;
    return s.update(o.data, o.n) && s.finish(d);
}
// A's write window, tmp/ made: false after a failure (the job ended).
bool adopt_window(AdoptSlot& a) {
    U32 code = enter_writes();
    if (code == P::s_ok) code = file_client::mount_ready(mounted);
    if (code != P::s_ok) {
        adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_write, code);
        return false;
    }
    storage_used = 1;
    writes_due = 1;
    writes_ms = now();
    return true;
}
// #407: the previous entry's kept file a.kept_at: content/<rel> (src) or tmp/adopt-ID/content/<rel>.
bool kept_path(AdoptSlot& a, bool copy) {
    const char* rel = cwork().pool + cwork().extra_ref[a.kept_at];
    return copy ? join(a.path, a.folder, "/content/", rel) : content_path(a.path, rel);
}
// One piece of a.in into a.piece: its length, or ~0u after a failure (the job ended; error: a bad answer's).
U32 adopt_read(AdoptSlot& a, U32 error) {
    const file_client::Reply r = file_client::read(a.in, a.piece, file_client::piece_max);
    if (r.outcome) {
        a.io.fail(r);
        adopt_fail(a, xc::e_link, P::s_link);
        return ~0u;
    }
    if (r.value < 0 || U32(r.value) > file_client::piece_max) {
        adopt_fail(a, error, P::s_storage);
        return ~0u;
    }
    return U32(r.value);
}
// #419: upgrade/'s os.ldr hashed as stock 1.2.1 in this boot (by the OS 1.2.1 entry's adoption or the uninstall's check).
// Nothing writes in upgrade/ while XY Forever runs (SAFETY.md: the engine refuses it on both processors, MTP too), so the
// upgrade entry's adoption takes that answer instead of hashing the same bytes again.
U32 upgrade_stock __attribute__((section(".data"))) = 0;
// #417: the entry's next copy to check (ad_open), after one missing or not what the entry takes. None left: it fails as
// before: the OS 1.2.1 entry as upgrade/'s copy did (missing: "No OS 1.2.1 in upgrade/.", else not OS 1.2.1), the
// previous entry missing, or not another OS.
void adopt_next(AdoptSlot& a, bool differs) {
    if (a.in >= 0) {
        const int fd = a.in;
        a.in = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    }
    const bool previous = a.copy == usb_service::adopt_previous, upgrade = a.copy == usb_service::adopt_upgrade;
    const bool check = a.copy == usb_service::adopt_check;
    if (a.from == 0 || previous || check) a.differs |= differs;
    if (++a.from != (previous ? xa::previous_count : upgrade ? 1u : check ? xa::check_count : xa::stock_count)) {
        a.step = ad_open;
        return;
    }
    if (previous || upgrade)
        return adopt_fail(a, a.differs ? xc::e_info : xc::e_open, a.differs ? P::s_refused : P::s_not_found);
    adopt_fail(a, a.differs ? xc::e_sha256 : xc::e_open, a.differs ? P::s_sha : P::s_not_found);
}
// The entry's os.ldr in place (copied and read back, or #407 the previous OS moved in): its kept files next.
void adopt_image_in(AdoptSlot& a, bool previous) {
    ContentSetWork& w = cwork();
    a.kept_at = 0;
    w.text_n = w.record_n = 0;
    if (!previous) w.extras = 0; // the stock entry keeps no content
    if (previous) { // #407: files.sha256's content/ lines and the record, as the files are kept
        record_put(w, xyf::content::head_text);
        record_put(w, "installed\",\"entry\":\"");
        record_put(w, xa::previous_id);
        record_put(w, xyf::content::files_text);
        w.extra_at = w.record_n; // the record's head
    }
    a.step = pv_file;
}
void adopt_step(AdoptSlot& a) {
    namespace us = usb_service;
    const bool previous = a.copy == us::adopt_previous, upgrade = a.copy == us::adopt_upgrade;
    const bool check = a.copy == us::adopt_check, other = check && a.from >= xa::check_previous;
    const bool from_upgrade = previous && a.from == xa::previous_upgrade; // #417: upgrade/'s, as the previous OS
    switch (a.step) {
    case ad_find: { // firmware/ID there already: not replaced
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        if (!c) return adopt_fail(a, xc::e_list, P::s_storage); // A's library unread: nothing adopted
        join(a.path, xa::firmware, "/", a.target);
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(a.path, record);
        if (r.outcome) {
            a.io.fail(r);
            return adopt_fail(a, xc::e_link, P::s_link);
        }
        if (r.value == 0) // in A's catalog: an entry unusable (incomplete); else A's scan failed
            return catalog_index(a.target) != ~0u ? adopt_fail(a, xc::e_rename, P::s_state) :
                                                    adopt_fail(a, xc::e_list, P::s_storage);
        a.step = ad_open;
        return;
    }
    case ad_open:
        if (other && (catalog_index(xa::check_ids[a.from - xa::check_previous]) == ~0u ||
                      !record_sha(xa::check_manifests[a.from - xa::check_previous], a.got)))
            return adopt_next(a, false); // #417: no such entry (or no record of its image)
        if (from_upgrade && catalog_index(xa::stock_id) != ~0u) return adopt_next(a, false); // OS 1.2.1 boots
        if (upgrade && upgrade_stock) return adopt_next(a, true); // #419: hashed already: stock 1.2.1, no entry
        a.in = a.io.open(check    ? xa::check_sources[a.from] :
                         previous ? xa::previous_sources[a.from] :
                                    xa::stock_sources[a.from],
                         false);
        join(a.path, a.folder, "/os.ldr");
        a.moved = previous && a.from == xa::previous_moved;
        if (a.in == -2) return adopt_next(a, false);
        if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
        a.sha.reset();
        a.bytes = a.crc = a.mark_xyf = a.mark_open = a.label_n = a.label_on = 0; // #417: each copy's own marks
        a.version[0] = 0;
        a.step = ad_hash;
        return;
    case ad_hash: { // one piece hashed (#407: the previous os.ldr's marks found)
        const U32 n = adopt_read(a, xc::e_read);
        if (n == ~0u) return;
        a.sha.update(a.piece, n);
        a.crc = xyf::crc::update(a.crc, a.piece, n);
        if (previous || upgrade) adopt_scan(a, a.piece, n);
        a.bytes += n;
        if (a.bytes > (other ? image_capacity : previous || upgrade ? xa::max_image : stock_bytes()))
            return previous || upgrade || other ? adopt_fail(a, xc::e_size, P::s_refused) : adopt_next(a, true);
        if (n) return;
        const int fd = a.in;
        a.in = -1;
        xyf_core::hash::Digest d;
        if (a.io.close(fd) < 0 || !a.sha.finish(d)) return adopt_fail(a, xc::e_read, P::s_storage);
        const bool stock = a.bytes == stock_bytes() && sha_equal(d.bytes, stock_sha());
        for (U32 i = 0; i != 32; ++i) a.image[i] = d.bytes[i];
        if (stock && !previous && a.from == 0) upgrade_stock = 1; // #419: xa::source (stock, check, upgrade jobs)
        a.image_bytes = a.bytes;
        const bool xyf = a.mark_xyf == sizeof("/yaffs2/xy-forever/") - 1;
        if (check) { // #417: the first that checks is the one the uninstall restores (a.from); nothing written
            if (!(other ? sha_equal(d.bytes, a.got) : stock)) return adopt_next(a, true);
            a.step = ad_closing;
            return;
        }
        if (upgrade) { // #417: another OS than stock 1.2.1 (its name from os.version), copied as the stock entry is
            uint8_t kept[32]; // the previous entry holds this image already (taken from upgrade/): no second copy
            const bool held = catalog_index(xa::previous_id) != ~0u && record_sha(xa::check_manifests[0], kept) &&
                              sha_equal(d.bytes, kept);
            if (stock || xyf || held) return adopt_next(a, true);
            if (!upgrade_name(a)) return;
            a.step = ad_window;
            return;
        }
        if (!previous) {
            if (!stock) return adopt_next(a, true);
            a.step = ad_window;
            return;
        }
        bool found = false; // #417: a stock previous-os.ldr the OS 1.2.1 entry holds is removed: we made it
        if (stock && a.from == 0 && official_121(xa::stock_id, found)) return void(a.step = pv_drop);
        // #407: the stock image or an XY Forever one is no previous OS (no entry); else its content listed
        if (stock || xyf) return adopt_next(a, true);
        if (from_upgrade && !upgrade_name(a)) return;
        cs_begin(a);
        return;
    }
    case pv_drop: { // #417: in A's write window (a cut leaves it for the next start's adoption)
        if (!adopt_window(a)) return;
        const file_client::Reply r = file_client::unlink(xa::previous_source);
        if (r.outcome) {
            a.io.fail(r);
            return adopt_fail(a, xc::e_link, P::s_link);
        }
        if (r.value < 0 && r.error != file_client::enoent) return adopt_fail(a, xc::e_write, P::s_storage);
        return adopt_next(a, true);
    }
    case ad_copy: { // one piece copied (#419: a kept file's hashed too: its line)
        const U32 n = adopt_read(a, xc::e_read);
        if (n == ~0u) return;
        if (n) {
            const file_client::Reply w = a.out < 0 ? file_client::Reply() : file_client::write(a.out, a.piece, n);
            if (w.outcome) {
                a.io.fail(w);
                return adopt_fail(a, xc::e_link, P::s_link);
            }
            if (a.out >= 0 && w.value != int(n)) return adopt_fail(a, xc::e_write, P::s_storage);
            if (a.leg) a.sha.update(a.piece, n);
            a.bytes += n;
            if (!a.leg && a.bytes > a.image_bytes) return adopt_fail(a, xc::e_verify, P::s_sha);
            return;
        }
        const int fd = a.in;
        a.in = -1;
        xyf_core::hash::Digest d;
        if (a.io.close(fd) < 0 || (a.leg && !a.sha.finish(d))) return adopt_fail(a, xc::e_read, P::s_storage);
        // #419: os.ldr is not hashed again here: its read-back (ad_back) must give the image hashed before, which
        // covers a source changed since as well as a write that landed wrong
        for (U32 i = 0; i != 32; ++i) a.got[i] = a.leg ? d.bytes[i] : a.image[i];
        if (!a.leg && a.bytes != a.image_bytes) return adopt_fail(a, xc::e_verify, P::s_sha);
        a.step = a.out < 0 ? ad_kept : ad_copy_close; // #407: a kept file only hashed: its lines
        return;
    }
    case ad_back: { // read back: the bytes copied
        const U32 n = adopt_read(a, xc::e_verify);
        if (n == ~0u) return;
        if (n) {
            a.sha.update(a.piece, n);
            a.at += n;
            if (a.at > a.bytes) return adopt_fail(a, xc::e_verify, P::s_storage);
            return;
        }
        const int fd = a.in;
        a.in = -1;
        xyf_core::hash::Digest d;
        if (a.io.close(fd) < 0 || a.at != a.bytes || !a.sha.finish(d) || !sha_equal(d.bytes, a.got))
            return adopt_fail(a, xc::e_verify, P::s_storage);
        if (a.leg) {
            a.step = ad_kept;
            return;
        }
        return adopt_image_in(a, previous);
    }
    case ad_kept: { // #407: the kept file's line in files.sha256 and, but for the catalog, in the record
        ContentSetWork& w = cwork();
        const char* rel = w.pool + w.extra_ref[a.kept_at];
        char hex[65];
        hex_text(hex, a.got);
        if (!content_line(w.text, w.text_n, "content/", rel, a.got) ||
            (!same_text(rel, xyf::content::catalog) &&
             !(record_put(w, w.record_n == w.extra_at ? "[\"" : ",\n[\"") && record_put(w, rel) &&
               record_put(w, "\",\"") && record_put(w, hex) && record_put(w, "\"]"))))
            return adopt_fail(a, xc::e_size, P::s_refused);
        ++a.kept_at;
        a.step = pv_file;
        return;
    }
    case ad_window: // the image: now A's write window
        if (!adopt_window(a)) return;
        a.debris = 1;
        a.step = previous ? ad_mkdir : ad_sweep; // #407: a cut previous entry's files are written over
        a.sub = 0;
        return;
    case ad_sweep: // a cut adoption's leftovers
        join(a.path, a.folder, "/", xa::names[a.sub]);
        if (a.io.unlink(a.path) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        if (++a.sub == 3) a.step = ad_rmdir;
        return;
    case ad_rmdir:
        if (a.io.rmdir(a.folder) != 0) return adopt_fail(a, xc::e_write, P::s_storage);
        a.step = ad_mkdir;
        a.sub = 0;
        return;
    case ad_mkdir: { // xy-forever/, tmp/, firmware/, tmp/adopt-ID/ (#407: and its content/)
        join(a.path, a.folder, "/content");
        const char* folders[5] = {xa::root, xa::tmp, xa::firmware, a.folder, a.path};
        uint32_t error = 0;
        const U32 code = file_client::change(0x26u, folders[a.sub], error, mounted);
        if (code != P::s_ok && error != file_client::eexist)
            return adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_write, code);
        if (++a.sub == (previous ? 5u : 4u)) a.step = ad_copy_open;
        return;
    }
    case ad_copy_open:
        join(a.path, a.folder, "/os.ldr");
        if (!a.moved && a.io.unlink(a.path) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        if (previous && !from_upgrade) { // #407: moved in, not copied (no second copy, no room for one)
            if (!a.moved && a.io.rename(xa::previous_sources[a.from], a.path) < 0)
                return adopt_fail(a, a.io.lost() ? xc::e_link : xc::e_rename, P::s_storage);
            // #419: not read back: a rename moves no bytes, and these were hashed (ad_hash) where they are
            a.leg = 0;
            return adopt_image_in(a, true);
        }
        a.in = a.io.open(from_upgrade ? xa::source : xa::stock_sources[a.from], false); // #417: the copy found
        a.out = a.in >= 0 ? a.io.open(a.path, true) : -1;
        if (a.in < 0 || a.out < 0) return adopt_fail(a, a.in < 0 ? xc::e_read : xc::e_write, P::s_storage);
        a.sha.reset();
        a.bytes = a.leg = 0;
        a.step = ad_copy;
        return;
    case ad_copy_close: {
        const int fd = a.out;
        a.out = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        if (a.leg) kept_path(a, true);
        else join(a.path, a.folder, "/os.ldr");
        a.in = a.io.open(a.path, false);
        if (a.in < 0) return adopt_fail(a, xc::e_verify, P::s_storage);
        a.sha.reset();
        a.at = 0;
        a.step = ad_back;
        return;
    }
    case pv_file: { // #407: the next kept file: its folders made, opened (one gone since the listing is left out)
        ContentSetWork& w = cwork();
        if (a.kept_at == w.extras) { // the files copied: manifest.json, files.sha256, the folder renamed in
            if (!adopt_list_tail(a, w)) return adopt_fail(a, xc::e_size, P::s_refused);
            a.plan_n = a.plan_at = 0;
            a.plan[a.plan_n++] = out_manifest;
            a.plan[a.plan_n++] = out_files;
            a.plan[a.plan_n++] = do_rename;
            if (previous && a.record) { // #407: the content as found is the previous entry's, installed
                if (!record_put(w, w.record_n == w.extra_at ? "]}\n" : "\n]}\n"))
                    return adopt_fail(a, xc::e_size, P::s_refused);
                a.plan[a.plan_n++] = out_record;
            }
            return cs_next(a);
        }
        if (!kept_path(a, true)) return adopt_fail(a, xc::e_size, P::s_refused);
        const U32 base = text_bytes(a.folder) + 9; // past ".../content/"
        for (U32 i = base; a.path[i]; ++i) {
            if (a.path[i] != '/') continue;
            a.path[i] = 0;
            const int made = a.io.mkdir(a.path);
            a.path[i] = '/';
            if (made < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        }
        const bool copy = same_text(cwork().pool + cwork().extra_ref[a.kept_at], xyf::content::catalog);
        if (copy && a.io.unlink(a.path) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        kept_path(a, false);
        a.in = a.record || copy ? a.io.open(a.path, false) : -2; // not installed for it: none of them is its own
        if (a.in == -2) { // gone: not kept
            ++a.kept_at;
            return;
        }
        kept_path(a, true);
        a.out = a.in >= 0 && copy ? a.io.open(a.path, true) : -1;
        if (a.in < 0 || (copy && a.out < 0)) return adopt_fail(a, a.in < 0 ? xc::e_read : xc::e_write, P::s_storage);
        a.sha.reset();
        a.bytes = 0;
        a.leg = 1;
        a.step = ad_copy;
        return;
    }
    case ad_rename: // the entry appears whole, or not at all
        join(a.path, xa::firmware, "/", a.target);
        if (a.io.rename(a.folder, a.path) < 0) return adopt_fail(a, xc::e_rename, P::s_storage);
        a.debris = 0;
        return cs_next(a);
    case cs_entry: { // an OS 1.2.1 entry without its content set (#407, adopt_found: or none, and the previous entry)
        bool found = false;
        if (!xyf_boot::catalog()) return adopt_fail(a, xc::e_list, P::s_storage);
        const bool stock = official_121(a.target, found) != 0;
        if (!stock && a.copy == us::adopt_content)
            return adopt_fail(a, found ? xc::e_info : xc::e_open, found ? P::s_refused : P::s_not_found);
        uint8_t record[file_client::record_bytes];
        if (stock) {
            join(a.path, xa::firmware, "/", a.target);
            join(a.path, a.path, "/content.sha256");
            const file_client::Reply r = file_client::stat(a.path, record);
            if (r.outcome) {
                a.io.fail(r);
                return adopt_fail(a, xc::e_link, P::s_link);
            }
            a.stock = r.value != 0; // it has one: nothing to do
        }
        if (a.copy == us::adopt_found && catalog_index(xa::previous_id) != ~0u) {
            const file_client::Reply r = file_client::stat(xyf::content::saved_list, record);
            if (r.outcome) {
                a.io.fail(r);
                return adopt_fail(a, xc::e_link, P::s_link);
            }
            a.record = r.value != 0; // the saved official copies, when the previous entry's content is installed
        }
        if (stock && !a.stock && !a.record) { // #507: a set made before XY Forever saved the official copies
            const file_client::Reply r = file_client::stat(xyf::content::saved_catalog, record);
            if (r.outcome) {
                a.io.fail(r);
                return adopt_fail(a, xc::e_link, P::s_link);
            }
            a.keep = r.value != 0;
        }
        if (!a.stock && !a.record && !a.keep) {
            a.step = ad_closing;
            return;
        }
        save_lap(xl::p_cset_list);
        const U32 stock_ = a.stock, record_ = a.record;
        cs_begin(a);
        a.stock = stock_;
        a.record = record_;
        return;
    }
    case cs_state: { // the official state: no record (or state=official), no record mid-replace
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(xa::state_old, record);
        if (r.outcome) {
            a.io.fail(r);
            return adopt_fail(a, xc::e_link, P::s_link);
        }
        const bool tidy =
            a.copy == us::adopt_uninstall_tidy; // #334: another firmware's content (or none known): nothing to clean
        const bool quiet = tidy || a.copy == us::adopt_found || a.keep;
        if (r.value == 0 && previous) { // #407: a switch cut: the previous entry is made, its content not installed
            a.record = 0;
            a.step = cs_root;
            return;
        }
        if (r.value == 0) return quiet ? void(a.step = ad_closing) : adopt_fail(a, xc::e_content, P::s_refused);
        if (r.error != file_client::enoent) return adopt_fail(a, xc::e_read, P::s_storage);
        uint32_t got = 0;
        const U32 code =
            file_client::read_file(xyf::content::record_path, 0, true, a.piece, xyf::content::head_bytes, got, mounted);
        xyf::content::State st;
        st.kind = xyf::content::official;
        if (code == P::s_ok) xyf::content::parse(a.piece, got, st);
        else if (code != P::s_not_found) return adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_read, code);
        a.live = st.kind == xyf::content::official;
        const bool own = st.kind == xyf::content::installed && same_text(st.entry, xa::previous_id);
        if (a.keep) { // #507: only in the official state
            a.leg = 0;
            a.step = a.live ? cs_keep : ad_closing;
            return;
        }
        if (a.copy == us::adopt_found) { // #407: the previous entry's content installed, or the official state
            if (!own) a.record = 0;
            if (!own && !a.live) a.stock = 0;
            if (!a.stock && !a.record) return void(a.step = ad_closing);
        } else if (previous) a.record = a.live; // its content installed (only over the official state)
        else if (!a.live) return tidy ? void(a.step = ad_closing) : adopt_fail(a, xc::e_content, P::s_refused);
        a.step = cs_root;
        return;
    }
    case cs_root: { // A's opendir follows links. Check the directory entry before walking /content.
        char name[file_client::max_name + 1];
        uint32_t kind = 0;
        const int found = a.io.list_one("/yaffs2", cwork().skip++, name, kind);
        if (found < 0) return adopt_fail(a, xc::e_list, P::s_storage);
        if (found && !same_text(name, "content")) return;
        cwork().skip = 0;
        if (!found || kind != 1) { // #407: no content folder: nothing found (an uninstall's check refuses)
            if (a.copy == us::adopt_uninstall_tidy || a.copy == us::adopt_content)
                return adopt_fail(a, xc::e_list, P::s_refused);
            cwork().folder_at = cwork().folders;
        }
        a.step = cs_list;
        return;
    }
    case cs_list: { // one page of one folder
        ContentSetWork& w = cwork();
        if (w.folder_at != w.folders) return content_list_page(a, w);
        if (previous) { // #407: and op1_factory.json, as found (room for it is kept)
            if (w.catalog_ref != ~0u) sorted_insert(w, w.extra_ref, w.extras, kept_max() + 1, w.catalog_ref);
            a.step = ad_window;
            return;
        }
        if (a.copy == us::adopt_uninstall_tidy) { // #334: every official path there, or nothing is cleaned
            U32 n = 0;
            official_paths(n);
            if (w.files != n) return adopt_fail(a, xc::e_content, P::s_refused);
            a.in = a.io.open(xa::live_catalog, false);
            if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
            a.step = cs_catalog;
            return;
        }
        if (!w.files && a.copy == us::adopt_content) return adopt_fail(a, xc::e_sha256, P::s_refused);
        a.step = cs_open;
        return;
    }
    case cs_catalog: { // #334: op1_factory.json, one piece: the official one, or put back, or nothing is written
        ContentSetWork& w = cwork();
        const U32 n = adopt_read(a, xc::e_read);
        if (n == ~0u) return;
        if (n) {
            if (w.catalog_n + n <= xo::catalog_max)
                for (U32 i = 0; i != n; ++i) w.catalog[w.catalog_n++] = a.piece[i];
            else w.catalog_n = xo::catalog_max + 1;
            return;
        }
        const int fd = a.in;
        a.in = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
        xyf_core::hash::Sha256 h;
        xyf_core::hash::Digest d;
        const bool official = w.catalog_n <= xo::catalog_max && h.update(w.catalog, w.catalog_n) && h.finish(d) &&
                              sha_equal(d.bytes, official_digest(true));
        if (!official && !catalog_put_back(w)) return adopt_fail(a, xc::e_catalog, P::s_refused);
        a.step = w.extras || w.restored_n ? cs_window : ad_closing;
        return;
    }
    case cs_keep: { // #507: the set's list (leg 0), then the live catalog: copied when it hashes to the list's line
        ContentSetWork& w = cwork();
        if (a.in < 0) {
            if (a.leg) join(a.path, xa::live_catalog, "");
            else {
                join(a.path, xa::firmware, "/", a.target);
                join(a.path, a.path, "/content.sha256");
            }
            a.in = a.io.open(a.path, false);
            if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
            return;
        }
        const U32 n = adopt_read(a, xc::e_read);
        if (n == ~0u) return;
        uint8_t* const to = a.leg ? w.catalog : reinterpret_cast<uint8_t*>(w.text);
        U32& got = a.leg ? w.catalog_n : w.text_n;
        const U32 room = a.leg ? xo::catalog_max : xa::text_bytes;
        if (n) {
            if (got + n > room) got = room + 1; // too large: nothing is copied
            else
                for (U32 i = 0; i != n; ++i) to[got++] = a.piece[i];
            return;
        }
        const int fd = a.in;
        a.in = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
        if (!a.leg++) return;
        xyf::content::LineFinder f;
        xyf::content::find_begin(f, xyf::content::catalog);
        if (w.text_n <= xa::text_bytes) xyf::content::find_feed(f, reinterpret_cast<const uint8_t*>(w.text), w.text_n);
        xyf_core::hash::Sha256 h;
        xyf_core::hash::Digest d;
        const bool same = f.found && w.text_n <= xa::text_bytes && w.catalog_n <= xo::catalog_max &&
                          h.update(w.catalog, w.catalog_n) && h.finish(d) && xyf::content::hash_equal(f.hex, d.bytes);
        if (!same) return void(a.step = ad_closing); // another tool's catalog: never saved as official
        a.plan_n = a.plan_at = 0;
        a.plan[a.plan_n++] = out_saved_list;
        a.plan[a.plan_n++] = out_saved_catalog;
        a.step = cs_window;
        return;
    }
    case cs_open: {
        save_lap(xl::p_cset_open);
        ContentSetWork& w = cwork();
        if (w.file_at == w.files) {
            a.step = cs_compare;
            return;
        }
        join(a.path, xa::content, "/", w.pool + w.file_ref[w.file_at]);
        a.in = a.io.open(a.path, false);
        if (a.in == -2) { // #407: gone since the listing: missing from the set
            ++w.file_at;
            return;
        }
        if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
        a.sha.reset();
        a.half = 0;
        if (!content_ask(a))
            return adopt_fail(a, a.io.link ? xc::e_link : xc::e_read, a.io.link ? P::s_link : P::s_storage);
        a.step = cs_read;
        return;
    }
    case cs_read: { // #183: one half read (A read it while B hashed the one before); the next asked, this one hashed
        save_lap(xl::p_cset_read);
        a.ahead = 0;
        const file_client::Reply r = file_client::left_poll(true);
        if (r.outcome) {
            a.io.fail(r);
            return adopt_fail(a, xc::e_link, P::s_link);
        }
        if (r.value < 0 || U32(r.value) > xa::half_bytes) return adopt_fail(a, xc::e_read, P::s_storage);
        const U32 n = U32(r.value);
        const uint8_t* data = file_client::stream(a.half * xa::half_bytes, n);
        a.half ^= 1u;
        if (n == xa::half_bytes && !content_ask(a)) // a whole half: more may follow (short only at the end)
            return adopt_fail(a, a.io.link ? xc::e_link : xc::e_read, a.io.link ? P::s_link : P::s_storage);
        save_lap(xl::p_cset_sha);
        a.sha.update(data, n);
        a.bytes += n;
        ContentSetWork& w = cwork();
        const char* rel = w.pool + w.file_ref[w.file_at];
        const bool catalog = same_text(rel, xyf::content::catalog);
        if (catalog && w.catalog_n + n <= xo::catalog_max) // #331: kept, to put back when it is not official
            for (U32 i = 0; i != n; ++i) w.catalog[w.catalog_n++] = data[i];
        else if (catalog) w.catalog_n = xo::catalog_max + 1;
        if (n == xa::half_bytes) return;
        save_lap(xl::p_cset_open);
        const int fd = a.in;
        a.in = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
        xyf_core::hash::Digest d;
        save_lap(xl::p_cset_sha);
        if (!a.sha.finish(d)) return adopt_fail(a, xc::e_size, P::s_refused);
        if (catalog && !sha_equal(d.bytes, official_digest(true)) && catalog_put_back(w)) // #331: put back
            for (U32 i = 0; i != 32; ++i) d.bytes[i] = official_digest(true)[i];
        if (!content_line(w.text, w.text_n, "", rel, d.bytes)) return adopt_fail(a, xc::e_size, P::s_refused);
        ++w.file_at;
        a.step = cs_open;
        return;
    }
    case cs_compare: { // #407: whether it differs from official (a file changed or missing), then the plan of writes
        ContentSetWork& w = cwork();
        xyf_core::hash::Sha256 h; // exact: the list made is the official one, or something differs
        xyf_core::hash::Digest d;
        a.differ = !h.update(reinterpret_cast<const uint8_t*>(w.text), w.text_n) || !h.finish(d) ||
                   !sha_equal(d.bytes, official_digest(false));
        a.plan_n = a.plan_at = 0;
        const bool lines = w.text_n != 0;
        if (a.stock && lines) a.plan[a.plan_n++] = out_version;
        if (a.stock && lines && a.live && w.restored_n) a.plan[a.plan_n++] = out_catalog;
        // the saved official copies (#507: a stock set's too, in the official state: its catalog line is the one kept)
        a.keep = (a.record || (a.stock && a.live)) && lines && w.catalog_ref != ~0u && w.catalog_n <= xo::catalog_max;
        if (a.keep) {
            a.plan[a.plan_n++] = out_saved_list;
            a.plan[a.plan_n++] = out_saved_catalog;
        }
        if (a.stock && a.copy == us::adopt_found) { // what it found, for the menu and the install page
            xyf_core::json::Writer j;
            j.begin(a.text, sizeof(a.text), xyf::content::found_schema);
            j.boolean("differs", a.differ);
            a.text_n = j.end();
            a.plan[a.plan_n++] = out_note;
        }
        if (a.stock && lines) a.plan[a.plan_n++] = out_list;
        a.step = cs_window;
        return;
    }
    case cs_window: { // A's write window, tmp/ made (#407: and content-official/ when the saved copies are due)
        save_lap(xl::p_cset_write);
        if (!adopt_window(a)) return;
        if (a.io.mkdir(xa::tmp) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        if (a.keep && a.io.mkdir(xyf::content::saved_folder) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        if (a.copy != us::adopt_uninstall_tidy) return cs_next(a);
        if (cwork().restored_n) a.step = cs_sweep, a.sub = out_catalog;
        else a.step = cs_extras, a.at = 0;
        return;
    }
    case cs_sweep: { // the next output's upload name (a cut run's replaced), opened
        const CsOut o = cs_out(a);
        file_engine::upload_name(a.temp, o.n, 0x3310u + a.sub);
        if (a.io.unlink(a.temp) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        a.out = a.io.open(a.temp, true);
        if (a.out < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        a.at = 0;
        a.step = cs_write;
        return;
    }
    case cs_write: { // one chunk
        const CsOut o = cs_out(a);
        if (a.at != o.n) {
            const U32 n = o.n - a.at > file_client::chunk ? file_client::chunk : o.n - a.at;
            if (a.io.write(a.out, o.data + a.at, n) != int(n)) return adopt_fail(a, xc::e_write, P::s_storage);
            a.at += n;
            return;
        }
        const int fd = a.out;
        a.out = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        a.in = a.io.open(a.temp, false);
        if (a.in < 0) return adopt_fail(a, xc::e_verify, P::s_storage);
        a.sha.reset();
        a.at = 0;
        a.step = cs_back;
        return;
    }
    case cs_back: { // read back: its length and SHA-256 the expected ones
        const CsOut o = cs_out(a);
        const U32 n = adopt_read(a, xc::e_verify);
        if (n == ~0u) return;
        if (n) {
            a.sha.update(a.piece, n);
            a.at += n;
            if (a.at > o.n) return adopt_fail(a, xc::e_verify, P::s_storage);
            return;
        }
        const int fd = a.in;
        a.in = -1;
        xyf_core::hash::Digest d, want;
        if (a.io.close(fd) < 0 || a.at != o.n || !a.sha.finish(d) || !cs_digest(o, want) ||
            !sha_equal(d.bytes, want.bytes))
            return adopt_fail(a, xc::e_verify, P::s_storage);
        a.step = cs_rename;
        return;
    }
    case cs_rename: { // over its place (#331: the catalog; the list last)
        xyf::content::Use use;
        cs_place(a, use);
        if ((use != xyf::content::Use::blob && !xyf::content::allowed(use, a.path, true)) ||
            a.io.rename(a.temp, a.path, true) < 0)
            return adopt_fail(a, xc::e_rename, P::s_storage);
        if (a.sub == out_catalog) a.restored = 1;
        if (a.sub == out_catalog && a.copy == us::adopt_uninstall_tidy) {
            a.step = cs_extras;
            a.at = 0;
            return;
        }
        return cs_next(a);
    }
    case cs_extras: { // #334: one file that is not official content removed (another tool's: Open-XY's)
        ContentSetWork& w = cwork();
        if (a.at == w.extras) {
            a.at = w.folders;
            a.step = cs_folders;
            return;
        }
        if (!content_path(a.path, w.pool + w.extra_ref[a.at]) ||
            !xyf::content::allowed(xyf::content::Use::remove_file, a.path, false))
            return adopt_fail(a, xc::e_write, P::s_refused);
        if (a.io.unlink(a.path) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        ++w.folder_gone[w.extra_in[a.at]];
        ++a.removed;
        ++a.at;
        return;
    }
    case cs_folders: { // #334: a folder all of whose entries went, deepest first (never the root, nor one found empty)
        ContentSetWork& w = cwork();
        if (a.at > 1) {
            const U32 i = --a.at;
            if (!w.folder_n[i] || w.folder_gone[i] != w.folder_n[i]) return;
            if (!content_path(a.path, w.pool + w.folder_ref[i]) ||
                !xyf::content::allowed(xyf::content::Use::remove_folder, a.path, false))
                return adopt_fail(a, xc::e_write, P::s_refused);
            const int r = a.io.rmdir(a.path);
            if (r < 0) return adopt_fail(a, xc::e_write, P::s_storage);
            if (r == 0) ++w.folder_gone[w.folder_up[i]];
            return;
        }
        a.step = ad_closing;
        settle_begin();
        return;
    }
    default: return;
    }
}
void adopt_pump() {
    AdoptSlot& a = aslot();
    const U32 start = now();
    while (a.step < ad_closing && now() - start < job_slice_ms) adopt_step(a);
    if (a.step != ad_closing || closing) return;
    if (!a.error && (a.copy < usb_service::adopt_content || a.copy == usb_service::adopt_previous)) { // the default
        const U32 code = default_commit(a.hash);
        if (code != P::s_ok) {
            a.error = code == P::s_link ? xc::e_link : xc::e_write;
            a.code = code;
        }
    }
    a.step = ad_ended;
    a.ended_ms = now();
    job_state = job_ended;
    boot_sweep = 3;
    gc_defer_ms = now();
}
U32 adopt_phase(const AdoptSlot& a) {
    if (a.step == ad_ended) return a.error ? U32(xc::phase_failed) : U32(xc::phase_done);
    if (a.step >= cs_entry) return a.step <= cs_compare ? 1u : 7u;
    return a.step <= ad_hash ? 1u : a.step <= ad_copy_close ? 5u : a.step <= pv_file ? 6u : 7u;
}
void adopt_view(JobView& v) {
    const AdoptSlot& a = aslot();
    v.state = job_state;
    v.id = a.id;
    v.phase = adopt_phase(a);
    const bool content = a.step >= cs_entry && a.step <= cs_compare; // the content's bytes, as listed
    v.done = a.step == ad_hash || a.step == ad_copy || a.step == ad_back || content ? a.bytes : 0u;
    const U32 image = a.copy == usb_service::adopt_previous ? a.image_bytes : stock_bytes();
    v.total = content ? a.total : v.phase == 1 || v.phase == 5 || v.phase == 6 ? image : 0u;
    v.error = a.step == ad_ended ? a.error : 0u;
    v.status = a.code;
    v.debris = a.step == ad_ended ? a.debris : 0u;
    v.commit = 0;
}
// JOB_STATUS of the adoption: as the mod job's fields (see above).
void adopt_status(uint8_t seq, U32 want) {
    const AdoptSlot& a = aslot();
    uint8_t* p = files;
    const U32 code = want && want != a.id ? P::s_not_found : P::s_ok;
    P::put32(p, code);
    if (code != P::s_ok) {
        result.last_status = code;
        send(P::t_job_status, seq, p, 4);
        return;
    }
    JobView v;
    adopt_view(v);
    const bool ended = a.step == ad_ended;
    const U32 values[11] = {
        a.id, v.phase, v.done, v.total, v.error, ended ? a.code : 0u, (ended ? a.ended_ms : now()) - a.started_ms,
        0,    0,       0,      v.debris};
    for (U32 i = 0; i != 11; ++i) P::put32(p + 4 + 4 * i, values[i]);
    for (U32 i = 0; i != 32; ++i) p[48 + i] = 0;
    const char* detail = ended && !a.error ? a.target : a.detail;
    for (U32 i = 0; i != 31 && detail[i]; ++i) p[48 + i] = uint8_t(detail[i]);
    result.last_status = code;
    job_status_send(seq, p);
}
#endif
