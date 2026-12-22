#ifndef XYF_YAFFS_COLLECT_HPP
#define XYF_YAFFS_COLLECT_HPP
#include <stdint.h>
// When the idle menu collects /yaffs2's garbage blocks (docs/hardware/storage-server.md). Pure; host-tested.
//
// yaffs erases nothing when a file is deleted. Its writes do it: each one collects a block while the erased blocks are
// under a quarter of the free space (889ff1be, 1.2.1), so after a big delete every write waits for an erase (3-8 ms
// instead of 0.6). The menu runs the same collection while nobody waits, until the erased blocks are well above that
// line, and starts again only once they are back near it.
namespace xy_forever { namespace yaffs_collect {
struct Space {
    uint32_t erased, free_chunks, block_chunks; // erased blocks, free chunks, chunks per block
    uint32_t garbage;                           // full blocks with at most live_max chunks still in use
    uint32_t misses;                            // yaffs's searches in a row that found no block
    int32_t refresh, refresh_period; // collections until yaffs rewrites its oldest block, live data and all
};
// At most this much live data is copied per block: yaffs copies up to 5 chunks per call, so one call ends a block.
static const uint32_t live_max = 4;
static const uint32_t start_above = 16, stop_above = 256; // blocks over the line (256: 128 MB of writes)
// yaffs widens its search with every miss (2 more live chunks) and takes the oldest block, however full, after 10.
static const uint32_t misses_max = 4;
// yaffs's own line: it collects on writes while the erased blocks are at or under it.
inline uint32_t line(const Space& s) { return s.block_chunks ? s.free_chunks / 4 / s.block_chunks : 0; }
// Only nearly empty blocks would be taken now.
inline bool cheap(const Space& s) {
    return s.block_chunks && s.garbage && s.misses < misses_max && (s.refresh_period < 10 || s.refresh > 0);
}
// Whether to collect a block: going: a burst is under way (its window is open).
inline bool worth(const Space& s, bool going) {
    return cheap(s) && s.erased < line(s) + (going ? stop_above : start_above);
}
// yaffs's block record: chunks in use, of them deleted, its state (1.2.1: 889fee06, 88a03072, 889fefce).
static const uint32_t state_full = 5;
inline bool garbage_block(uint32_t record) {
    return (record >> 20 & 15u) == state_full && (record >> 10 & 0x3ffu) - (record & 0x3ffu) <= live_max;
}
// A's answer to one step (file_client::collect_start): nothing (left) to do, a block collected and more to do, or
// refused or failed.
enum Answer : uint32_t { finished = 0, more = 1, failed = 2 };
}}
#endif
