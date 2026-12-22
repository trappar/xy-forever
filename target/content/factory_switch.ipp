// The migrated 1.2.1 list is the base layer of Open-XY builds. A firmware imported
// from a package instead brings a complete content.sha256 of its own.
template<class Io> static void managed_step(Job& j, Io& io) {
    if (!j.leg) {
        managed_asset::File file;
        const int r = io.stat_asset(restored, file);
        if (r < 0) return fail(j, io.lost() ? e_link : e_open, 0, restored);
        j.replace_all = !r;
        j.leg = 1;
        return;
    }
    const uint32_t r = load(j, io, managed_list, j.official, j.official.capacity);
    if (r == x_more || r == x_failed) return;
    j.leg = 0;
    if (r == x_missing && !j.factory) {
        j.stage = j.state.kind == official ? st_live : st_load_saved;
        return;
    }
    j.managed = true;
    j.factory = !j.mods;
    if (r == x_done && (!index_official(j) || j.official_catalog == ~0u)) return fail(j, e_list, 0, managed_list);
    j.stage = st_target;
}

// Before migration, the active record listed only the overlay. Include the underlying factory files
// in the first transition so files missing in the new release are removed and recorded for replay.
static inline bool include_previous(Job& j) {
    if ((j.state.kind == switching && !j.replace_all) || !j.official_count) return true;
    for (uint32_t i = 0; i < j.record_count; ++i) {
        const Ref& f = j.record_refs[i];
        if (official_file(j, j.record.data + f.path, f.bytes)) return true;
    }
    const uint32_t at = j.record.length;
    if (!put(j.record, j.official.data, j.official.length)) return false;
    for (uint32_t i = 0; i < j.official_count; ++i) {
        const Ref& f = j.official_refs[i];
        if (f.hash == j.official_catalog) continue;
        if (j.record_count == max_files) return false;
        j.record_refs[j.record_count++] = {at + f.path, f.bytes, at + f.hash};
    }
    return true;
}

// Append the baseline to an overlay's list. Merge the two sorted indexes backwards in place.
// The byte offset distinguishes files kept under an entry from factory blobs.
static inline bool overlay_base(Job& j) {
    j.overlay_bytes = j.list.length;
    if (!put(j.list, j.official.data, j.official.length) || j.official_count + j.list_count > max_files + 1)
        return false;
    uint32_t i = j.list_count, k = j.official_count;
    j.list_count += j.official_count - 1;
    uint32_t n = j.list_count;
    while (k) {
        const Ref& f = j.official_refs[--k];
        if (f.hash == j.official_catalog) continue;
        if (!rule(j, Use::install, j.official.data + f.path, f.bytes, false)) return false;
        while (i && compare_ref(j.list, j.list_refs[i - 1], j.official.data + f.path, f.bytes) > 0)
            j.list_refs[--n] = j.list_refs[--i];
        j.list_refs[--n] = {j.overlay_bytes + f.path, f.bytes, j.overlay_bytes + f.hash};
    }
    return true;
}

template<class Io> static bool factory_target(Job& j, Io& io) {
    if (!join(j.path, firmware, bytes(j.target), length(j.target), "/content.sha256")) {
        fail(j, e_path, 0, j.target);
        return false;
    }
    const uint32_t r = load(j, io, j.path, j.list, j.list.capacity);
    if (r == x_more || r == x_failed) return false;
    if (r == x_missing || !index_target(j)) {
        if (r == x_missing) fail(j, e_open, 0, j.path);
        return false;
    }
    return true;
}

