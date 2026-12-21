// XY Forever USB service (usb_menu.hpp): #178: the adoption's step. Its entry's steps (ad_*, pv_*: the image hashed,
// copied and read back, the previous OS's kept files, the entry renamed in) are here, in AdoptStep's order, then their
// dispatch; the content set's steps are usb_menu_adopt_set_step.cpp's.
#include "menu/usb_menu_adopt_step.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_set_step.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_adopt_content.hpp"
namespace usb_service {
namespace us = usb_menu;
// ad_find: firmware/ID there already: not replaced.
static void find_entry(AdoptSlot& a) {
    if (!xyf_boot::catalog()) return adopt_fail(a, xc::e_list, P::s_storage); // A's library unread: nothing adopted
    join(a.path, xa::firmware, "/", a.target);
    U32 there = 0;
    if (!stat_there(a, a.path, there)) return;
    if (!there) // in A's catalog: an entry unusable (incomplete); else A's scan failed
        return catalog_index(a.target) != ~0u ? adopt_fail(a, xc::e_rename, P::s_state) :
                                                adopt_fail(a, xc::e_list, P::s_storage);
    a.step = ad_open;
}
// ad_open: the copy's source opened, its marks cleared (#417: a check's, or the previous OS's, next copy).
static void open_source(AdoptSlot& a) {
    const AdoptKind k = adopt_kind(a);
    if (k.other && (catalog_index(xa::check_ids[a.from - xa::check_previous]) == ~0u ||
                    !record_sha(xa::check_manifests[a.from - xa::check_previous], a.got)))
        return adopt_next(a, false); // #417: no such entry (or no record of its image)
    if (k.from_upgrade && catalog_index(xa::stock_id) != ~0u) return adopt_next(a, false); // OS 1.2.1 boots
    if (k.upgrade && upgrade_stock) return adopt_next(a, true); // #419: hashed already: stock 1.2.1, no entry
    a.in = a.io.open(k.check    ? xa::check_sources[a.from] :
                     k.previous ? xa::previous_sources[a.from] :
                                  xa::stock_sources[a.from],
                     false);
    join(a.path, a.folder, "/os.ldr");
    a.moved = k.previous && a.from == xa::previous_moved;
    if (a.in == -2) return adopt_next(a, false);
    if (a.in < 0) return adopt_fail(a, xc::e_read, P::s_storage);
    a.sha.reset();
    a.bytes = a.crc = a.mark_xyf = a.mark_open = a.label_n = a.label_on = 0; // #417: each copy's own marks
    a.version[0] = 0;
    a.step = ad_hash;
}
// #417: another OS than stock 1.2.1 (its name from os.version), copied as the stock entry is.
static void upgrade_hashed(AdoptSlot& a, const xyf_core::hash::Digest& d, bool stock, bool xyf) {
    uint8_t kept[32]; // the previous entry holds this image already (taken from upgrade/): no second copy
    const bool held =
        catalog_index(xa::previous_id) != ~0u && record_sha(xa::check_manifests[0], kept) && sha_equal(d.bytes, kept);
    if (stock || xyf || held) return adopt_next(a, true);
    if (!upgrade_name(a)) return;
    a.step = ad_window;
}
// The previous OS hashed.
static void previous_hashed(AdoptSlot& a, const AdoptKind& k, bool stock, bool xyf) {
    bool found = false; // #417: a stock previous-os.ldr the OS 1.2.1 entry holds is removed: we made it
    if (stock && a.from == 0 && official_121(xa::stock_id, found)) return void(a.step = pv_drop);
    // #407: the stock image or an XY Forever one is no previous OS (no entry); else its content listed
    if (stock || xyf) return adopt_next(a, true);
    if (k.from_upgrade && !upgrade_name(a)) return;
    cs_begin(a);
}
// The image hashed whole: kept, then what the job does with it.
static void image_hashed(AdoptSlot& a, const AdoptKind& k, const xyf_core::hash::Digest& d) {
    const bool stock = a.bytes == stock_bytes() && sha_equal(d.bytes, stock_sha());
    for (U32 i = 0; i != 32; ++i) a.image[i] = d.bytes[i];
    if (stock && !k.previous && a.from == 0) upgrade_stock = 1; // #419: xa::source (stock, check, upgrade jobs)
    a.image_bytes = a.bytes;
    const bool xyf = a.mark_xyf == sizeof("/yaffs2/xy-forever/") - 1;
    if (k.check) { // #417: the first that checks is the one the uninstall restores (a.from); nothing written
        if (!(k.other ? sha_equal(d.bytes, a.got) : stock)) return adopt_next(a, true);
        a.step = ad_closing;
        return;
    }
    if (k.upgrade) return upgrade_hashed(a, d, stock, xyf);
    if (!k.previous) {
        if (!stock) return adopt_next(a, true);
        a.step = ad_window;
        return;
    }
    previous_hashed(a, k, stock, xyf);
}
// ad_hash: one piece hashed (#407: the previous os.ldr's marks found).
static void hash_piece(AdoptSlot& a) {
    const AdoptKind k = adopt_kind(a);
    const U32 n = adopt_read(a, xc::e_read);
    if (n == ~0u) return;
    a.sha.update(a.piece, n);
    a.crc = xyf::crc::update(a.crc, a.piece, n);
    if (k.previous || k.upgrade) adopt_scan(a, a.piece, n);
    a.bytes += n;
    if (a.bytes > (k.other ? image_capacity : k.previous || k.upgrade ? xa::max_image : stock_bytes()))
        return k.previous || k.upgrade || k.other ? adopt_fail(a, xc::e_size, P::s_refused) : adopt_next(a, true);
    if (n) return;
    xyf_core::hash::Digest d;
    if (close_in(a) < 0 || !a.sha.finish(d)) return adopt_fail(a, xc::e_read, P::s_storage);
    image_hashed(a, k, d);
}
// pv_drop (#417): in A's write window (a cut leaves it for the next start's adoption).
static void drop_previous(AdoptSlot& a) {
    if (!adopt_window(a)) return;
    const file_client::Reply r = file_client::unlink(xa::previous_source);
    if (link_lost(a, r)) return;
    if (r.value < 0 && r.error != file_client::enoent) return adopt_fail(a, xc::e_write, P::s_storage);
    adopt_next(a, true);
}
// ad_copy: one piece copied (#419: a kept file's hashed too: its line).
static void copy_piece(AdoptSlot& a) {
    const U32 n = adopt_read(a, xc::e_read);
    if (n == ~0u) return;
    if (n) {
        const file_client::Reply w = a.out < 0 ? file_client::Reply() : file_client::write(a.out, a.piece, n);
        if (link_lost(a, w)) return;
        if (a.out >= 0 && w.value != int(n)) return adopt_fail(a, xc::e_write, P::s_storage);
        if (a.leg) a.sha.update(a.piece, n);
        a.bytes += n;
        if (!a.leg && a.bytes > a.image_bytes) return adopt_fail(a, xc::e_verify, P::s_sha);
        return;
    }
    xyf_core::hash::Digest d;
    if (close_in(a) < 0 || (a.leg && !a.sha.finish(d))) return adopt_fail(a, xc::e_read, P::s_storage);
    // #419: os.ldr is not hashed again here: its read-back (ad_back) must give the image hashed before, which
    // covers a source changed since as well as a write that landed wrong
    for (U32 i = 0; i != 32; ++i) a.got[i] = a.leg ? d.bytes[i] : a.image[i];
    if (!a.leg && a.bytes != a.image_bytes) return adopt_fail(a, xc::e_verify, P::s_sha);
    a.step = a.out < 0 ? ad_kept : ad_copy_close; // #407: a kept file only hashed: its lines
}
// ad_back: read back: the bytes copied.
static void read_back(AdoptSlot& a) {
    const U32 n = adopt_read(a, xc::e_verify);
    if (n == ~0u) return;
    if (n) {
        a.sha.update(a.piece, n);
        a.at += n;
        if (a.at > a.bytes) return adopt_fail(a, xc::e_verify, P::s_storage);
        return;
    }
    xyf_core::hash::Digest d;
    if (close_in(a) < 0 || a.at != a.bytes || !a.sha.finish(d) || !sha_equal(d.bytes, a.got))
        return adopt_fail(a, xc::e_verify, P::s_storage);
    if (a.leg) {
        a.step = ad_kept;
        return;
    }
    adopt_image_in(a, adopt_kind(a).previous);
}
// ad_kept (#407): the kept file's line in files.sha256 and, but for the catalog, in the record.
static void kept_line(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    const char* rel = w.pool + w.extra_ref[a.kept_at];
    char hex[65];
    hex_text(hex, a.got);
    if (!content_line(w.text, w.text_n, "content/", rel, a.got) ||
        (!xt::same(rel, xyf::content::catalog) &&
         !(record_put(w, w.record_n == w.extra_at ? "[\"" : ",\n[\"") && record_put(w, rel) && record_put(w, "\",\"") &&
           record_put(w, hex) && record_put(w, "\"]"))))
        return adopt_fail(a, xc::e_size, P::s_refused);
    ++a.kept_at;
    a.step = pv_file;
}
// ad_window: the image: now A's write window.
static void image_window(AdoptSlot& a) {
    if (!adopt_window(a)) return;
    a.debris = 1;
    a.step = adopt_kind(a).previous ? ad_mkdir : ad_sweep; // #407: a cut previous entry's files are written over
    a.sub = 0;
}
// ad_sweep: a cut adoption's leftovers.
static void sweep_leftover(AdoptSlot& a) {
    join(a.path, a.folder, "/", xa::names[a.sub]);
    if (a.io.unlink(a.path) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    if (++a.sub == 3) a.step = ad_rmdir;
}
// ad_rmdir: the cut adoption's folder.
static void remove_cut_folder(AdoptSlot& a) {
    if (a.io.rmdir(a.folder) != 0) return adopt_fail(a, xc::e_write, P::s_storage);
    a.step = ad_mkdir;
    a.sub = 0;
}
// ad_mkdir: xy-forever/, tmp/, firmware/, tmp/adopt-ID/ (#407: and its content/).
static void make_folder(AdoptSlot& a) {
    join(a.path, a.folder, "/content");
    const char* folders[5] = {xa::root, xa::tmp, xa::firmware, a.folder, a.path};
    uint32_t error = 0;
    const U32 code = file_client::change(0x26u, folders[a.sub], error, mounted);
    if (code != P::s_ok && error != file_client::eexist)
        return adopt_fail(a, code == P::s_link ? xc::e_link : xc::e_write, code);
    if (++a.sub == (adopt_kind(a).previous ? 5u : 4u)) a.step = ad_copy_open;
}
// ad_copy_open: os.ldr's copy opened (#407: the previous OS's moved in instead).
static void open_copy(AdoptSlot& a) {
    const AdoptKind k = adopt_kind(a);
    join(a.path, a.folder, "/os.ldr");
    if (!a.moved && a.io.unlink(a.path) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    if (k.previous && !k.from_upgrade) { // #407: moved in, not copied (no second copy, no room for one)
        if (!a.moved && a.io.rename(xa::previous_sources[a.from], a.path) < 0)
            return adopt_fail(a, a.io.lost() ? xc::e_link : xc::e_rename, P::s_storage);
        // #419: not read back: a rename moves no bytes, and these were hashed (ad_hash) where they are
        a.leg = 0;
        return adopt_image_in(a, true);
    }
    a.in = a.io.open(k.from_upgrade ? xa::source : xa::stock_sources[a.from], false); // #417: the copy found
    a.out = a.in >= 0 ? a.io.open(a.path, true) : -1;
    if (a.in < 0 || a.out < 0) return adopt_fail(a, a.in < 0 ? xc::e_read : xc::e_write, P::s_storage);
    a.sha.reset();
    a.bytes = a.leg = 0;
    a.step = ad_copy;
}
// ad_copy_close: the copy closed, then opened to be read back.
static void close_copy(AdoptSlot& a) {
    if (close_out(a) < 0) return adopt_fail(a, xc::e_write, P::s_storage);
    if (a.leg) kept_path(a, true);
    else join(a.path, a.folder, "/os.ldr");
    a.in = a.io.open(a.path, false);
    if (a.in < 0) return adopt_fail(a, xc::e_verify, P::s_storage);
    a.sha.reset();
    a.at = 0;
    a.step = ad_back;
}
// #407: the kept files copied: manifest.json, files.sha256, the folder renamed in.
static void kept_files_copied(AdoptSlot& a, ContentSetWork& w) {
    if (!adopt_list_tail(a, w)) return adopt_fail(a, xc::e_size, P::s_refused);
    a.plan_n = a.plan_at = 0;
    a.plan[a.plan_n++] = out_manifest;
    a.plan[a.plan_n++] = out_files;
    a.plan[a.plan_n++] = do_rename;
    if (adopt_kind(a).previous && a.record) { // #407: the content as found is the previous entry's, installed
        if (!record_put(w, w.record_n == w.extra_at ? "]}\n" : "\n]}\n"))
            return adopt_fail(a, xc::e_size, P::s_refused);
        a.plan[a.plan_n++] = out_record;
    }
    cs_next(a);
}
// The kept file's folders (a.path's, past the adoption's content/), made.
static bool make_kept_folders(AdoptSlot& a) {
    const U32 base = xt::length(a.folder) + 9; // past ".../content/"
    for (U32 i = base; a.path[i]; ++i) {
        if (a.path[i] != '/') continue;
        a.path[i] = 0;
        const int made = a.io.mkdir(a.path);
        a.path[i] = '/';
        if (made < 0) return false;
    }
    return true;
}
// pv_file (#407): the next kept file: its folders made, opened (one gone since the listing is left out).
static void next_kept_file(AdoptSlot& a) {
    ContentSetWork& w = cwork();
    if (a.kept_at == w.extras) return kept_files_copied(a, w);
    if (!kept_path(a, true)) return adopt_fail(a, xc::e_size, P::s_refused);
    if (!make_kept_folders(a)) return adopt_fail(a, xc::e_write, P::s_storage);
    const bool copy = xt::same(cwork().pool + cwork().extra_ref[a.kept_at], xyf::content::catalog);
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
}
// ad_rename: the entry appears whole, or not at all.
static void rename_entry(AdoptSlot& a) {
    join(a.path, xa::firmware, "/", a.target);
    if (a.io.rename(a.folder, a.path) < 0) return adopt_fail(a, xc::e_rename, P::s_storage);
    a.debris = 0;
    cs_next(a);
}
// One of the entry's steps (the steps above inline into it). Not inlined itself: adopt_step then keeps no frame, and
// the content set's steps, the deeper calls, never stack on these steps' locals.
__attribute__((noinline)) static void entry_step(AdoptSlot& a) {
    switch (a.step) {
    case ad_find: return find_entry(a);
    case ad_open: return open_source(a);
    case ad_hash: return hash_piece(a);
    case pv_drop: return drop_previous(a);
    case ad_copy: return copy_piece(a);
    case ad_back: return read_back(a);
    case ad_kept: return kept_line(a);
    case ad_window: return image_window(a);
    case ad_sweep: return sweep_leftover(a);
    case ad_rmdir: return remove_cut_folder(a);
    case ad_mkdir: return make_folder(a);
    case ad_copy_open: return open_copy(a);
    case ad_copy_close: return close_copy(a);
    case pv_file: return next_kept_file(a);
    case ad_rename: return rename_entry(a);
    default: return;
    }
}
void adopt_step(AdoptSlot& a) {
    if (a.step >= cs_entry) return content_set_step(a); // cs_entry to cs_folders; ad_closing, ad_ended: nothing
    entry_step(a);
}
}
