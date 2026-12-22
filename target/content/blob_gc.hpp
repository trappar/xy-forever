#ifndef XYF_BLOB_GC_HPP
#define XYF_BLOB_GC_HPP
#include "content/blob.hpp"
#include "content/stock_recovery.hpp"
#include "content/content.hpp"
#include "records/manifest.hpp"
namespace xyf { namespace blob {
// One complete reachability snapshot, using 4 MiB of the completed job's reusable
// workspace (not its status/slot or MTP's reserved slot). Each kept list is streamed
// once. Invalid/newer/oversized lists stop before any deletion, and so does one cut short, where that shows: a pack's
// record counts its files (one line each), and a firmware's files.sha256 is sorted, so manifest.json or os.ldr follows
// content/. (Nothing says how long a firmware's content.sha256 is.) A list is missing only when its name is: a link to
// nothing is not. Sort the raw hashes
// in bounded heap steps, then read the blob folder once through one open folder
// (one readdir per step: a listing by index costs a readdir per entry before it, every
// time, minutes over a few thousand blobs), keeping each unreferenced blob's hash after
// the references; then the folder closed, those blobs unlinked. A full workspace stops
// the read: the found ones go, then the folder is read again (the kept ones stay).
static const uint32_t index_bytes = 0x400000u;
struct Collect {
    manifest::ListReader reader;
    manifest::HashIndex refs;
    char candidate[65], entry[240], path[240];
    uint8_t expected[32], buffer[4096];
    uint32_t stage, entry_skip, which, removed, cursor, sorting;
    uint32_t area, dir, found, more; // dir: the blob folder while it is read (0: none); found: hashes kept after refs
    uint32_t before, digits; // the references before this entry's; the hash being read from the content record
    bool overlay, pruned; // any entry retains the 1.2.1 layer; foreground live alias check done
    bool live; // the installed files' blobs stay: asked for, or an entry without content of its own boots with them
    int fd;
};
// live: the installed files' blobs stay whatever the entries name: a switch removes only a file that still is its blob
// (content_steps.ipp). Not for a plan's collection, which removes those files itself (prune.hpp).
static inline void collect_begin(Collect& g, uint8_t* workspace, uint32_t bytes, bool live = false) {
    g.stage = g.entry_skip = g.which = g.removed = g.cursor = g.sorting = 0;
    g.area = g.dir = g.found = g.more = 0;
    g.overlay = g.pruned = false;
    g.live = live;
    g.before = g.digits = 0;
    g.fd = -1;
    g.refs.data = workspace;
    g.refs.count = 0;
    g.refs.capacity = bytes >> 5;
}
// What a stopped or ended collection still holds open (the list it read, the blob folder), closed.
template<class Io> void collect_close(Collect& g, Io& io) {
    if (g.fd >= 0) io.close(g.fd);
    if (g.dir) io.close_dir(g.dir);
    g.fd = -1;
    g.dir = 0;
}
static inline int compare(const uint8_t* a, const uint8_t* b) {
    for (uint32_t i = 0; i != 32; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
static inline void exchange(Collect& g, uint32_t a, uint32_t b) {
    uint32_t* const x = reinterpret_cast<uint32_t*>(g.refs.data) + a * 8u; // the workspace is aligned (collect_begin)
    uint32_t* const y = reinterpret_cast<uint32_t*>(g.refs.data) + b * 8u;
    for (uint32_t i = 0; i != 8; ++i) {
        const uint32_t t = x[i];
        x[i] = y[i];
        y[i] = t;
    }
}
static inline void sift(Collect& g, uint32_t at, uint32_t count) {
    for (;;) {
        uint32_t child = at * 2u + 1;
        if (child >= count) return;
        if (child + 1 < count && compare(g.refs.data + child * 32u, g.refs.data + (child + 1) * 32u) < 0) ++child;
        if (compare(g.refs.data + at * 32u, g.refs.data + child * 32u) >= 0) return;
        exchange(g, at, child);
        at = child;
    }
}
static inline bool contains(Collect& g) {
    uint32_t low = 0, high = g.refs.count;
    while (low < high) {
        const uint32_t middle = low + ((high - low) >> 1);
        const int order = compare(g.refs.data + middle * 32u, g.expected);
        if (!order) return true;
        if (order < 0) low = middle + 1;
        else high = middle;
    }
    return false;
}
// 0 more, 1 complete, -1 failed. One bounded IO or heap operation per step.
template<class Io> int collect_step(Collect& g, Io& io) {
    uint32_t kind = 0;
    char name[256];
    int n;
    switch (g.stage) {
    case 0:
        n = io.list_one("/yaffs2/xy-forever/firmware", g.entry_skip, name, kind);
        if (n < 0) return -1;
        if (!n) {
            g.area = 2;
            g.entry_skip = 0;
            if (!path(g.path, stock_recovery::list, "")) return -1;
            g.stage = 13;
            return 0;
        }
        ++g.entry_skip;
        if (kind != 1) return 0;
        if (!path(g.entry, "/yaffs2/xy-forever/firmware/", name)) return -1;
        g.which = 0;
        g.before = g.refs.count;
        g.stage = 1;
        return 0;
    case 14: // the live set stays reachable: the content record's hashes, else the migrated base's
        g.fd = io.open(content::record_path, false);
        if (g.fd < 0 && (g.fd != -2 || io.absent(content::record_path) != 1)) return -1;
        g.before = g.refs.count;
        g.digits = 0;
        g.stage = g.fd < 0 ? 12u : 15u;
        return 0;
    case 15:
        n = io.read(g.fd, g.buffer, sizeof(g.buffer));
        if (n < 0 || n > int(sizeof(g.buffer))) return -1;
        for (int i = 0; i < n; ++i) { // each 64 hex digits between quotes
            const uint8_t c = g.buffer[i];
            const bool digit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            if (digit && g.digits < 64) {
                const uint8_t v = uint8_t(c <= '9' ? c - '0' : c - 'a' + 10);
                uint8_t& out = g.expected[g.digits >> 1];
                out = g.digits & 1u ? uint8_t(out | v) : uint8_t(v << 4);
                ++g.digits;
            } else if (c == '"' && g.digits == 64) {
                if (g.refs.count == g.refs.capacity) return -1;
                for (uint32_t k = 0; k != 32; ++k) g.refs.data[g.refs.count * 32u + k] = g.expected[k];
                ++g.refs.count;
                g.digits = 0;
            } else g.digits = c == '"' ? 0 : 65; // (not a hash until the next quote)
        }
        if (n) return 0;
        n = io.close(g.fd);
        g.fd = -1;
        if (n) return -1;
        g.stage = g.overlay || g.refs.count == g.before ? 12u : 9u;
        return 0;
    case 12: // the migrated base remains reachable for Open-XY even after OP-XY 1.2.1 is deleted
        if (!path(g.path, content::managed_list, "")) return -1;
        g.stage = 13;
        return 0;
    case 1:
        if (!path(g.path, g.entry,
                  g.area  ? "/" :
                  g.which ? "/files.sha256" :
                            "/content.sha256") ||
            (g.area && !path(g.path, g.path, pack_refs)))
            return -1;
        g.stage = 13;
        return 0;
    case 13:
        g.fd = io.open(g.path, false);
        if (g.fd == -2) {
            if (io.absent(g.path) != 1) return -1;
            g.stage = 4;
            return 0;
        }
        if (g.fd < 0) return -1;
        manifest::list_begin(g.reader);
        g.stage = 2;
        return 0;
    case 2:
        n = io.read(g.fd, g.buffer, sizeof(g.buffer));
        if (n < 0 || n > int(sizeof(g.buffer))) return -1;
        if (n) {
            const bool assets = !g.area && g.which != 0;
            const uint32_t before = g.refs.count;
            if (manifest::list_index_feed(g.reader, reinterpret_cast<const char*>(g.buffer), uint32_t(n), g.refs,
                                          assets) != manifest::list_ok)
                return -1;
            if (assets && g.refs.count != before) g.overlay = true;
            return 0;
        }
        if (manifest::list_end(g.reader) != manifest::list_ok) return -1;
        if (!g.area && g.which) {
            static const char content[] = "content/";
            uint32_t same = 0;
            while (content[same] && g.reader.previous[same] == content[same]) ++same;
            if (!content[same]) return -1; // cut short
        }
        g.stage = 3;
        return 0;
    case 3:
        n = io.close(g.fd);
        g.fd = -1;
        if (n) return -1;
        g.stage = g.area == 1 ? 16u : 4u;
        return 0;
    case 16: // a pack's list: a line for each file its record counts (0: not known)
        if (g.reader.count < io.pack_files(g.entry + sizeof(pack_records))) return -1;
        g.stage = 4;
        return 0;
    case 4:
        if (g.area == 2) {
            g.area = 1;
            g.stage = g.live ? 14u : g.overlay ? 12u : 9u;
        } else if (g.area) g.stage = 9;
        else if (!g.which) {
            g.which = 1;
            g.stage = 1;
        } else {
            if (g.refs.count == g.before) g.live = true;
            g.stage = 0;
        }
        return 0;
    case 5:
        if (g.cursor) {
            sift(g, --g.cursor, g.refs.count);
            return 0;
        }
        g.sorting = g.refs.count;
        g.stage = 6;
        return 0;
    case 6:
        if (g.sorting > 1) {
            exchange(g, 0, --g.sorting);
            sift(g, 0, g.sorting);
            return 0;
        }
        g.stage = 7;
        return 0;
    case 7: // the blob folder opened for one read-only pass
        n = io.open_dir(root, g.dir);
        if (n < 0) return -1;
        if (!n) return 1; // no blob folder: nothing to free
        g.found = g.more = 0;
        g.stage = 10;
        return 0;
    case 10:
        n = io.read_dir(g.dir, name, kind);
        if (n < 0) return -1;
        if (!n) {
            g.stage = 11;
            return 0;
        }
        if (kind != 0) return 0;
        for (uint32_t i = 0; i != 64; ++i) {
            const char c = name[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
            const uint8_t v = uint8_t(c <= '9' ? c - '0' : c - 'a' + 10);
            if (i & 1u) g.expected[i >> 1] |= v;
            else g.expected[i >> 1] = uint8_t(v << 4);
        }
        if (name[64] || contains(g)) return 0;
        if (g.refs.count + g.found == g.refs.capacity) { // no room: these first, then the folder again
            g.more = 1;
            g.stage = 11;
            return 0;
        }
        for (uint32_t i = 0; i != 32; ++i) g.refs.data[(g.refs.count + g.found) * 32u + i] = g.expected[i];
        ++g.found;
        return 0;
    case 11:
        n = io.close_dir(g.dir);
        g.dir = 0;
        if (n) return -1;
        if (g.more && !g.found) return -1; // the references fill the workspace: nothing can be freed
        g.cursor = 0;
        g.stage = 8;
        return 0;
    case 9:                                             // the imported packs' records, retained or active alike
        n = io.list_one(pack_records, g.entry_skip, name, kind);
        if (n < 0) return -1;
        if (!n) {
            g.cursor = g.refs.count >> 1;
            g.stage = 5;
            return 0;
        }
        ++g.entry_skip;
        if (kind != 1) return 0;
        if (!path(g.path, pack_records, "/") || !path(g.entry, g.path, name)) return -1;
        g.stage = 1;
        return 0;
    default: // 8: the found blobs unlinked, one per step
        if (g.cursor == g.found) {
            if (!g.more) return 1;
            g.stage = 7;
            return 0;
        }
        {
            const uint8_t* hash = g.refs.data + (g.refs.count + g.cursor) * 32u;
            xyf_core::text::hex_text(g.candidate, hash, 32);
            char target[240];
            if (!path(g.path, root, "/") || !path(target, g.path, g.candidate) || io.unlink(target) < 0) return -1;
        }
        ++g.cursor;
        ++g.removed;
        return 0;
    }
}
}}
#endif
