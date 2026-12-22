// Part of content_steps.ipp: st_copy, the target's files put in place after the removals (included in place). Each
// file in legs: its managed asset begun (0) and prepared (1), its kept name linked (2), the file in place already? (3),
// its folders (4), the alias staged (5), then published (6) or, already in place, the alias dropped (7).

// Leg 0: the entry's kept copy of the file (firmware/<target>/content/), as a managed asset (managed_asset.hpp).
static inline void copy_begin(Job& j, const Ref& f, const uint8_t* rel) {
    char* const p = j.path;
    auto& a = j.asset;
    if (!join(p, firmware, bytes(j.target), length(j.target), "/content/") || !join(p + length(p), "", rel, f.bytes) ||
        !managed_asset::begin(a, p, j.list.data + f.hash)) {
        fail(j, e_path, 0, j.target);
        return;
    }
    note(j, p);
    ++j.compared;
    j.leg = 1;
}

// Leg 1: managed_asset::step until the alias is ready (a sealed or verified blob).
template<class Io> static void copy_prepare(Job& j, Io& io) {
    auto& a = j.asset;
    const auto prepared = managed_asset::step(a, io);
    if (prepared == managed_asset::more) return;
    if (prepared != managed_asset::ready) {
        managed_asset::abandon(a, io);
        fail(j, io.lost() ? e_link : prepared == managed_asset::damaged ? e_sha256 : e_verify, 0, a.copy.source);
        return;
    }
    j.leg = a.bound ? 3 : 2;
}

// Leg 2: not bound: the alias published at the kept name.
template<class Io> static void copy_bind(Job& j, Io& io) {
    auto& a = j.asset;
    if (io.publish_blob_link(a.alias, a.copy.source) < 0) {
        fail(j, io.lost() ? e_link : e_rename, 0, a.copy.source);
        return;
    }
    j.leg = 3;
}

// Leg 3: the file in content/ already the staged one? Then only the alias goes (7); else its folders first (4).
template<class Io> static void copy_compare(Job& j, Io& io, const Ref& f, const uint8_t* rel) {
    char* const p = j.path;
    auto& a = j.asset;
    join(p, root, rel, f.bytes);
    managed_asset::File live;
    const int found = io.stat_asset(p, live);
    if (found < 0) {
        fail(j, io.lost() ? e_link : e_open, 0, p);
        return;
    }
    if (!found && managed_asset::same_file(live, a.staged)) {
        j.leg = 7;
    } else {
        j.leg = 4;
        j.cursor = 0;
    }
}

// Leg 4: make the parents shallowest first.
template<class Io> static void copy_parents(Job& j, Io& io, const Ref& f, const uint8_t* rel) {
    char* const p = j.path;
    auto& a = j.asset;
    uint32_t k = j.cursor;
    while (k < f.bytes && rel[k] != '/') ++k;
    if (k >= f.bytes) {
        j.leg = a.bound ? 6 : 5;
        return;
    }
    j.cursor = k + 1;
    bool made = true;
    for (uint32_t i = 0; made && i != k; ++i) made = j.folder[i] == char(rel[i]);
    if (made && (j.folder[k] == '/' || !j.folder[k])) return;
    join(p, root, rel, k);
    if (!allowed(Use::make_folder, p, false)) {
        fail(j, e_path, 0, p);
        return;
    }
    if (io.mkdir(p) < 0) {
        fail(j, io.lost() ? e_link : e_write, 0, p);
        return;
    }
    join(j.folder, "", rel, k);
}

// Leg 5: the first alias was consumed when the kept path was repaired.
template<class Io> static void copy_stage(Job& j, Io& io, const Ref& f) {
    auto& a = j.asset;
    if (io.stage_blob_link(a.alias, j.list.data + f.hash) != 0) {
        fail(j, io.lost() ? e_link : e_write, 0, a.alias);
        return;
    }
    j.leg = 6;
}

// Legs 6 and 7: the link published at the file's path (6), or a bound asset's spare alias removed (7); then the next
// file.
template<class Io> static void copy_place(Job& j, Io& io, const Ref& f, const uint8_t* rel) {
    char* const p = j.path;
    auto& a = j.asset;
    if (j.leg == 6) {
        join(p, root, rel, f.bytes);
        if (!allowed(Use::install, p, false)) {
            fail(j, e_path, 0, p);
            return;
        }
        if (io.publish_blob_link(a.alias, p) < 0) {
            fail(j, io.lost() ? e_link : e_rename, 0, p);
            return;
        }
        ++j.written;
    } else if (a.bound && io.unlink(a.alias) < 0) {
        fail(j, io.lost() ? e_link : e_write, 0, a.alias);
        return;
    }
    ++j.index;
    ++j.done;
    j.leg = 0;
}

// st_copy: each target file in turn, then the catalog.
template<class Io> static void copy_step(Job& j, Io& io) {
    while (!j.leg && j.managed && j.index != j.list_count && j.list_refs[j.index].path >= j.overlay_bytes &&
           unchanged(j, j.list_refs[j.index])) {
        ++j.index;
        ++j.done;
    }
    if (j.index == j.list_count) {
        j.stage = st_catalog;
        j.leg = 0;
        note(j, catalog);
        return;
    }
    const Ref& f = j.list_refs[j.index];
    const uint8_t* rel = j.list.data + f.path;
    if (j.managed && f.path >= j.overlay_bytes && (!j.leg || j.leg >= 8))
        return factory_asset(j, io, j.list.data + f.hash, rel, f.bytes);
    switch (j.leg) {
    case 0: copy_begin(j, f, rel); return;
    case 1: copy_prepare(j, io); return;
    case 2: copy_bind(j, io); return;
    case 3: copy_compare(j, io, f, rel); return;
    case 4: copy_parents(j, io, f, rel); return;
    case 5: copy_stage(j, io, f); return;
    default: copy_place(j, io, f, rel); return;
    }
}
