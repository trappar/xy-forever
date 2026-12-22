// Part of content_job.hpp: the switch's steps, one per stage, in the order step() runs them (included in place, inside
// xyf::content). Each sends at most one file request; the stage, leg and index carry the rest to the next call.

// st_info: the target: an assembled mod set?
template<class Io> static void info_step(Job& j, Io& io) {
    char* const p = j.path;
    if (!join(p, firmware, bytes(j.target), length(j.target), "/manifest.json")) {
        fail(j, e_path, 0, j.target);
        return;
    }
    const uint32_t r = load(j, io, p, j.plan, xyf_core::json::document_bytes);
    if (r == x_more || r == x_failed) return;
    if (r == x_missing) {
        fail(j, e_open, 0, p);
        return;
    }
    store::Info info;
    // list is not populated until st_target. This job owns it; no GC/report
    // workspace is borrowed, and the raw source/digest stay untouched.
    package_record::Workspace& work = *reinterpret_cast<package_record::Workspace*>(j.list.data);
    const xyf_core::json::Status status =
        package_record::parse(reinterpret_cast<const char*>(j.plan.data), j.plan.length, work);
    if (status != xyf_core::json::ok || work.manifest.status != manifest::ok ||
        work.manifest.type != manifest::type_firmware) {
        fail(j, e_info, status ? 0x100u + status : work.manifest.status, p);
        return;
    }
    manifest::legacy_info(work.manifest, info);
    if (store::unmanaged(info)) {
        j.stage = st_done;
        return;
    }
    j.factory = info.kind == store::kind_official && info.has_content;
    j.mods = !j.factory && (info.has_generation || info.has_content);
    j.stage = st_record;
    note(j, "record");
}

// st_record: what content/ matches now, and what XY Forever installed.
template<class Io> static void record_step(Job& j, Io& io) {
    const uint32_t r = load(j, io, j.leg ? record_old : record_path, j.record, j.record.capacity);
    if (r == x_more || r == x_failed) return;
    if (r == x_missing && !j.leg) {
        j.leg = 1;
        return;
    }   // no record: its .old (a cut record write)?
    if (r == x_missing) {
        j.record.length = 0;
        j.state.kind = official;
        j.state.entry[0] = 0;
    } else parse(j.record.data, j.record.length, j.state);
    if (r == x_done && j.leg) j.state.kind = switching;     // only the .old: needs repair
    j.leg = 0;
    if (!index_record(j)) {
        fail(j, e_size, 0, record_path);
        return;
    }
    j.stage = st_managed;
    note(j, j.state.kind == official ? "official" : "saved official list");
}

// st_live: the official state: the live catalog's SHA-256.
template<class Io> static void live_step(Job& j, Io& io) {
    char* const p = j.path;
    if (!join(p, root, bytes(catalog), length(catalog))) {
        fail(j, e_path, 0, catalog);
        return;
    }
    const uint32_t r = load(j, io, p, j.file, j.file.capacity);
    if (r == x_more || r == x_failed) return;
    if (r == x_missing) {
        fail(j, e_content, r_not_official, "no op1_factory.json");
        return;
    }
    for (uint32_t i = 0; i != 32; ++i) j.live[i] = j.digest.bytes[i];
    j.candidate = 0;
    j.stage = st_candidate;
}

// st_candidate: ... is the catalog line of a stock entry's list.
template<class Io> static void candidate_step(Job& j, Io& io) {
    char* const p = j.path;
    if (j.candidate == j.candidate_count) {
        if (!j.lined) {
            fail(j, e_content, r_not_official, "no stock content set");
            return;
        }
        j.stage = st_source; // no list names this catalog: the next source
        return;
    }
    if (!join(p, firmware, bytes(j.candidates[j.candidate]), length(j.candidates[j.candidate]), "/content.sha256")) {
        ++j.candidate;
        return;
    }
    const uint32_t r = load(j, io, p, j.official, j.official.capacity);
    if (r == x_more || r == x_failed) return;
    if (r == x_done && index_official(j) && j.official_catalog != ~0u) {
        j.lined = 1;
        if (hash_equal(j.official.data + j.official_catalog, j.live)) {
            j.stage = st_target;
            note(j, "files.sha256");
            return;
        }
    }
    ++j.candidate;
}

