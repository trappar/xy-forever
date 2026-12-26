// Part of usb_menu_content.cpp. What an uninstall could restore, by names and sizes alone, so the Uninstall page says it
// at once: read-only, no write window, nothing hashed but the factory list. The whole check (usb_menu_recovery.ipp)
// still runs after the owner confirms and before anything changes. It has the last word, so its result is never set here.
StockLook stock_look XYF_DATA = {};
bool look_begin() { // false: an unfinished switch is in the way, as for the whole check, which says so
    if (journal_present || recovery_pending || recovery_offer) return false;
    ContentSlot& c = cslot();
    if (!content_job(c, "opxy-121")) return false;
    c.io.link = 0;
    c.id = ++job_counter;
    c.started_ms = c.ended_ms = now();
    c.longest_ms = 0;
    c.stage = cs_ended; // never pumped: the uninstall job steps it
    c.verify_stock = c.restore_stock = c.check_space = false;
    stock_look = StockLook();
    restore_short = 0;
    return true;
}
void look_stop() { xc::abandon(cslot().job, cslot().io); }
// The bytes of factory file f: its blob's, else those of a source the whole check could make it from. False: none.
static bool look_file(xc::Job& j, ContentIo& io, const xc::Ref& f, U32& bytes) {
    const auto* const hex = reinterpret_cast<const char*>(j.official.data + f.hash);
    xyf::managed_asset::File file;
    xc::join(j.path, xc::root, j.official.data + f.path, f.bytes);
    if (!restore_parents(j, io, false)) stock_look.linked = true; // no restore through it
    ml::blob_path(j.key, hex);
    bool found = !io.stat_asset(j.key, file);
    if (!found && !io.lost()) {
        xc::join(j.path, xc::root, j.official.data + f.path, f.bytes);
        found = recovery_live_path(j, io) && !io.stat_asset(j.path, file);
        if (!found && !io.lost() && f.hash == j.official_catalog) found = !io.stat_asset(xc::saved_catalog, file);
    }
    bytes = found ? file.size : 0;
    return found;
}
static U32 look_tick(xc::Job& j, ContentIo& io) {
    enum : U32 { os, list, files };
    xyf::managed_asset::File file;
    if (j.leg == os) {
        if (recovery_os_path(j)) {
            stock_look.os = !io.stat_asset(j.path, file) && file.size == stock_bytes();
            ++j.source;
            if (!stock_look.os) return xc::x_more;
        }
        j.leg = list;
        return xc::x_more;
    }
    if (j.leg == list) {
        const U32 r = recovery_list(j, io);
        if (r == xc::x_done) j.leg = files;
        return r == xc::x_missing ? U32(xc::x_done) : r == xc::x_done ? U32(xc::x_more) : r;
    }
    if (j.index != j.official_count) {
        U32 bytes = 0;
        if (!look_file(j, io, j.official_refs[j.index], bytes)) return xc::x_done; // incomplete
        if (bytes > ~0u - restore_reserve - j.bytes) stock_look.unsure = true;
        else j.bytes += bytes;
        ++j.index;
        return xc::x_more;
    }
    stock_look.content = true;
    // The list has no sizes, but their sum is known. Which file is wrong, and whether another source has it right, only
    // the whole check can say.
    if (j.bytes != official_bytes()) stock_look.unsure = true;
    if (stock_look.unsure) return xc::x_done;
    U32 kib, room;
    if (stock_look.linked || system_free(kib, &room)) return xc::x_failed;
    const U32 need = j.bytes + restore_reserve;
    restore_short = stock_look.os && room < need ? need - room : 0u;
    return xc::x_done;
}
// Steps for a slice. x_done: stock_look has the answer; x_failed: the storage can't be read, or a folder is a link.
U32 look_step() {
    ContentSlot& c = cslot();
    const U32 start = now();
    U32 r;
    do {
        ++c.job.steps;
        r = look_tick(c.job, c.io);
        if (c.io.lost()) r = xc::x_failed;
    } while (r == xc::x_more && now() - start < recovery_slice_ms);
    if (r == xc::x_more) return r;
    look_stop();
    c.job.stage = r == xc::x_done ? xc::st_done : xc::st_failed;
    c.ended_ms = now();
    return r;
}
