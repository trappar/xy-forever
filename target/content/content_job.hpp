#ifndef XYF_CONTENT_JOB_HPP
#define XYF_CONTENT_JOB_HPP
#include "content/content.hpp"
#include "records/store.hpp"
#include "content/blob.hpp"
#include "records/replace.hpp"
#include "records/package_record.hpp"
#include "content/managed_asset.hpp"
#include "../../native/hash.hpp"
#include "../../native/text.hpp"
// The content switch (docs/storage/state.md "Content state"), run by processor B as a job: makes
// /yaffs2/content/ match a target library entry. step() sends at most one file request per call, and
// read_hash's next read ahead (B's menu loop calls it in slices; usb_menu_job_slot.hpp's ContentIo is one bounded
// file-client request per call). Io:
//   int open(const char* path, bool write)       fd >= 0; -2 no such file; else -1 (write: create/truncate)
//   int read(int fd, uint8_t* out, uint32_t n)    bytes (n <= chunk), 0 at the end, < 0 failed
//   int read_hash(int fd, Sha256& sha, uint8_t* out, uint32_t room)   the next bytes of a file read only this way,
//                                                 hashed, and copied to out (0: not); as read, more than room: not
//   int read_keep(int fd, Sha256& sha, uint8_t* spare, const uint8_t*& bytes)   as read_hash, not copied: bytes is
//                                                 where they are, until the file's next read or close (spare:
//                                                 blob::write_piece bytes it may use)
//   int write(int fd, const uint8_t* in, uint32_t n)
//   int close(int fd)                             0 ok
//   int unlink(const char* path)                  0 removed, 1 not there, < 0 failed
//   int rmdir(const char* path)                   0 removed or not there, 1 not empty, < 0 failed
//   int mkdir(const char* path)                   0 made or already a folder, < 0 failed
//   int rename(const char* from, const char* to)  0 ok, < 0 failed (A's engine never replaces a file at `to`)
//   bool lost()                                   processor A stopped answering: nothing more is sent
//   uint32_t put_back(uint8_t* t, uint32_t n)     op1_factory.json with another tool's additions dropped, in
//                                                 place: its new length, 0 when it cannot be (any SHA-256 then checked)
// Steps: the target (manifest.json: an assembled mod set has `generation`; else the official content), the record;
// from the official state: the stock entry's content.sha256 whose op1_factory.json line is the live catalog's SHA-256
// (candidates; else the one whose line is XY Forever's saved copy's, content-official/, else the live catalog's
// put back: never another tool's catalog saved as official; none: refused); else the saved official list is loaded.
// The target's content/ lines of files.sha256 (each path through `allowed`; one the official list names is
// refused). Every refusal comes before the first write. Then: from the official state, that list and the catalog
// saved under content-official/ (unless the same copies are there); the record "switching" (its files: the target's
// and the previous ones); remove assets absent from the target, link prepared assets into place, install the
// catalog, then publish the final record. Existing asset aliases are compared by filesystem identity.
// Older entries establish their association with a sealed blob during first adoption. The staged alias
// and pending state let the same steps resume after a cut.
namespace xyf { namespace content {
static const uint32_t chunk = 4096, max_files = 4096, max_candidates = 16;
static const uint32_t text_capacity = 0x100000u;        // each list, the record and the plan
static const uint32_t work_needed = 4 * text_capacity + 3 * max_files * 12 + 0x100000u;
enum Error : uint32_t {                                  // job.status `error` values
    e_none = 0,
    e_path = 2,
    e_open = 4,
    e_read = 5,
    e_size = 7,
    e_list = 8,
    e_info = 9,
    e_sha256 = 10,
    e_content = 15,
    e_write = 16,
    e_rename = 17,
    e_verify = 18,
    e_cancelled = 19,   // STOP (adopt_stop)
    e_link = 21,
    e_catalog = 22   // a base's content set: op1_factory.json changed past putting back the official one
};
enum Refusal : uint32_t {                                // job.status `code` with e_content
    r_not_official = 1,   // no stock entry has a content set (content.sha256) to save
    r_official_file = 2,  // the target would replace an official file
    r_no_saved = 3,       // not the official state, and no saved official list
    r_no_catalog = 4,     // the target lists no content/op1_factory.json
    r_catalog = 5,        // official state, a catalog another tool changed and no official one to put back
    r_stored = 6          // a stored factory file is missing or bad: only its firmware's .tfw brings it back
};
enum Stage : uint32_t {
    st_info = 0,
    st_adopt_factory,
    st_managed,
    st_record,
    st_live,
    st_candidate,
    st_source,
    st_load_saved,
    st_target,
    st_saved_list,
    st_saved_catalog,
    st_save,
    st_keep,
    st_mark,
    st_remove,
    st_copy,
    st_catalog,
    st_final,
    st_done,
    st_failed
};
enum Phase : uint32_t { phase_inputs = 1, phase_content = 4, phase_finish = 7, phase_done = 8, phase_failed = 9 };
struct Ref {
    uint32_t path, bytes, hash;
};
struct Text {
    uint8_t* data;
    uint32_t capacity, length;
};
struct Job {
    char target[32];
    char candidates[max_candidates][32];
    uint32_t candidate_count, candidate;
    uint32_t source; // the catalog matched: 0 the live one, 1 the saved copy, 2 the live one put back
    uint32_t lined;  // a stock list with a catalog line was seen (none: no stock content set)
    bool original, managed, factory; // legacy 1.2.1 present, factory set migrated, target uses factory blobs
    bool replace_all;                                    // after a stock restore: no writable file is the owner's
    uint32_t overlay_bytes;
    bool mods;                                           // the target is an assembled mod set
    uint32_t stage, leg, sub, error, code, done, total, steps, peak;
    uint32_t compared, read, written, removed, bytes;    // timing log: target files compared, live files read,
                                                         // files written (catalog too), removed; bytes written
    char detail[32];
    State state;                                         // the record's head as the job found it
    managed_asset::Asset asset;
    Text official, list, record, plan, file;
    Ref* official_refs;
    Ref* list_refs;
    Ref* record_refs;
    uint32_t official_count, list_count, record_count;
    uint32_t official_catalog;                           // the catalog line's hash in official.data, ~0: none
    uint8_t target_catalog[64];                          // hex SHA-256 of the catalog the target installs
    uint8_t live[32];                     // SHA-256 of the catalog matched (official state; file holds its bytes)
    int fd;
    records::Replace put;                                // the file `store` writes
    uint32_t offset, index, cursor;
    xyf_core::hash::Sha256 sha;
    xyf_core::hash::Digest digest;
    uint8_t buffer[chunk];
    char path[max_path], part[max_path], key[max_path], folder[max_path];
};
XYF_SHARED_CONST const char* firmware = "/yaffs2/xy-forever/firmware/";
enum Io_ : uint32_t { x_more = 0, x_done, x_missing, x_failed };

static inline uint32_t phase(const Job& j) {
    return j.stage == st_done   ? phase_done :
           j.stage == st_failed ? phase_failed :
           j.stage == st_final  ? phase_finish :
           j.stage >= st_mark   ? phase_content :
                                  phase_inputs;
}
// a + b[0..bn) + c into out (max_path); false when it does not fit.
static inline bool join(char* out, const char* a, const uint8_t* b = 0, uint32_t bn = 0, const char* c = "") {
    uint32_t n = 0;
    for (; *a; ++a) {
        if (n + 1 >= max_path) return false;
        out[n++] = *a;
    }
    for (uint32_t i = 0; i != bn; ++i) {
        if (n + 1 >= max_path || !b[i]) return false;
        out[n++] = char(b[i]);
    }
    for (; *c; ++c) {
        if (n + 1 >= max_path) return false;
        out[n++] = *c;
    }
    out[n] = 0;
    return true;
}
static inline const uint8_t* bytes(const char* s) { return reinterpret_cast<const uint8_t*>(s); }
using xyf_core::text::length;
static inline void note(Job& j, const char* text) {             // the detail: the text's last 31 bytes
    uint32_t n = length(text), k = 0;
    for (const char* t = n > 31 ? text + n - 31 : text; *t; ++t) j.detail[k++] = *t;
    j.detail[k] = 0;
}
static inline void fail(Job& j, uint32_t error, uint32_t code, const char* why) {
    j.error = error;
    j.code = code;
    j.stage = st_failed;
    note(j, why);
}
#include "content/content_io.hpp"

// ---- the lists
static inline int compare_ref(const Text& t, const Ref& r, const uint8_t* s, uint32_t n) {
    return order(t.data + r.path, r.bytes, s, n);
}
// Index of the first ref >= s (refs sorted).
static inline uint32_t lower(const Text& t, const Ref* refs, uint32_t count, const uint8_t* s, uint32_t n) {
    uint32_t lo = 0, hi = count;
    while (lo != hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (compare_ref(t, refs[mid], s, n) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static inline bool listed(const Text& t, const Ref* refs, uint32_t count, const uint8_t* s, uint32_t n) {
    const uint32_t i = lower(t, refs, count, s, n);
    return i != count && !compare_ref(t, refs[i], s, n);
}
static inline bool official_file(Job& j, const uint8_t* s, uint32_t n) {
    return listed(j.official, j.official_refs, j.official_count, s, n);
}
// A folder (s, without its '/') of some official path.
static inline bool official_folder(Job& j, const uint8_t* s, uint32_t n) {
    if (n + 2 > max_path) return true;
    for (uint32_t i = 0; i != n; ++i) j.key[i] = char(s[i]);
    j.key[n] = '/';
    const uint32_t i = lower(j.official, j.official_refs, j.official_count, bytes(j.key), n + 1);
    if (i == j.official_count || j.official_refs[i].bytes <= n + 1) return false;
    return !order(j.official.data + j.official_refs[i].path, n + 1, bytes(j.key), n + 1);
}
// An official list (content.sha256) into official_refs: sorted, every line well formed; the catalog's line.
static inline bool index_official(Job& j) {
    j.official_count = 0;
    j.official_catalog = ~0u;
    Line l;
    bool bad = false;
    for (uint32_t at = 0; line(j.official.data, j.official.length, at, l, bad); at = l.next) {
        if (j.official_count == max_files) return false;
        Ref& r = j.official_refs[j.official_count];
        r.path = l.path;
        r.bytes = l.bytes;
        r.hash = l.hash;
        if (j.official_count &&
            compare_ref(j.official, j.official_refs[j.official_count - 1], j.official.data + l.path, l.bytes) >= 0)
            return false;
        if (!order(j.official.data + l.path, l.bytes, bytes(catalog), length(catalog))) j.official_catalog = l.hash;
        ++j.official_count;
    }
    return !bad;
}
// The record's file lines after its head (any order; ["<path>"] or ["<path>","<64 hex>"], the SHA-256 written, then a
// comma but on the last); a path longer than max_rel is never one XY Forever wrote: skipped. hash 0: none.
static inline bool index_record(Job& j) {
    j.record_count = 0;
    const uint8_t* t = j.record.data;
    uint32_t at = 0;
    while (at < j.record.length && t[at] != '\n') ++at;           // the head
    for (++at; at < j.record.length;) {
        uint32_t e = at;
        while (e < j.record.length && t[e] != '\n') ++e;
        uint32_t end = e > at && t[e - 1] == ',' ? e - 1 : e, k = 0, q = at + 2, hash = 0;
        bool ok = starts(t + at, end - at, "[\"", k) && end - at >= 5 && t[end - 1] == ']';
        while (ok && q < end && t[q] != '"') ++q;
        const uint32_t n = q - at - 2;
        if (ok && q + 2 == end) {
        }                                 // ["<path>"]
        else if (ok && q + 69 == end && t[q + 1] == ',' && t[q + 2] == '"' && t[q + 67] == '"') {
            for (uint32_t i = q + 3; ok && i != q + 67; ++i) ok = is_hex_digit(t[i]);
            hash = q + 3;
        } else ok = false;
        if (ok && n && n <= max_rel) {
            if (j.record_count == max_files) return false;
            Ref& r = j.record_refs[j.record_count++];
            r.path = at + 2;
            r.bytes = n;
            r.hash = hash;
        }
        at = e + 1;
    }
    return true;
}
// Both the path and its .part pass `allowed` (official: the path is an official file).
static inline bool rule(Job& j, Use use, const uint8_t* rel, uint32_t n, bool official) {
    return join(j.key, root, rel, n) && allowed(use, j.key, official) && join(j.key, root, rel, n, ".part") &&
           allowed(use, j.key, official);
}
// The target's files.sha256: its content/ lines (sorted), the catalog's hash. Fails the job on a refusal.
static inline bool index_target(Job& j) {
    j.list_count = 0;
    bool catalog_seen = false, bad = false;
    Line l;
    for (uint32_t at = 0; line(j.list.data, j.list.length, at, l, bad); at = l.next) {
        uint32_t k = 0;
        const uint8_t* p = j.list.data + l.path;
        if (!j.factory && (!starts(p, l.bytes, "content/", k) || l.bytes == 8)) continue;
        const uint8_t* rel = p + k;
        const uint32_t n = l.bytes - k;
        if (!order(rel, n, bytes(catalog), length(catalog))) {
            for (uint32_t i = 0; i != 64; ++i) j.target_catalog[i] = j.list.data[l.hash + i];
            catalog_seen = true;
            continue;
        }
        join(j.key, "", rel, n);
        if (!j.factory && official_file(j, rel, n)) {
            fail(j, e_content, r_official_file, j.key);
            return false;
        }
        if (!rule(j, Use::install, rel, n, false)) {
            join(j.key, "", rel, n);
            fail(j, e_path, 0, j.key);
            return false;
        }
        if (j.list_count == max_files) {
            fail(j, e_size, 0, "files.sha256");
            return false;
        }
        if (j.list_count && compare_ref(j.list, j.list_refs[j.list_count - 1], rel, n) >= 0) {
            fail(j, e_list, 0, "files.sha256 order");
            return false;
        }
        Ref& r = j.list_refs[j.list_count++];
        r.path = l.path + k;
        r.bytes = n;
        r.hash = l.hash;
    }
    if (bad) {
        fail(j, e_list, 0, "files.sha256");
        return false;
    }
    if (!catalog_seen) {
        fail(j, e_content, r_no_catalog, "no content/op1_factory.json");
        return false;
    }
    return true;
}
// A record path the switch removes: not one the target carries, not official, through the rule.
static inline bool removable(Job& j, uint32_t i) {
    const Ref& r = j.record_refs[i];
    const uint8_t* rel = j.record.data + r.path;
    return !listed(j.list, j.list_refs, j.list_count, rel, r.bytes) && (j.managed || !official_file(j, rel, r.bytes)) &&
           rule(j, Use::remove_file, rel, r.bytes, false);
}
static inline bool put(Text& t, const uint8_t* s, uint32_t n) {
    if (t.capacity - t.length < n) return false;
    for (uint32_t i = 0; i != n; ++i) t.data[t.length++] = s[i];
    return true;
}
static inline bool put(Text& t, const char* s) { return put(t, bytes(s), length(s)); }
// One file line of the record: ["<path>"] or ["<path>","<64 hex>"] (hash: 0, none), a comma and LF before all but the
// first.
static inline bool put_file(Text& t, const uint8_t* rel, uint32_t n, const uint8_t* hash, bool first) {
    return put(t, first ? "[\"" : ",\n[\"") && put(t, rel, n) && (!hash || (put(t, "\",\"") && put(t, hash, 64))) &&
           put(t, "\"]");
}
// The record to write: switching (the target's files and the ones still to remove) or the target's.
static inline bool plan(Job& j, bool switching_) {
    Text& t = j.plan;
    t.length = 0;
    bool ok = put(t, head_text) &&
              (switching_            ? put(t, "switching\",\"target\":\"") && put(t, j.target) :
               (j.mods || j.factory) ? put(t, "installed\",\"entry\":\"") && put(t, j.target) :
                                       put(t, "official")) &&
              put(t, files_text);
    uint32_t lines = 0;
    for (uint32_t i = 0; ok && i != j.list_count; ++i, ++lines) {
        const Ref& f = j.list_refs[i];
        ok = put_file(t, j.list.data + f.path, f.bytes, switching_ ? 0 : j.list.data + f.hash, !lines);
    }
    if (ok && j.managed && !switching_) ok = put_file(t, bytes(catalog), length(catalog), j.target_catalog, !lines++);
    for (uint32_t i = 0; ok && switching_ && i != j.record_count; ++i)
        if (removable(j, i))
            ok = put_file(t, j.record.data + j.record_refs[i].path, j.record_refs[i].bytes,
                          j.managed && j.record_refs[i].hash ? j.record.data + j.record_refs[i].hash : 0, !lines++);
    ok = ok && put(t, lines ? "\n]}\n" : "]}\n");
    if (!ok) fail(j, e_size, 0, "record");
    return ok;
}

// The job, on a work region of at least work_needed bytes. False: a bad target id or too little memory.
static inline bool start(Job& j, const char* target, const char* const* candidates, uint32_t count, uint8_t* work,
                         uint32_t work_bytes) {
    for (uint32_t i = 0; i != sizeof(Job); ++i) reinterpret_cast<uint8_t*>(&j)[i] = 0;
    j.sha.reset();
    j.fd = -1;
    j.official_catalog = ~0u;
    j.stage = st_info;
    if (!target || !store::valid_id(target) || !work || work_bytes < work_needed) return false;
    join(j.target, target);
    for (uint32_t i = 0; i != count && j.candidate_count != max_candidates; ++i)
        if (candidates[i] && store::valid_id(candidates[i])) join(j.candidates[j.candidate_count++], candidates[i]);
    Text* texts[4] = {&j.official, &j.list, &j.record, &j.plan};
    for (uint32_t i = 0; i != 4; ++i) {
        texts[i]->data = work + i * text_capacity;
        texts[i]->capacity = text_capacity;
    }
    j.official_refs = reinterpret_cast<Ref*>(work + 4 * text_capacity);
    j.list_refs = j.official_refs + max_files;
    j.record_refs = j.list_refs + max_files;
    const uint32_t used = 4 * text_capacity + 3 * max_files * uint32_t(sizeof(Ref));
    j.file.data = work + used;
    j.file.capacity = work_bytes - used;
    note(j, "start");
    return true;
}

#include "factory_adopt.ipp"
#include "factory_switch.ipp"
#include "content_steps.ipp" // each stage's step

// One step of the job: its stage's (at most one file request); the job's phase after it. Not inlined: the steps go
// into this one function, and its caller (usb_menu's content pump) stays inside home_pump, as before the split.
template<class Io> __attribute__((noinline)) static uint32_t step(Job& j, Io& io) {
    if (j.stage >= st_done) return phase(j);
    ++j.steps;
    switch (j.stage) {
    case st_adopt_factory: factory_adopt_step(j, io); break;
    case st_managed: managed_step(j, io); break;
    case st_info: info_step(j, io); break;
    case st_record: record_step(j, io); break;
    case st_live: live_step(j, io); break;
    case st_candidate: candidate_step(j, io); break;
    case st_source: source_step(j, io); break;
    case st_saved_list: saved_list_step(j, io); break;
    case st_saved_catalog: saved_catalog_step(j, io); break;
    case st_save: save_step(j, io); break;
    case st_load_saved: load_saved_step(j, io); break;
    case st_target: target_step(j, io); break;
    case st_keep: keep_step(j, io); break;
    case st_mark: mark_step(j, io); break;
    case st_remove: remove_step(j, io); break;
    case st_copy: copy_step(j, io); break;
    case st_catalog: catalog_step(j, io); break;
    case st_final: final_step(j, io); break;
    default: break;
    }
    const uint32_t used = j.official.length + j.list.length + j.record.length + j.plan.length + j.file.length;
    if (used > j.peak) j.peak = used;
    return phase(j);
}
}}
#endif