// st_source: the saved official copy, else the live catalog put back: its bytes and SHA-256.
template<class Io> static void source_step(Job& j, Io& io) {
    char* const p = j.path;
    if (j.source == 2) {
        fail(j, e_content, r_catalog, "op1_factory.json changed");
        return;
    }
    if (j.source == 0) {
        const uint32_t r = load(j, io, saved_catalog, j.file, j.file.capacity);
        if (r == x_more || r == x_failed) return;
        j.source = 1; // the saved copy matched next; none saved: the live one put back
        if (r == x_missing) return;
        for (uint32_t i = 0; i != 32; ++i) j.live[i] = j.digest.bytes[i];
        j.candidate = 0;
        j.stage = st_candidate;
        return;
    }
    if (j.leg == 0) { // the live catalog again (the saved copy took its place)
        if (!join(p, root, bytes(catalog), length(catalog))) {
            fail(j, e_path, 0, catalog);
            return;
        }
        const uint32_t r = load(j, io, p, j.file, j.file.capacity);
        if (r == x_more || r == x_failed) return;
        if (r == x_missing) {
            fail(j, e_content, r_not_official, "no op1_factory.json");
            return;
        }
        j.leg = 1;
        return;
    }
    j.leg = 0;
    j.source = 2;
    j.file.length = io.put_back(j.file.data, j.file.length);
    if (!j.file.length) return; // cannot be: refused at the next step
    j.sha.reset();
    j.sha.update(j.file.data, j.file.length);
    j.sha.finish(j.digest);
    for (uint32_t i = 0; i != 32; ++i) j.live[i] = j.digest.bytes[i];
    j.candidate = 0;
    j.stage = st_candidate;
}

// st_saved_list: the same copies saved already? (then nothing to write)
template<class Io> static void saved_list_step(Job& j, Io& io) {
    const uint32_t r = load(j, io, saved_list, j.plan, j.plan.capacity);
    if (r == x_more || r == x_failed) return;
    j.leg = 0;
    j.stage = st_save;
    if (r == x_done && j.plan.length == j.official.length) {
        uint32_t d = 0;
        for (uint32_t i = 0; i != j.plan.length; ++i) d |= j.plan.data[i] ^ j.official.data[i];
        if (!d) j.stage = st_saved_catalog;
    }
}

// st_saved_catalog: and the catalog saved with it.
template<class Io> static void saved_catalog_step(Job& j, Io& io) {
    const uint32_t r = load(j, io, saved_catalog, j.plan, j.plan.capacity);
    if (r == x_more || r == x_failed) return;
    j.leg = 0;
    j.stage = r == x_done && hash_equal(j.official.data + j.official_catalog, j.digest.bytes) ? st_mark : st_save;
}

// st_save: before the first change: the official list and catalog.
template<class Io> static void save_step(Job& j, Io& io) {
    if (j.leg == 0) {
        if (!allowed(Use::saved, saved_folder, false)) {
            fail(j, e_path, 0, saved_folder);
            return;
        }
        if (io.mkdir(saved_folder) < 0) {
            fail(j, io.lost() ? e_link : e_write, 0, saved_folder);
            return;
        }
        j.leg = 1;
        return;
    }
    if (j.leg == 1) {
        if (!allowed(Use::saved, saved_list, false)) {
            fail(j, e_path, 0, saved_list);
            return;
        }
        if (store(j, io, saved_list, j.official.data, j.official.length) == x_done) j.leg = 2;
        return;
    }
    if (!allowed(Use::saved, saved_catalog, false)) {
        fail(j, e_path, 0, saved_catalog);
        return;
    }
    if (store(j, io, saved_catalog, j.file.data, j.file.length) == x_done) {
        j.stage = st_mark;
        j.leg = 0;
    }
}

// st_load_saved: not the official state: the list saved before.
template<class Io> static void load_saved_step(Job& j, Io& io) {
    const uint32_t r = load(j, io, saved_list, j.official, j.official.capacity);
    if (r == x_more || r == x_failed) return;
    if (r == x_missing || !index_official(j) || j.official_catalog == ~0u) {
        fail(j, e_content, r_no_saved, "no saved official list");
        return;
    }
    j.stage = st_target;
    note(j, "files.sha256");
}

// st_target: what the target installs (refusals before any change).
template<class Io> static void target_step(Job& j, Io& io) {
    char* const p = j.path;
    if (j.factory) {
        if (!factory_target(j, io)) return;
    } else if (j.mods) {
        if (!join(p, firmware, bytes(j.target), length(j.target), "/files.sha256")) {
            fail(j, e_path, 0, j.target);
            return;
        }
        const uint32_t r = load(j, io, p, j.list, j.list.capacity);
        if (r == x_more || r == x_failed) return;
        if (r == x_missing) {
            fail(j, e_open, 0, p);
            return;
        }
        if (!index_target(j)) return;
        if (j.managed && !overlay_base(j)) return fail(j, e_list, 0, "factory overlay");
    } else {
        j.list_count = 0;
        j.list.length = 0;
        for (uint32_t i = 0; i != 64; ++i) j.target_catalog[i] = j.official.data[j.official_catalog + i];
    }
    if (j.managed && !include_previous(j)) return fail(j, e_size, 0, record_path);
    j.total = j.list_count + 1;
    for (uint32_t i = 0; i != j.record_count; ++i)
        if (removable(j, i)) ++j.total;
    j.leg = j.index = 0;
    j.stage = j.state.kind == official && !j.managed ? st_saved_list :            // the official copies saved first
                  j.state.kind == installed && !order(bytes(j.state.entry), length(j.state.entry),
                                                      bytes(previous_entry), length(previous_entry)) ?
                                                       st_keep :
                                                       st_mark;
    note(j, "switching");
}

