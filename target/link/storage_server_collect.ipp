// Part of storage_server.cpp, included there at this point (after the managed links): not compiled alone.
// One step of the idle menu's garbage collection (yaffs_collect.hpp says when; B asks: file_client::collect_start).
// The stock collector 889ff1be(device, background), the very call every chunk write makes first (889ffec2,
// 88a0078a, 88a0108a), here with background 1: it takes one block even above yaffs's own line, copies at most 5
// chunks still in use and erases the block. Its cut safety is the write path's: the checkpoint goes before the first
// erase (88a0500a, called at 889fee7a), so a cut leaves a volume the next mount scans.
namespace yc = yaffs_collect;
static_assert(yc::live_max <= 5, "one call ends a block");
// yaffs_dev (1.2.1; 889ff1be, 889feed2, 88a0431e, 889fee10)
const U32 dev_block_chunks = 0x0c, dev_refresh_period = 0x3c, dev_mounted = 0xe4, dev_read_only = 0xe8,
          dev_first = 0xf4, dev_last = 0xf8, dev_blocks = 0x13c, dev_erased = 0x14c, dev_free = 0xd70,
          dev_misses = 0xd90, dev_refresh = 0xe20, dev_blocks_max = 8192;

bool collect_space(U32 device, yc::Space& s) {
    const U32 first = word(device + dev_first), last = word(device + dev_last), blocks = word(device + dev_blocks);
    if (last < first || last - first >= dev_blocks_max || !blocks || (blocks & 3u)) return false;
    s.erased = word(device + dev_erased);
    s.free_chunks = word(device + dev_free);
    s.block_chunks = word(device + dev_block_chunks);
    s.misses = word(device + dev_misses);
    s.refresh = int32_t(word(device + dev_refresh));
    s.refresh_period = int32_t(word(device + dev_refresh_period));
    s.garbage = 0;
    for (U32 i = 0; i <= last - first; ++i) s.garbage += yc::garbage_block(word(blocks + 8 * i)) ? 1u : 0u;
    return true;
}

__attribute__((noinline)) void collect_block(U32 device) { stock<0x889ff1beu, int>(device, 1); }

// Sent in the read entry it only looks; in the write entry it collects, its window opened for the first block only.
__attribute__((noinline)) U32 collect_step(cold_storage::Stock121ReadOnlySession& storage) {
    uint32_t device = 0;
    yc::Space s = {};
    if (boot_selected() || held_files() || managed_blob_active() || engine_refused || !spans_match() || !mount(storage))
        return yc::failed;
    if (retained_lookup::stock121_yaffs_device(device) != retained_lookup::Result::ok || !collect_space(device, s))
        return yc::failed;
    if (!yc::worth(s, window_open != 0)) return yc::finished;
    if (engine != entry_write) return yc::more;
    if (!window_open && !open_window(storage, false)) return yc::failed;
    if (window_result != U32(cold_storage::Result::ok) || word(device + dev_mounted) != 1 ||
        word(device + dev_read_only) != 0)
        return yc::failed;
    window_touched = 1;
    collect_block(device);
    return yc::more;
}

bool collect_query(void* context, U32 request, Stock121PeerSession& session) {
    if (word(request) != path_class || byte(request + 5) != 0x21u || word(request + 8) != file_engine::collect_garbage)
        return false;
    rename_armed = 0;
    latch(session);
    session.reply(request, collect_step(*static_cast<cold_storage::Stock121ReadOnlySession*>(context)), 0);
    return true;
}
