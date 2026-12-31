// Part of usb_menu_content.cpp. A complete stock uninstall needs ordinary files again.
// Keep every recovery blob until the boot writer has verified its partition. Each new
// inode goes through a private scratch name and a second hash before atomic publication.
// The previous OS's own files can be live only: they move into its folder first (st_keep), under a journal that
// names it both ways. Until the restore ends, a cut or failure leads back to that OS with its content.
U32 restore_short XYF_DATA = 0;
// Room for the root OS, directory entries and the content-state transaction, beside the files.
const U32 restore_reserve = stock_os_bytes + (1u << 20);
U32 restore_begin() {
    if (journal_present || recovery_pending || recovery_offer) return P::s_busy;
    const U32 code = content_start(xa::stock_id, true, false, false);
    if (code) return code;
    auto& c = cslot();
    c.restore_stock = true;
    c.once = 1; // that journal sets no default, and ends with this job
    c.job.stage = xc::st_record;
    return P::s_ok;
}

// Don't descend into symlinks. The trusted list is sorted, so repeated files in
// the same parent need only one directory check. The leaf itself is replaced by rename.
static bool restore_parents(xc::Job& j, ContentIo& io, bool create) {
    U32 last = xc::root_bytes - 1;
    for (U32 i = xc::root_bytes; j.path[i]; ++i)
        if (j.path[i] == '/') last = i;
    if (last == xc::root_bytes - 1) return true;
    if (!xc::join(j.key, "", xc::bytes(j.path), last)) return false;
    if (xt::same(j.key, j.folder)) return true;
    U32 start = xc::root_bytes;
    for (U32 i = start; i <= last; ++i) {
        if (j.path[i] != '/') continue;
        j.path[start - 1] = j.path[i] = 0;
        const int kind = pack_kind(io, j.path, j.path + start);
        j.path[start - 1] = '/';
        if (!xc::allowed(xc::Use::make_folder, j.path, false) ||
            (kind != 1 && (kind != -2 || (create && io.mkdir(j.path)))))
            return false;
        j.path[i] = '/';
        if (kind == -2 && !create) break;
        start = i + 1;
    }
    return xc::join(j.folder, j.key);
}

