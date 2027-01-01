#ifndef XYF_EMMC_SAMPLE_HPP
#define XYF_EMMC_SAMPLE_HPP
#include "link/emmc_probe.hpp"

namespace xyf { namespace emmc_probe { namespace {
constexpr uint32_t controller_base = 0x20076000u;
constexpr uint32_t enabled = 0x10u, normal_mask = 0xffc2u, events = normal_mask | 0xcu;
constexpr uint32_t stock_rca = 0x5a7eu, start = 1u << 31;

// Match the handle and completion object checked by cold_storage. Reject foreign addresses without
// following pointers. Neither an interrupt nor a pending data transfer belongs to this observer.
template<class Reader> bool retained(Reader& r) {
    if (r.byte(0x8807cac4u) != 0 || r.byte(0x11907ab4u) != 1 || r.word(0x88073000u) != 0x11b00200u ||
        r.word(0x11b00298u) != 0x88072d8cu || r.byte(0x88072d8cu) != 1)
        return false;
    const uint32_t refs = r.word(0x11b0029cu);
    return refs && refs != 0xffffffffu;
}
template<class Reader> uint32_t cache_kbit(Reader& r, uint32_t base) {
    uint32_t size = 0;
    for (uint32_t i = 0; i != 4; ++i) size |= uint32_t(r.byte(base + 249 + i)) << (8 * i);
    return size;
}
// The most recent retained EXT_CSD. Nothing here establishes which partition is selected now.
template<class Reader> void card_info(Reader& r, Report& out) {
    constexpr uint32_t first = 0x11802f80u, second = 0x11803180u;
    const uint32_t at = r.word(0x11802f50u), previous = r.word(0x11802f4cu);
    if (!((at == first && previous == second) || (at == second && previous == first))) {
        out.flags |= cache_unknown;
        return;
    }
    const uint32_t rev = r.byte(at + 192), cache = r.byte(at + 33), kbit = cache_kbit(r, at);
    const uint32_t partition = r.byte(at + 179) & 7u;
    out.card |= partition << 16;
    if (partition) out.flags |= other_partition;
    if (rev < 6 || rev > 8 || rev != r.byte(previous + 192) || cache > 1 || !kbit || kbit != cache_kbit(r, previous)) {
        out.flags |= cache_unknown;
        return;
    }
    out.cache_kbit = kbit;
    out.card |= (rev << 19) | cache_present;
    if (cache) out.card |= cache_enabled;
}

template<class Reader> void sample(Reader& r, Report& out) {
    if (!retained(r)) {
        out.flags = controller;
        return;
    }
    out.card = r.half(0x880730f4u);
    if (r.word(0x880730f8u) != 3 || out.card != stock_rca) out.flags |= card_unknown;
    card_info(r, out);
    out.irq = r.word(0x11b002acu);
    if (out.irq) out.flags |= error;
    if (r.word(0x11b002a4u) || r.word(0x11b002a8u) || r.word(0x88072d90u)) out.flags |= active;
    if (out.flags) return;
    if (r.mmr(controller_base) != enabled || (r.mmr(controller_base + 0x80) & 0x81u)) out.flags |= controller;
    out.mask = r.mmr(controller_base + 0x24);
    if (out.mask != normal_mask) out.flags |= interrupt_mask;
    out.raw = r.mmr(controller_base + 0x44);
    if (out.raw & events) out.flags |= error;
    out.command = r.mmr(controller_base + 0x2c);
    if (out.command & start) out.flags |= active;
    // Only classify RESP0 for a retained no-data CMD13, never export a raw response or assume freshness.
    if (!out.flags && (out.command & ~0x100u) == 0x2000204du) {
        out.card |= status_seen;
        if (out.command & 0x100u) out.card |= crc_requested;
        if (r.mmr(controller_base + 0x30) == 0x900u) out.card |= status_ready;
        else out.flags |= invalid_status;
    }
    out.irq |= r.word(0x11b002acu);
    if (out.irq) out.flags |= error;
}

template<class Reader> Report inspect(Reader& r, bool safe) {
    Report a = {}, b = {};
    if (!safe) {
        a.flags = unsafe;
        return a;
    }
    sample(r, a);
    if (a.flags) return a;
    sample(r, b);
    if (b.flags || a.command != b.command || a.raw != b.raw || a.mask != b.mask || a.irq != b.irq || a.card != b.card ||
        a.cache_kbit != b.cache_kbit)
        b.flags |= changed;
    return b;
}
}}}
#endif