// The record of a finished switch has this path with this SHA-256: the switch before linked it. Then one look at the
// live name is enough: there and sealed, it is that link (an owner's own file is writable). Its blob is not looked up:
// yaffs finds a name by walking its folder and, after a start, reads the details of every file it passes; the blob
// folder holds thousands. Not when the entry installed is installed again, nor from a record left "switching".
static inline bool unchanged(Job& j, const Ref& f) {
    if (j.state.kind != installed || j.replace_all ||
        !order(bytes(j.state.entry), length(j.state.entry), bytes(j.target), length(j.target)))
        return false;
    for (uint32_t i = 0; i != j.record_count; ++i) { // written in the lists' order: found where the last one was
        if (++j.same_at >= j.record_count) j.same_at = 0;
        const Ref& r = j.record_refs[j.same_at];
        if (order(j.record.data + r.path, r.bytes, j.list.data + f.path, f.bytes)) continue;
        return r.hash && !order(j.record.data + r.hash, 64, j.list.data + f.hash, 64);
    }
    return false;
}

// Unlike an overlay file, a factory asset has no other kept name. Compare its sealed blob
// directly to the live inode. Equal files require no scratch link, rename, unlink or data IO.
// If they differ, validate the staged link before replacing any live name of ours.
template<class Io> static void factory_asset(Job& j, Io& io, const uint8_t* hex, const uint8_t* rel, uint32_t size) {
    auto& a = j.asset;
    if (j.leg == 14) { // unchanged: the live name alone
        join(j.path, root, rel, size);
        managed_asset::File live;
        const int r = io.stat_asset(j.path, live);
        if (r < 0) return fail(j, io.lost() ? e_link : e_open, 0, j.path);
        j.leg = 15; // missing, or writable: compared with its blob, as a changed one
        if (r || !live.sealed) return;
        ++j.compared;
        ++j.index;
        ++j.done;
        j.leg = 0;
        return;
    }
    if (!j.leg || j.leg == 15) {
        ++j.compared;
        managed_asset::ml::blob_path(j.path, reinterpret_cast<const char*>(hex));
        if (io.stat_asset(j.path, a.kept) != 0) return fail(j, io.lost() ? e_link : e_open, 0, j.path);
        j.leg = 8;
        return;
    }
    if (j.leg == 8) {
        join(j.path, root, rel, size);
        note(j, j.path);
        managed_asset::File live;
        const int r = io.stat_asset(j.path, live);
        if (r < 0) return fail(j, io.lost() ? e_link : e_open, 0, j.path);
        // Another version's file is a sealed alias. After adoption a writable one is the owner's replacement: it stays,
        // as in a removal. The catalog (st_catalog) always follows the firmware.
        const bool owners = !r && !live.sealed && !j.replace_all && j.official_count && j.stage == st_copy;
        if (owners || (!r && managed_asset::same_file(a.kept, live))) {
            ++j.index;
            ++j.done;
            j.leg = 0;
            return;
        }
        managed_asset::ml::temporary(a.alias, a.kept.size);
        j.leg = 9;
        return;
    }
    if (j.leg == 9) {
        if (io.unlink(a.alias) < 0) return fail(j, io.lost() ? e_link : e_write, 0, a.alias);
        j.leg = 10;
        return;
    }
    if (j.leg == 10) {
        if (io.stage_blob_link(a.alias, hex) != 0) return fail(j, io.lost() ? e_link : e_write, 0, a.alias);
        j.leg = 11;
        return;
    }
    if (j.leg == 11) {
        j.fd = io.open(a.alias, false);
        if (j.fd < 0) return fail(j, io.lost() ? e_link : e_open, 0, a.alias);
        j.sha.reset();
        j.leg = 12;
        return;
    }
    if (j.leg == 12) {
        const int n = io.read_hash(j.fd, j.sha);
        if (n < 0) {
            abandon(j, io);
            return fail(j, io.lost() ? e_link : e_read, 0, a.alias);
        }
        if (!n) j.leg = 13;
        return;
    }
    const int closed = io.close(j.fd);
    j.fd = -1;
    if (closed || !j.sha.finish(j.digest) || !hash_equal(hex, j.digest.bytes))
        return fail(j, io.lost() ? e_link : e_verify, 0, a.alias);
    a.bound = true;
    j.cursor = 0;
    j.leg = 4;
}
