// First firmware import. Preserve the factory set as it actually exists, including edits since
// onboarding. Every live replacement has the same bytes, and each list is published atomically.
// A cut before the last rename simply runs the pass again. A missing asset stays missing.
template<class Io> static void factory_adopt_step(Job& j, Io& io) {
    if (j.leg == 0) {
        const uint32_t r = load(j, io, record_path, j.record, j.record.capacity);
        if (r == x_done) parse(j.record.data, j.record.length, j.state);
        if (r == x_done || r == x_missing) j.leg = 1;
        return;
    }
    if (j.leg == 1 || j.leg == 2) {
        const uint32_t r = load(j, io, j.leg == 1 ? original_list : saved_list, j.official, j.official.capacity);
        if (r == x_more || r == x_failed) return;
        if (r == x_missing) {
            if (j.leg == 1) ++j.leg;
            else j.stage = st_done; // no legacy set
            return;
        }
        j.original = j.leg == 1;
        if (!index_official(j)) return fail(j, e_list, 0, "factory list");
        if (j.official_catalog == ~0u) return fail(j, e_content, r_no_catalog, catalog);
        j.total = j.official_count;
        j.leg = 8;
        return;
    }
    if (j.leg == 8) {
        if (io.mkdir(saved_folder) < 0) return fail(j, e_write, 0, saved_folder);
        j.leg = 3;
        return;
    }
    if (j.index == j.official_count) {
        if (j.leg == 3) j.leg = j.original ? 4 : 5;
        const char* path = j.leg == 4 ? original_list : j.leg == 5 ? saved_list : managed_list;
        if (store(j, io, path, j.list.data, j.list.length, true) == x_done && ++j.leg == 7) j.stage = st_done;
        return;
    }
    const Ref& f = j.official_refs[j.index];
    const uint8_t* rel = j.official.data + f.path;
    const bool cat = f.hash == j.official_catalog;
    const char* path = cat && j.state.kind != official ? saved_catalog : j.path;
    if (j.leg == 3) {
        if (!join(j.path, root, rel, f.bytes) || !allowed(cat ? Use::catalog : Use::install, j.path, false))
            return fail(j, e_path, 0, "factory path");
        note(j, path);
        j.fd = io.open(path, false);
        if (j.fd == -2 && !cat && !io.lost()) {
            j.done = ++j.index;
            return;
        }
        if (j.fd < 0) return fail(j, io.lost() ? e_link : e_open, 0, path);
        j.sha.reset();
        j.leg = 4;
        return;
    }
    if (j.leg == 4) {
        const int n = io.read_hash(j.fd, j.sha);
        if (n < 0) {
            abandon(j, io);
            return fail(j, io.lost() ? e_link : e_read, 0, path);
        }
        if (!n) j.leg = 5;
        return;
    }
    if (j.leg == 5) {
        const int closed = io.close(j.fd);
        j.fd = -1;
        if (closed || !j.sha.finish(j.digest)) return fail(j, e_read, 0, path);
        uint8_t* hex = j.official.data + f.hash;
        for (uint32_t i = 0; i != 32; ++i) {
            hex[2 * i] = "0123456789abcdef"[j.digest.bytes[i] >> 4];
            hex[2 * i + 1] = "0123456789abcdef"[j.digest.bytes[i] & 15];
        }
        if (!put(j.list, hex, 67 + f.bytes) || !managed_asset::begin(j.asset, path, hex))
            return fail(j, e_size, 0, path);
        j.leg = 6;
        return;
    }
    auto& a = j.asset;
    if (j.leg == 6) {
        const auto status = managed_asset::step(a, io);
        if (status == managed_asset::more) return;
        if (status != managed_asset::ready) {
            managed_asset::abandon(a, io);
            return fail(j, io.lost() ? e_link : e_verify, 0, path);
        }
        j.leg = 7;
        return;
    }
    // The factory catalog has two names when stock is active. Keep the saved name
    // while an overlay is active, and leave the overlay's live catalog alone.
    if (j.leg == 9) {
        if (io.stage_blob_link(a.alias, a.hex)) return fail(j, io.lost() ? e_link : e_write, 0, a.alias);
        j.leg = 10;
        return;
    }
    const char* dest = cat && j.leg != 10 ? saved_catalog : path;
    bool there = a.bound && same(path, dest);
    if (!same(path, dest)) { // the saved copy, there already after a cut: never one name renamed onto another of a file
        managed_asset::File saved;
        const int absent = io.stat_asset(dest, saved);
        if (absent < 0) return fail(j, io.lost() ? e_link : e_open, 0, dest);
        there = !absent && managed_asset::same_file(saved, a.staged);
    }
    if ((there ? io.unlink(a.alias) : io.publish_blob_link(a.alias, dest)) < 0)
        return fail(j, io.lost() ? e_link : e_rename, 0, dest);
    if (j.leg == 7 && cat && !a.bound && j.state.kind == official) {
        j.leg = 9;
        return;
    }
    j.done = ++j.index;
    j.leg = 3;
}