// st_keep: the previous entry's files, in content/ only, moved into its folder before any change.
template<class Io> static void keep_step(Job& j, Io& io) {
    char* const p = j.path;
    if (j.index == j.record_count) {
        j.stage = st_mark;
        j.index = 0;
        return;
    }
    const Ref& f = j.record_refs[j.index];
    const uint8_t* rel = j.record.data + f.path;
    managed_asset::File file;
    if (j.managed && official_file(j, rel, f.bytes)) {
        ++j.index;
        return;
    }
    if (!join(p, root, rel, f.bytes) || !allowed(Use::remove_file, p, false) ||
        !join(j.folder, firmware, bytes(previous_entry), length(previous_entry), "/content/") ||
        !join(j.folder + length(j.folder), "", rel, f.bytes)) {
        fail(j, e_path, 0, p);
        return;
    }
    const int kept = io.stat_asset(j.folder, file); // there already (a switch back linked it), else moved there
    if (kept < 0 || (kept && io.rename(p, j.folder) < 0 && io.stat_asset(p, file) != 1)) {
        fail(j, io.lost() ? e_link : e_rename, 0, p); // still in content/ only: nothing changed
        return;
    }
    ++j.index;
}

// st_mark: the record says "switching" from here on.
template<class Io> static void mark_step(Job& j, Io& io) {
    if (j.leg == 0) {
        if (!plan(j, true)) return;
        static const char temporary[] = "/yaffs2/xy-forever/tmp";
        if (io.mkdir(temporary) < 0) {
            fail(j, io.lost() ? e_link : e_write, 0, temporary);
            return;
        }
        j.leg = 1;
        return;
    }
    if (j.leg == 2) { // what a cut in 0.5.0's replacement left: read only while there is no record
        if (io.unlink(record_old) < 0) return fail(j, io.lost() ? e_link : e_write, 0, record_old);
        j.stage = st_remove;
        j.index = 0;
        j.leg = 0;
        return;
    }
    if (!allowed(Use::record, record_path, false)) {
        fail(j, e_path, 0, record_path);
        return;
    }
    if (store(j, io, record_path, j.plan.data, j.plan.length) == x_done) j.leg = 2;
}

// st_remove, legs 0 and 1: a previous file the target does not carry, then its .part.
template<class Io> static void remove_file(Job& j, Io& io, const Ref& f, const uint8_t* rel) {
    char* const p = j.path;
    join(p, root, rel, f.bytes, j.leg ? ".part" : "");
    if (j.leg == 0) note(j, p);
    if (!allowed(Use::remove_file, p, false)) {
        fail(j, e_path, 0, p);
        return;
    }
    const int u = io.unlink(p);
    if (u < 0) {
        fail(j, io.lost() ? e_link : e_write, 0, p);
        return;
    }
    if (u == 0 && j.leg == 0) ++j.removed;
    if (++j.leg == 2) {
        j.cursor = f.bytes;
        while (j.cursor && rel[j.cursor - 1] != '/') --j.cursor;
        if (j.cursor) --j.cursor;
    }
}

// st_remove, leg 2: the folders left empty, deepest first, never an official one.
template<class Io> static void remove_folders(Job& j, Io& io, const uint8_t* rel) {
    char* const p = j.path;
    bool next = !j.cursor || (!j.managed && official_folder(j, rel, j.cursor)) || !join(p, root, rel, j.cursor) ||
                !allowed(Use::remove_folder, p, false);
    if (!next) {
        const int d = io.rmdir(p);
        if (d < 0) {
            fail(j, io.lost() ? e_link : e_write, 0, p);
            return;
        }   // a repeat retries it
        if (d == 0) {
            while (j.cursor && rel[j.cursor - 1] != '/') --j.cursor;
            if (j.cursor) --j.cursor;
        } else next = true;
    }
    if (next || !j.cursor) {
        ++j.done;
        ++j.index;
        j.leg = 0;
    }
}

