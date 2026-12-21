// XY Forever USB service (usb_menu.hpp): #178, #183: the adoption's content set, its pump, view and status.
#include "menu/usb_menu_adopt_content.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_adopt_step.hpp"
#include "menu/usb_menu_pack_list.hpp"
namespace usb_service {
// #407: one byte more of a text that may hold mark (mark[0..s) matched so far): how much of it is matched now. Exact for
// marks whose only repeated starts are their first byte, or their first two after that byte (as both marks below).
static U32 mark_step(const char* mark, U32 s, char c) {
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
static int path_order(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const uint8_t x = uint8_t(*a), y = uint8_t(*b);
        if (x != y || !x) return int(x) - int(y);
    }
}
// rel's bytes into the pool: its offset, ~0u when it does not fit.
static U32 pool_put(ContentSetWork& w, const char* folder, const char* name, U32 n) {
    const U32 at = w.pool_n, f = xt::length(folder);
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
// "/yaffs2/content" or "/yaffs2/content/<rel>" into out.
bool content_path(char* out, const char* rel) {
    return rel[0] ? join(out, xa::content, "/", rel) : join(out, xa::content, "");
}
// #407: may rel (not official content) be an entry's own content? A path files.sha256 holds as content/<rel>, at most two
// folders deep (6 below /yaffs2 in firmware/ID/content/), that the content switch may install (xyf::content::allowed). Anything else stays where it is, outside every entry's content.
static bool keepable(const char* rel) {
    U32 n = 0, folders = 0;
    for (; rel[n]; ++n) folders += rel[n] == '/';
    if (n + 8 > xa::max_rel || folders > 2) return false;
    char path[file_engine::max_path];
    return content_path(path, rel) && xyf::content::allowed(xyf::content::Use::install, path, false);
}
// One page of folder folder_ref[folder_at]: its files and folders taken, the next page or folder next. #407: but for an
// uninstall's check, what does not fit (a long path, past a bound) is left out, as a link is: it stays where it is.
// #410: the folder stays open from its first page to its last (file_client::list_more), so each entry is read once.
static void list_fail(AdoptSlot& a, ContentSetWork& w, U32 error, U32 code) { // the open folder closed first
    if (w.dir) file_client::closedir(w.dir);
    w.dir = 0;
    adopt_fail(a, error, code);
}
void content_list_page(AdoptSlot& a, ContentSetWork& w) {
    const bool tidy = a.copy == usb_menu::adopt_uninstall_tidy;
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
        if (!rel[0] && (xt::same_ignoring_case(name, n, "dlc") || xt::same_ignoring_case(name, n, "user")))
            continue; // packs, the owner's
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
            } else if (!(kind == 0 && a.copy == usb_menu::adopt_previous && keepable(w.pool + ref) &&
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
        if (xt::same(w.pool + ref, xyf::content::catalog)) w.catalog_ref = ref;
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
    const U32 p = xt::length(prefix), r = xt::length(rel);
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
// #407: text onto the record (content-state.json, its exact layout: content.hpp); false when it does not fit.
bool record_put(ContentSetWork& w, const char* s) {
    for (; *s; ++s) {
        if (w.record_n == xa::text_bytes) return false;
        w.record[w.record_n++] = *s;
    }
    return true;
}
CsOut cs_out(const AdoptSlot& a) {
    ContentSetWork& w = cwork();
    const bool catalog = a.sub == out_catalog || a.sub == out_saved_catalog;
    const bool text = a.sub == out_manifest || a.sub == out_note;
    CsOut o;
    o.data = catalog && w.restored_n ? w.restored :
             catalog                 ? w.catalog :
             a.sub == out_record     ? reinterpret_cast<const uint8_t*>(w.record) :
             text                    ? reinterpret_cast<const uint8_t*>(a.text) :
             a.sub == out_version    ? reinterpret_cast<const uint8_t*>(usb_menu::official_version) :
                                       reinterpret_cast<const uint8_t*>(w.text);
    o.n = catalog              ? (w.restored_n ? w.restored_n : w.catalog_n) :
          a.sub == out_record  ? w.record_n :
          text                 ? a.text_n :
          a.sub == out_version ? U32(sizeof(usb_menu::official_version) - 1) :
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
U32 upgrade_stock XYF_DATA = 0;
// #417: the entry's next copy to check (ad_open), after one missing or not what the entry takes. None left: it fails as
// before: the OS 1.2.1 entry as upgrade/'s copy did (missing: "No OS 1.2.1 in upgrade/.", else not OS 1.2.1), the
// previous entry missing, or not another OS.
void adopt_next(AdoptSlot& a, bool differs) {
    if (a.in >= 0) {
        const int fd = a.in;
        a.in = -1;
        if (a.io.close(fd) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    }
    const bool previous = a.copy == usb_menu::adopt_previous, upgrade = a.copy == usb_menu::adopt_upgrade;
    const bool check = a.copy == usb_menu::adopt_check;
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
void adopt_pump() {
    AdoptSlot& a = aslot();
    const U32 start = now();
    while (a.step < ad_closing && now() - start < job_slice_ms) adopt_step(a);
    if (a.step != ad_closing || closing) return;
    if (!a.error && (a.copy < usb_menu::adopt_content || a.copy == usb_menu::adopt_previous)) { // the default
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
static U32 adopt_phase(const AdoptSlot& a) {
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
    const U32 image = a.copy == usb_menu::adopt_previous ? a.image_bytes : stock_bytes();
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
}
