#ifndef XYF_CONTENT_PRUNE_HPP
#define XYF_CONTENT_PRUNE_HPP
#include "content/content_job.hpp"
#include "content/blob_gc.hpp"

namespace xyf { namespace content {
// Before foreground collection drops an unreferenced hash name, remove its managed live alias.
// Use the lower part of the idle content slot, disjoint from the collector's sorted hash index.
constexpr uint32_t prune_bytes = 3 * text_capacity + 2 * max_files * sizeof(Ref);
static inline void prune_begin(Job& j, uint8_t* work) {
    j.official = {work, text_capacity, 0};
    j.record = {work + text_capacity, text_capacity, 0};
    j.file = {work + 2 * text_capacity, text_capacity, 0};
    j.official_refs = reinterpret_cast<Ref*>(work + 3 * text_capacity);
    j.record_refs = j.official_refs + max_files;
    j.index = j.leg = j.sub = j.record_count = 0;
    j.stage = st_info;
    j.fd = -1;
    j.state.kind = official;
}
// 0 more, 1 ready to collect, -1 IO failure. No journal can be pending. Never remove
// independent files (including user replacements) or names outside the two recorded lists.
template<class Io> static int prune_step(Job& j, blob::Collect& g, Io& io) {
    if (j.leg < 2) {
        Text& t = j.leg ? j.record : j.official;
        const uint32_t r = load(j, io, j.leg ? record_path : managed_list, t, t.capacity);
        if (r == x_more) return 0;
        if (r == x_failed) return -1;
        if (!j.leg) {
            if (r == x_missing) j.official_count = 0;
            else if (!index_official(j)) return -1;
        } else if (r == x_done) {
            parse(t.data, t.length, j.state);
            if (j.state.kind == switching || !index_record(j)) return -1;
        }
        ++j.leg;
        if (j.leg == 2 && j.state.kind == installed) j.leg = 5;
        return 0;
    }
    if (j.leg == 5) {
        // Leave the recorded paths for the next differential install, but never treat a
        // later re-import of this id as already applied.
        if (!join(j.path, firmware, bytes(j.state.entry), length(j.state.entry), "/manifest.json")) return -1;
        managed_asset::File file;
        const int found = io.stat_asset(j.path, file);
        if (found < 0) return -1;
        if (!found) {
            j.leg = 2;
            return 0;
        }
        Text& out = j.official;
        uint32_t at = 0;
        while (at < j.record.length && j.record.data[at] != '\n') ++at;
        out.length = 0;
        if (at >= j.record.length || !put(out, head_text) || !put(out, "removed") || !put(out, files_text) ||
            !put(out, j.record.data + at + 1, j.record.length - at - 1))
            return -1;
        j.leg = 6;
        return 0;
    }
    if (j.leg == 6) {
        const uint32_t r = store(j, io, record_path, j.official.data, j.official.length, true);
        if (r == x_failed) return -1;
        if (r == x_done) j.leg = 0; // reload both lists and their indexes
        return 0;
    }
    if (j.index == j.official_count + j.record_count) return 1;
    const bool baseline = j.index < j.official_count;
    const Text& t = baseline ? j.official : j.record;
    const Ref& f = baseline ? j.official_refs[j.index] : j.record_refs[j.index - j.official_count];
    const uint8_t* hex = t.data + f.hash;
    const uint8_t* rel = t.data + f.path;
    const bool cat = !order(rel, f.bytes, bytes(catalog), length(catalog));
    if (j.leg == 2) {
        if (!baseline && !f.hash) {
            ++j.index;
            return 0;
        }
        for (uint32_t i = 0; i < 32; ++i) g.expected[i] = uint8_t(unhex(hex[2 * i]) << 4 | unhex(hex[2 * i + 1]));
        if (blob::contains(g)) {
            ++j.index;
            return 0;
        }
        managed_asset::ml::blob_path(j.path, reinterpret_cast<const char*>(hex));
        const int status = io.stat_asset(j.path, j.asset.kept);
        if (status < 0) return -1;
        if (status) {
            ++j.index;
            return 0;
        }
        j.leg = 3;
        return 0;
    }
    if (j.leg == 7) {
        const uint32_t r = load(j, io, j.path, j.file, j.file.capacity);
        if (r == x_more) return 0;
        if (r == x_failed) return -1;
        if (r == x_done && hash_equal(hex, j.digest.bytes)) j.leg = 4;
        else {
            ++j.index;
            j.leg = 2;
        }
        return 0;
    }
    if (j.leg == 3) {
        if (cat && baseline) join(j.path, saved_catalog);
        else if (!join(j.path, root, rel, f.bytes) || !allowed(cat ? Use::catalog : Use::remove_file, j.path, false))
            return -1;
        if (cat && !baseline) {
            j.leg = 7;
            return 0;
        }
        managed_asset::File live;
        const int r = io.stat_asset(j.path, live);
        if (r < 0) return -1;
        if (!r && managed_asset::same_file(j.asset.kept, live)) j.leg = 4;
        else {
            j.leg = 2;
            ++j.index;
        }
        return 0;
    }
    if (io.unlink(j.path) < 0) return -1;
    if (cat && baseline && j.state.kind == official && same(j.path, saved_catalog)) {
        join(j.path, root, bytes(catalog), length(catalog));
        j.leg = 7;
    } else {
        j.leg = 2;
        ++j.index;
    }
    return 0;
}
}}
#endif