static __attribute__((noinline)) void restore_tick(xc::Job& j, ContentIo& io) {
    enum : U32 { list, space, mark, prepare, copy, finish };
    if (j.stage == xc::st_record) {
        xc::record_step(j, io);
        if (j.stage == xc::st_managed) j.stage = xc::st_info;
        return;
    }
    if (j.stage == xc::st_keep) return xc::keep_step(j, io);
    if (j.stage == xc::st_mark) {
        j.stage = xc::st_info;
        j.managed = false;
        j.leg = mark;
        return;
    }
    if (j.stage == xc::st_remove) { // what is left of the kept files: their empty folders
        xc::remove_step(j, io);
        if (j.stage != xc::st_copy) return;
        j.stage = xc::st_info;
        j.leg = prepare;
        j.done = 0;
        return;
    }
    if (j.leg == list) {
        const U32 result = xc::load(j, io, sr::list, j.official, j.official.capacity);
        if (result == xc::x_more || result == xc::x_failed) return;
        if (result != xc::x_done || !sha_equal(j.digest.bytes, official_digest(false)) || !xc::index_official(j) ||
            !j.official_count || j.official_catalog == ~0u)
            return xc::fail(j, xc::e_verify, 0, sr::list);
        j.leg = space;
        j.bytes = restore_reserve;
        return;
    }
    if (j.leg == space && j.index == j.official_count) {
        U32 kib, room;
        if (system_free(kib, &room)) return xc::fail(j, xc::e_read, 0, "Free space");
        // Space already occupied by this job's private copies need not be free a second time.
        const U32 staged = cslot().copies.bytes;
        if (staged > j.bytes - restore_reserve) return xc::fail(j, xc::e_size, 0, sr::list);
        const U32 needed = j.bytes - staged;
        restore_short = room >= needed ? 0u : needed - room;
        if (cslot().check_space) {
            j.stage = xc::st_done;
            return;
        }
        if (restore_short) return xc::fail(j, xc::e_size, P::s_too_large, "Free space");
        xyf::managed_asset::File old;
        if (io.stat_asset(xc::record_old, old) != 1) return xc::fail(j, xc::e_verify, 0, xc::record_old);
        j.leg = mark;
        j.total = j.bytes - restore_reserve; // done, total: the files' bytes
        j.index = j.done = 0;
        j.folder[0] = 0;
        if (j.state.kind == xc::installed && xt::same(j.state.entry, xa::previous_id) &&
            (!xyf_boot::catalog() || catalog_item(xa::previous_id))) {
            j.managed = true; // a managed record lists the factory files too: those are not kept
            j.stage = xc::st_keep;
        } else j.record_count = 0;
        return;
    }
    if (j.leg == mark || j.leg == finish) {
        const bool switching = j.leg == mark;
        if (!j.sub) {
            if (!xc::plan(j, switching)) return;
            xyf::blob::scratch_name(j.part, j.plan.length);
            if (io.unlink(j.part) < 0) return xc::fail(j, xc::e_write, 0, j.part);
        }
        if (xc::store(j, io, xc::record_path, j.plan.data, j.plan.length) == xc::x_done) {
            if (switching) { // before the first file
                const int fd = io.open(xc::restored, true);
                if (fd < 0 || io.close(fd)) return xc::fail(j, xc::e_write, 0, xc::restored);
            }
            j.stage = switching ? xc::st_remove : xc::st_done;
            j.leg = 0;
        }
        return;
    }
    auto& c = j.asset.copy;
    if (j.leg == copy) {
        if (c.stage < xyf::blob::open_readback) {
            const auto copied = stock_copy(c, io, c.temporary, true);
            if (copied == ma::more) return;
            if (copied != ma::ready) {
                io.unlink(c.temporary);
                return xc::fail(j, xc::e_verify, 0, j.path);
            }
            c.stage = xyf::blob::open_readback;
            return;
        }
        const int result = xyf::blob::advance(c, io);
        if (!result) return;
        if (result != 2 || io.publish_blob_link(c.temporary, c.target) < 0) {
            xyf::blob::abandon(c, io);
            io.unlink(c.temporary);
            return xc::fail(j, xc::e_verify, 0, j.path);
        }
        if (j.index < xo::path_count) {
            auto& copies = cslot().copies;
            copies.bytes -= copies.sizes[j.index];
            copies.sizes[j.index] = 0;
        }
        ++j.index;
        j.done += j.offset;
        j.leg = j.index == j.official_count ? finish : prepare;
        return;
    }
    const xc::Ref& f = j.official_refs[j.index];
    const auto* hex = reinterpret_cast<const char*>(j.official.data + f.hash);
    const auto use = f.hash == j.official_catalog ? xc::Use::catalog : xc::Use::install;
    if (!xc::join(j.path, xc::root, j.official.data + f.path, f.bytes) || !xc::allowed(use, j.path, false) ||
        !restore_parents(j, io, j.leg == prepare))
        return xc::fail(j, xc::e_path, 0, j.path);
    ml::blob_path(j.key, hex);
    xyf::managed_asset::File file;
    if (io.stat_asset(j.key, file)) return xc::fail(j, xc::e_read, 0, j.key);
    if (j.leg == space) {
        if (file.size > ~0u - j.bytes) return xc::fail(j, xc::e_size, 0, j.key);
        j.bytes += file.size;
        ++j.index;
        return;
    }
    const auto& copies = cslot().copies;
    const U32 staged = j.index < xo::path_count ? copies.sizes[j.index] : 0;
    if (staged) copies.name(j.part, j.index);
    else xyf::blob::scratch_name(j.part, file.size);
    uint8_t expected[32];
    if (!xt::hex_bytes(hex, 64, expected, 32) || (staged ? staged != file.size : io.unlink(j.part) < 0) ||
        !xyf::blob::begin_restore(c, j.key, j.part, j.path, expected))
        return xc::fail(j, xc::e_write, 0, j.path);
    // Read back the entire scratch file immediately before its atomic rename.
    if (staged) c.stage = xyf::blob::open_readback;
    j.offset = file.size;
    j.leg = copy;
}
