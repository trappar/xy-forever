// XY Forever USB service (usb_menu.hpp): #178: the adoption's step.
#include "menu/usb_menu_adopt_step.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_adopt_content.hpp"
namespace usb_service {
void adopt_step(AdoptSlot& a) {
    namespace us = usb_menu;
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
            (!xt::same(rel, xyf::content::catalog) &&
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
        const U32 base = xt::length(a.folder) + 9; // past ".../content/"
        for (U32 i = base; a.path[i]; ++i) {
            if (a.path[i] != '/') continue;
            a.path[i] = 0;
            const int made = a.io.mkdir(a.path);
            a.path[i] = '/';
            if (made < 0) return adopt_fail(a, xc::e_write, P::s_storage);
        }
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
        const bool own = st.kind == xyf::content::installed && xt::same(st.entry, xa::previous_id);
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
        if (found && !xt::same(name, "content")) return;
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
        const bool catalog = xt::same(rel, xyf::content::catalog);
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
}