// st_remove: the previous files the target does not carry.
template<class Io> static void remove_step(Job& j, Io& io) {
    while (j.index != j.record_count && j.leg == 0 && !removable(j, j.index)) ++j.index;
    if (j.index == j.record_count) {
        j.stage = st_copy;
        j.index = 0;
        j.leg = 0;
        j.cursor = 0;
        j.folder[0] = 0;
        return;
    }
    const Ref& f = j.record_refs[j.index];
    const uint8_t* rel = j.record.data + f.path;
    if (j.managed && j.leg != 2) {
        // A replacement made by the owner is no longer our alias. Keep it, including on
        // replay. Older packagers' independent .part files are not ours either.
        if (j.leg == 0 && j.replace_all) {
            j.leg = 1;
            return;
        } else if (j.leg == 0 && f.hash) {
            managed_asset::ml::blob_path(j.path, reinterpret_cast<const char*>(j.record.data + f.hash));
            const int r = io.stat_asset(j.path, j.asset.kept);
            if (r < 0) return fail(j, io.lost() ? e_link : e_open, 0, j.path);
            if (!r) {
                j.leg = 1;
                return;
            }
        } else if (j.leg == 1) {
            join(j.path, root, rel, f.bytes);
            managed_asset::File live;
            const int r = io.stat_asset(j.path, live);
            if (r < 0) return fail(j, io.lost() ? e_link : e_open, 0, j.path);
            if (!r && (j.replace_all || managed_asset::same_file(live, j.asset.kept))) {
                j.leg = 3;
                return;
            }
        } else if (j.leg == 3) {
            if (io.unlink(j.path) < 0) return fail(j, io.lost() ? e_link : e_write, 0, j.path);
            ++j.removed;
            j.leg = 2;
            j.cursor = f.bytes;
            while (j.cursor && rel[j.cursor - 1] != '/') --j.cursor;
            if (j.cursor) --j.cursor;
            return;
        }
        j.leg = 0;
        ++j.index;
        ++j.done;
    } else if (j.leg < 2) remove_file(j, io, f, rel);
    else remove_folders(j, io, rel);
}

#include "content_assets.ipp" // st_copy: copy_step

// st_catalog: the catalog last (a stock target: the saved official one).
template<class Io> static void catalog_step(Job& j, Io& io) {
    char* const p = j.path;
    // Factory catalogs are sealed assets too. The catalog must be published last.
    if (j.managed && j.factory) {
        if (j.leg != 4) {
            factory_asset(j, io, j.target_catalog, bytes(catalog), length(catalog));
            if (!j.leg && j.stage == st_catalog) j.stage = st_final;
            return;
        }
        join(p, root, bytes(catalog), length(catalog));
        if (!allowed(Use::catalog, p, false)) return fail(j, e_path, 0, p);
        if (io.publish_blob_link(j.asset.alias, p) < 0) return fail(j, io.lost() ? e_link : e_rename, 0, p);
        ++j.done;
        ++j.written;
        j.leg = 0;
        j.stage = st_final;
        return;
    }
    if (j.managed && j.leg == 0) {
        join(p, root, bytes(catalog), length(catalog));
        const uint32_t r = load(j, io, p, j.file, j.file.capacity);
        if (r == x_more || r == x_failed) return;
        if (r == x_done && hash_equal(j.target_catalog, j.digest.bytes)) {
            ++j.done;
            j.stage = st_final;
            return;
        }
        j.leg = 2;
        return;
    }
    if (j.leg != 1) {
        const char* source = saved_catalog;
        if (j.factory) {
            managed_asset::ml::blob_path(p, reinterpret_cast<const char*>(j.target_catalog));
            source = p;
        }
        if (j.mods) {
            if (!join(p, firmware, bytes(j.target), length(j.target), "/content/op1_factory.json")) {
                fail(j, e_path, 0, j.target);
                return;
            }
            source = p;
        }
        const uint32_t r = load(j, io, source, j.file, j.file.capacity);
        if (r == x_more || r == x_failed) return;
        if (r == x_missing) {
            fail(j, e_open, 0, source);
            return;
        }
        if (!hash_equal(j.target_catalog, j.digest.bytes)) {
            fail(j, e_sha256, 0, source);
            return;
        }
        j.leg = 1;
        return;
    }
    join(p, root, bytes(catalog), length(catalog));
    if (!allowed(Use::catalog, p, false)) {
        fail(j, e_path, 0, p);
        return;
    }
    if (store(j, io, p, j.file.data, j.file.length) == x_done) {
        ++j.done;
        ++j.written;
        j.bytes += j.file.length;
        j.stage = st_final;
        j.leg = 0;
        note(j, "record");
    }
}

// st_final: the record for the target, last.
template<class Io> static void final_step(Job& j, Io& io) {
    if (j.leg == 0) {
        if (j.replace_all && io.unlink(restored) < 0) return fail(j, io.lost() ? e_link : e_write, 0, restored);
        if (plan(j, false)) j.leg = 1;
        return;
    }
    if (!allowed(Use::record, record_path, false)) {
        fail(j, e_path, 0, record_path);
        return;
    }
    if (store(j, io, record_path, j.plan.data, j.plan.length) == x_done) {
        j.stage = st_done;
        note(j, j.target);
    }
}
