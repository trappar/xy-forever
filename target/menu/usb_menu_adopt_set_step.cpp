// XY Forever USB service (usb_menu.hpp): the adoption's content set steps (cs_*), in AdoptStep's order.
#include "menu/usb_menu_adopt_set_step.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_step.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_adopt_content.hpp"
namespace usb_service {
namespace us = usb_menu;
// cs_entry: an OS 1.2.1 entry without its content set (adopt_found: or none, and the previous entry).
static void content_entry(AdoptSlot& a) {
    bool found = false;
    if (!xyf_boot::catalog()) return adopt_fail(a, xc::e_list, P::s_storage);
    const bool stock = official_121(a.target, found) != 0;
    if (!stock && a.copy == us::adopt_content)
        return adopt_fail(a, found ? xc::e_info : xc::e_open, found ? P::s_refused : P::s_not_found);
    if (stock) {
        join(a.path, xa::firmware, "/", a.target);
        join(a.path, a.path, "/content.sha256");
        if (!stat_there(a, a.path, a.stock)) return; // it has one: nothing to do
    }
    // the saved official copies, when the previous entry's content is installed
    // A stock content tree can be recoverable even when there is no OS at all.
    if (a.copy == us::adopt_found && (!stock || catalog_index(xa::previous_id) != ~0u) &&
        !stat_there(a, xyf::content::saved_list, a.record))
        return;
    // a set made before XY Forever saved the official copies
    if (stock && !a.stock && !a.record && !stat_there(a, xyf::content::saved_catalog, a.keep)) return;
    if (!a.stock && !a.record && !a.keep) {
        a.step = ad_closing;
        return;
    }
    save_lap(xl::p_cset_list);
    const U32 stock_ = a.stock, record_ = a.record;
    cs_begin(a);
    a.stock = stock_;
    a.record = record_;
}
// The content state record read: what the set does in the state it names.
static void state_read(AdoptSlot& a, bool tidy) {
    uint32_t got = 0;
    const U32 code =
        file_client::read_file(xyf::content::record_path, 0, true, a.piece, xyf::content::head_bytes, got, mounted);
    xyf::content::State st;
    st.kind = xyf::content::official;
    if (code == P::s_ok) xyf::content::parse(a.piece, got, st);
    else if (code != P::s_not_found) return adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_read, code);
    // Switching back to a managed 1.2.1 set records the selected entry, even for stock.
    // Only uninstall can treat that exact target as the official content to check.
    a.live = st.kind == xc::official || (tidy && st.kind == xc::installed && xt::same(st.entry, a.target));
    const bool own = st.kind == xyf::content::installed && xt::same(st.entry, xa::previous_id);
    if (a.keep) { // only in the official state
        a.leg = 0;
        a.step = a.live ? cs_keep : ad_closing;
        return;
    }
    if (a.copy == us::adopt_found) { // the previous entry's content installed, or the official state
        if (!own && !a.live) a.record = 0;
        if (!own && !a.live) a.stock = 0;
        if (!a.stock && !a.record) return void(a.step = ad_closing);
    } else if (adopt_kind(a).previous) a.record = a.live; // its content installed (only over the official state)
    else if (!a.live) return tidy ? void(a.step = ad_closing) : adopt_fail(a, xc::e_content, P::s_refused);
    a.step = cs_root;
}
// cs_state: the official state: no record (or state=official), no record mid-replace.
static void content_state(AdoptSlot& a) {
    uint8_t record[file_client::record_bytes];
    const file_client::Reply r = file_client::stat(xa::state_old, record);
    if (link_lost(a, r)) return;
    const bool tidy =
        a.copy == us::adopt_uninstall_tidy; // another firmware's content (or none known): nothing to clean
    const bool quiet = tidy || a.copy == us::adopt_found || a.keep;
    if (r.value == 0 && adopt_kind(a).previous) { // a switch cut: the previous entry is made, its content not installed
        a.record = 0;
        a.step = cs_root;
        return;
    }
    if (r.value == 0) return quiet ? void(a.step = ad_closing) : adopt_fail(a, xc::e_content, P::s_refused);
    if (r.error != file_client::enoent) return adopt_fail(a, xc::e_read, P::s_storage);
    state_read(a, tidy);
}
// cs_root: A's opendir follows links. Check the directory entry before walking /content.
static void content_root(AdoptSlot& a) {
    char name[file_client::max_name + 1];
    uint32_t kind = 0;
    const int found = a.io.list_one("/yaffs2", cwork().skip++, name, kind);
    if (found < 0) return adopt_fail(a, xc::e_list, P::s_storage);
    if (found && !xt::same(name, "content")) return;
    cwork().skip = 0;
    if (!found || kind != 1) { // no content folder: nothing found (an uninstall's check refuses)
        if (a.copy == us::adopt_uninstall_tidy || a.copy == us::adopt_content)
            return adopt_fail(a, xc::e_list, P::s_refused);
        cwork().folder_at = cwork().folders;
    }
    a.step = cs_list;
}
// cs_list: one page of one folder.
static void content_list(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    if (w.folder_at != w.folders) return content_list_page(a, w);
    if (adopt_kind(a).previous) { // and op1_factory.json, as found (room for it is kept)
        if (w.catalog_ref != ~0u) sorted_insert(w, w.extra_ref, w.extras, kept_max() + 1, w.catalog_ref);
        a.step = ad_window;
        return;
    }
    if (a.copy == us::adopt_uninstall_tidy) { // every official path there, or nothing is cleaned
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
}
// cs_open: the set's next file opened, its first half asked.
static void content_open(AdoptSlot& a) {
    save_lap(xl::p_cset_open);
    ContentSetWork& w = cwork();
    if (w.file_at == w.files) {
        a.step = cs_compare;
        return;
    }
    join(a.path, xa::content, "/", w.pool + w.file_ref[w.file_at]);
    a.in = a.io.open(a.path, false);
    if (a.in == -2) { // gone since the listing: missing from the set
        ++w.file_at;
        return;
    }
    if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    a.sha.reset();
    a.half = 0;
    if (!content_ask(a))
        return adopt_fail(a, a.io.link ? xc::e_link : xc::e_read, a.io.link ? P::s_link : P::s_storage);
    a.step = cs_read;
}
// The set's file read whole: closed, its line in the list.
static void content_read_whole(AdoptSlot& a, ContentSetWork& w, const char* rel, bool catalog) {
    save_lap(xl::p_cset_open);
    if (close_in(a) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    xyf_core::hash::Digest d;
    save_lap(xl::p_cset_sha);
    if (!a.sha.finish(d)) return adopt_fail(a, xc::e_size, P::s_refused);
    if (catalog && !sha_equal(d.bytes, official_digest(true)) && catalog_put_back(w)) // put back
        for (U32 i = 0; i != 32; ++i) d.bytes[i] = official_digest(true)[i];
    if (!content_line(w.text, w.text_n, "", rel, d.bytes)) return adopt_fail(a, xc::e_size, P::s_refused);
    ++w.file_at;
    a.step = cs_open;
}
// cs_read: one half read (A read it while B hashed the one before); the next asked, this one hashed.
static void content_read(AdoptSlot& a) {
    save_lap(xl::p_cset_read);
    a.ahead = 0;
    const file_client::Reply r = file_client::left_poll(true);
    if (link_lost(a, r)) return;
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
    const bool catalog = xt::same(rel, xyf::content::catalog);
    if (catalog && w.catalog_n + n <= xo::catalog_max) // kept, to put back when it is not official
        for (U32 i = 0; i != n; ++i) w.catalog[w.catalog_n++] = data[i];
    else if (catalog) w.catalog_n = xo::catalog_max + 1;
    if (n == xa::half_bytes) return;
    content_read_whole(a, w, rel, catalog);
}
// cs_catalog: op1_factory.json, one piece: the official one, or put back, or nothing is written.
static void catalog_piece(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    const U32 n = adopt_read(a, xc::e_read);
    if (n == ~0u) return;
    if (n) {
        if (w.catalog_n + n <= xo::catalog_max)
            for (U32 i = 0; i != n; ++i) w.catalog[w.catalog_n++] = a.piece[i];
        else w.catalog_n = xo::catalog_max + 1;
        return;
    }
    if (close_in(a) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    const bool official = w.catalog_n <= xo::catalog_max && h.update(w.catalog, w.catalog_n) && h.finish(d) &&
                          sha_equal(d.bytes, official_digest(true));
    if (!official && !catalog_put_back(w)) return adopt_fail(a, xc::e_catalog, P::s_refused);
    a.step = w.extras || w.restored_n ? cs_window : ad_closing;
}
// cs_keep's next file opened: the set's list (leg 0), then the live catalog.
static void keep_open(AdoptSlot& a) {
    if (a.leg) join(a.path, xa::live_catalog, "");
    else {
        join(a.path, xa::firmware, "/", a.target);
        join(a.path, a.path, "/content.sha256");
    }
    a.in = a.io.open(a.path, false);
    if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
}
// Both read: the saved official copies are due when the live catalog hashes to the list's line.
static void keep_compare(AdoptSlot& a, ContentSetWork& w) {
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
}
// cs_keep: the set's list (leg 0), then the live catalog: copied when it hashes to the list's line.
static void keep_piece(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    if (a.in < 0) return keep_open(a);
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
    if (close_in(a) < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    if (!a.leg++) return;
    keep_compare(a, w);
}
// cs_compare: whether it differs from official (a file changed or missing), then the plan of writes.
static void content_compare(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    xyf_core::hash::Sha256 h; // exact: the list made is the official one, or something differs
    xyf_core::hash::Digest d;
    a.differ = !h.update(reinterpret_cast<const uint8_t*>(w.text), w.text_n) || !h.finish(d) ||
               !sha_equal(d.bytes, official_digest(false));
    a.plan_n = a.plan_at = 0;
    const bool lines = w.text_n != 0;
    if (a.copy == us::adopt_found && a.live && !a.stock && a.differ) a.record = 0;
    if (a.stock && lines) a.plan[a.plan_n++] = out_version;
    if (a.stock && lines && a.live && w.restored_n) a.plan[a.plan_n++] = out_catalog;
    // the saved official copies (a stock set's too, in the official state: its catalog line is the one kept)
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
}
// cs_window: A's write window, tmp/ made (and content-official/ when the saved copies are due).
static void content_window(AdoptSlot& a) {
    save_lap(xl::p_cset_write);
    if (!adopt_window(a)) return;
    if (a.io.mkdir(xa::tmp) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    if (a.keep && a.io.mkdir(xyf::content::saved_folder) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    if (a.copy != us::adopt_uninstall_tidy) return cs_next(a);
    if (cwork().restored_n) a.step = cs_sweep, a.sub = out_catalog;
    else a.step = cs_extras, a.at = 0;
}
// cs_sweep: the next output's upload name (a cut run's replaced), opened.
static void open_output(AdoptSlot& a) {
    const CsOut o = cs_out(a);
    file_engine::upload_name(a.temp, o.n, 0x3310u + a.sub);
    if (a.io.unlink(a.temp) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    a.out = a.io.open(a.temp, true);
    if (a.out < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    a.at = 0;
    a.step = cs_write;
}
// cs_write: one chunk.
static void write_chunk(AdoptSlot& a) {
    const CsOut o = cs_out(a);
    if (a.at != o.n) {
        const U32 n = o.n - a.at > file_client::chunk ? file_client::chunk : o.n - a.at;
        if (a.io.write(a.out, o.data + a.at, n) != int(n)) return adopt_fail(a, xc::e_write, P::s_storage);
        a.at += n;
        return;
    }
    if (close_out(a) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    a.in = a.io.open(a.temp, false);
    if (a.in < 0) return adopt_fail(a, xc::e_verify, P::s_storage);
    a.sha.reset();
    a.at = 0;
    a.step = cs_back;
}
// cs_back: read back: its length and SHA-256 the expected ones.
static void read_back_output(AdoptSlot& a) {
    const CsOut o = cs_out(a);
    const U32 n = adopt_read(a, xc::e_verify);
    if (n == ~0u) return;
    if (n) {
        a.sha.update(a.piece, n);
        a.at += n;
        if (a.at > o.n) return adopt_fail(a, xc::e_verify, P::s_storage);
        return;
    }
    xyf_core::hash::Digest d, want;
    if (close_in(a) < 0 || a.at != o.n || !a.sha.finish(d) || !cs_digest(o, want) || !sha_equal(d.bytes, want.bytes))
        return adopt_fail(a, xc::e_verify, P::s_storage);
    a.step = cs_rename;
}
// cs_rename: over its place (the catalog; the list last).
static void place_output(AdoptSlot& a) {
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
    cs_next(a);
}
// cs_extras: one file that is not official content removed (another tool's: Open-XY's).
static void remove_extra(AdoptSlot& a) {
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
}
// cs_folders: a folder all of whose entries went, deepest first (never the root, nor one found empty).
static void remove_emptied_folder(AdoptSlot& a) {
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
}
void content_set_step(AdoptSlot& a) {
    switch (a.step) {
    case cs_entry: return content_entry(a);
    case cs_state: return content_state(a);
    case cs_root: return content_root(a);
    case cs_list: return content_list(a);
    case cs_open: return content_open(a);
    case cs_read: return content_read(a);
    case cs_catalog: return catalog_piece(a);
    case cs_keep: return keep_piece(a);
    case cs_compare: return content_compare(a);
    case cs_window: return content_window(a);
    case cs_sweep: return open_output(a);
    case cs_write: return write_chunk(a);
    case cs_back: return read_back_output(a);
    case cs_rename: return place_output(a);
    case cs_extras: return remove_extra(a);
    case cs_folders: return remove_emptied_folder(a);
    default: return;
    }
}
}
