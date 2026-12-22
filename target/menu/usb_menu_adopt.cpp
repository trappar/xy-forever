// XY Forever USB service (usb_menu.hpp): the stock entry's adoption (the job, its checks and the entry's files).
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "menu/usb_menu_files.hpp"
#include "content/official_marks.hpp"
#include "menu/usb_menu_stream.hpp"
namespace usb_service {

static_assert(sizeof(AdoptSlot) < 0x10000u, "below the save log's text");
static_assert(content_set_work + sizeof(ContentSetWork) <= job_work_end - mods_metadata_bytes, "below the page's work");
// 64 lowercase hex digits as 32 bytes (the uninstall's previous entry; the simulator's digests below).
bool hex_digest(const char* t, uint8_t* out) {
    for (U32 i = 0; i != 64; ++i) {
        const char c = t[i];
        const U32 v = c >= '0' && c <= '9' ? U32(c - '0') : c >= 'a' && c <= 'f' ? U32(c - 'a' + 10) : 16u;
        if (v == 16) return false;
        out[i / 2] = uint8_t(i & 1 ? (out[i / 2] << 4) | v : v);
    }
    return true;
}
// is rel (relative to content/) an official path? In the simulator, XYF_SIM_OFFICIAL_CONTENT's further fields
// " <list>=<count>,... <path hash>..." (the catalog's lists with their official counts, at most 8; then the first four
// bytes of each path's SHA-256, sorted) replace the lists and the table.

#if defined(XYF_SIM)
const char* sim_official() {
    const char* e = getenv("XYF_SIM_OFFICIAL_CONTENT");
    return e && xt::length(e) > 130 && e[129] == ' ' ? e + 130 : 0;
}
#endif
bool official_path(const char* rel) {
    U32 n = 0;
    const uint32_t* table = official_paths(n);
    return xo::listed(rel, table, n);
}
// Are this CRC-32 and this SHA-256 both official 1.2.1's file rel's (official_marks.hpp)? In the simulator,
// XYF_SIM_OFFICIAL_MARKS (8 hex digits and a space each) replaces the marks.
bool official_file(const char* rel, const uint8_t* sha_hex, U32 crc) {
    U32 n = 0, first = 0;
    const uint32_t* table = official_paths(n);
    const U32 at = xo::find(rel, table, n);
    if (at == n) return false;
    for (U32 i = 0; i != 8; ++i) first = first << 4 | xt::hex_digit(char(sha_hex[i]));
#if defined(XYF_SIM)
    if (const char* e = getenv("XYF_SIM_OFFICIAL_MARKS")) {
        U32 mark = 0;
        for (U32 i = 0; i != 8; ++i) mark = mark << 4 | xt::hex_digit(e[9 * at + i]);
        return mark == (crc ^ first);
    }
    if (sim_official()) return false;
#endif
    return xo::content_marks[at] == (crc ^ first);
}
// The official catalog's lists (n: how many). In the simulator, the field's lists replace the firmware's.
static const xo::List* official_lists(U32& n) {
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
// op1_factory.json (n bytes) with another tool's additions dropped, in place: its new length, 0 when it cannot be.
// xo::restore's one call site (the content switch's ContentIo::put_back too): an inline function is a register
// call on Blackfin.
__attribute__((noinline)) U32 restore_catalog(uint8_t* t, U32 n) {
    if (n > xo::catalog_max) return 0;
    U32 count = 0;
    const xo::List* lists = official_lists(count);
    return xo::restore(t, n, lists, count);
}
// w.catalog (catalog_n bytes, not the official file) put back in place: true when that is the official file
// (restored_n its length).
bool catalog_put_back(ContentSetWork& w) {
    w.restored_n = 0;
    if (w.catalog_n > xo::catalog_max) return false;
    for (U32 i = 0; i != w.catalog_n; ++i) w.restored[i] = w.catalog[i]; // the bytes as found stay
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
        if (!xt::same(item.id, id)) continue;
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
        if (xt::same(c->items[i].id, id)) return i;
    return ~0u;
}
U32 adopt_begin(const char* id, U32 mode) {
    namespace us = usb_menu;
    stop_idle_gc();
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (mode == us::adopt_uninstall_tidy && us::content_unfinished()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    if (!xyf::store::valid_id(id) || mode > us::adopt_upgrade) return P::s_bad_request;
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
    a.step = mode == us::adopt_copy || mode == us::adopt_previous || mode == us::adopt_upgrade ? ad_find :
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
// an entry's image SHA-256 from its manifest (path)'s "sha256":"<64 hex>" (a native record: the key once, its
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
// the upgrade entry's version from upgrade/'s os.version ("1.2.5+0@<commit>": "1.2.5"), none when it is missing or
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
// The entry's manifest.json (xyf_entry package metadata) into a.text: bytes. The previous entry's carries
// "content":"found" (its own content), its name "Open-XY" with the label's version, else "Previous OS".
static U32 adopt_manifest(AdoptSlot& a) {
    static const char hex[] = "0123456789abcdef";
    xg::Out o = {a.text, a.text + sizeof(a.text) - 1, true};
    char h[65], c[9], b[12];
    hex_text(h, a.image);
    for (U32 i = 0; i != 8; ++i) c[i] = hex[(a.crc >> (28 - 4 * i)) & 15u];
    c[8] = 0;
    decimal_text(b, a.image_bytes);
    // upgrade/'s os.ldr (the upgrade entry, or the previous one taken from upgrade/) is named from os.version
    const bool previous = a.copy == usb_menu::adopt_previous;
    const bool upgrade = a.copy == usb_menu::adopt_upgrade || (previous && a.from == xa::previous_upgrade);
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
    // upgrade/'s is custom: its bytes are not checked against an official release
    xg::put(o, upgrade   ? "\",\"kind\":\"unverified" :
               !previous ? "\",\"kind\":\"official" :
               open_xy   ? "\",\"kind\":\"open-xy" :
                           "\",\"kind\":\"unverified");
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
}
