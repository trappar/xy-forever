#ifndef XYF_EMMC_QUERY_HPP
#define XYF_EMMC_QUERY_HPP
#include "link/emmc_status.hpp"
#include "link/emmc_sample.hpp"

namespace xyf { namespace emmc_status { namespace {
namespace ep = xyf::emmc_probe;
constexpr uint32_t address = 0x5a7e0000u, request = 0xa000214du, accepted = request & ~ep::start;
static_assert(address == (ep::stock_rca << 16) && !(address & 0xffffu), "fixed RCA, no HPI or SQS");
static_assert(request == ((1u << 31) | (1u << 29) | (1u << 13) | (1u << 8) | (1u << 6) | 13u),
              "CMD13 only, hold register, wait for previous data, CRC and short response, no data");
constexpr uint32_t polls = 65536, limit_ms = 100, quiet_ms = 2, done = 4;

// The stock command helper waits for DONE even for the last CMD12 of a read. Accept only the
// observed stop or single read, no intervening issuer, no data engine and no pending transfer.
// The retained EXT_CSD is a consistency check, never the caller's proof of the selected partition.
template<class Bus> bool context(Bus& bus) {
    if (!ep::retained(bus) || bus.word(0x880730f8u) != 3 || bus.half(0x880730f4u) != ep::stock_rca) return false;
    ep::Report card = {};
    ep::card_info(bus, card);
    return !card.flags && (card.card & ep::cache_enabled);
}

template<class Bus> bool sample(Bus& bus, Report& out, uint32_t mask) {
    out.command = bus.mmr(ep::controller_base + 0x2c);
    out.raw = bus.mmr(ep::controller_base + 0x44);
    out.mask = bus.mmr(ep::controller_base + 0x24);
    out.irq = bus.word(0x11b002acu);
    return out.mask == mask && !out.irq && bus.mmr(ep::controller_base) == ep::enabled &&
           !(bus.mmr(ep::controller_base + 0x80) & 0x81u) && !bus.word(0x11b002a4u) && !bus.word(0x11b002a8u) &&
           !bus.word(0x88072d90u);
}

template<class Bus> bool quiet(Bus& bus, Report& out, uint32_t mask, uint32_t last, uint32_t raw) {
    const uint32_t start = bus.now_ms();
    for (uint32_t i = 0; i != polls; ++i) {
        if (!sample(bus, out, mask) || out.command != last || out.raw != raw) return false;
        const uint32_t elapsed = bus.now_ms() - start;
        if (elapsed >= limit_ms) return false;
        if (i && elapsed >= quiet_ms) return true;
    }
    return false;
}

template<class Bus> uint32_t once(Bus& bus, Report& out, bool safe, volatile uint32_t& used) {
    if (used) return repeated;
    used = 1;
    if (!safe) return unsafe;
    if (!context(bus) || !sample(bus, out, ep::normal_mask) ||
        (out.command != 0x2000204cu && out.command != 0x20002251u) || out.raw > 1u)
        return initial;
    const uint32_t last = out.command, raw = out.raw; // preserve the sticky card-detect bit throughout
    if (!quiet(bus, out, ep::normal_mask, last, raw) || !context(bus)) return unstable;
    // Single foreground owner on A. An ISR already running must finish before this code resumes.
    // Block MSI events at their source and verify the mask and raw state before submitting anything.
    // Never acknowledge events or restore the mask. Every path ends at the power-cycle screen.
    bus.mask_irq();
    if (!quiet(bus, out, 0, last, raw) || !context(bus)) return takeover;
    bus.set_rca();
    if (!sample(bus, out, 0) || out.command != last || out.raw != raw) return setup;
    const uint32_t start = bus.now_ms();
    bus.send_status();
    bool pending = false;
    for (uint32_t i = 0; i != polls; ++i) {
        if (!sample(bus, out, 0) || (out.command != request && out.command != accepted) || (out.raw & ~done) != raw)
            return failed;
        if (bus.now_ms() - start >= limit_ms) return timeout;
        if (out.command == request) {
            if (pending || out.raw != raw) return ambiguous;
            continue;
        }
        // START may have cleared immediately. Require the distinct accepted command with no DONE,
        // then a new completion. An already-complete reply cannot establish this transition.
        if (out.raw == raw) {
            pending = true;
            continue;
        }
        if (!pending) return ambiguous;
        const uint32_t response = bus.mmr(ep::controller_base + 0x30);
        if (!sample(bus, out, 0) || out.command != accepted || out.raw != (raw | done) || !context(bus)) return changed;
        if (bus.now_ms() - start >= limit_ms) return timeout;
        out.response = response;
        return response == 0x900u ? 0u : uint32_t(not_ready);
    }
    return timeout;
}
}}}
#endif
