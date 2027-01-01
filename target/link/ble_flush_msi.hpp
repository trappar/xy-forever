#ifndef XYF_BLE_FLUSH_MSI_HPP
#define XYF_BLE_FLUSH_MSI_HPP
#include "link/ble_flush.hpp"
#include "link/emmc_sample.hpp"

// Offline only. No Bus that can write a register exists in device code. The caller must independently
// establish quiescence, ownership and absence of a pending ISR. A passive snapshot cannot do that.
namespace xyf { namespace ble_flush { namespace msi {
namespace ep = xyf::emmc_probe;
constexpr uint32_t done = 1u << 2;
constexpr uint32_t no_data = ep::start | (1u << 29) | (1u << 13) | (1u << 8) | (1u << 6);
// START, use hold register, wait for previous data, check response CRC, expect short response.

template<class Bus> struct Port {
    Bus& bus;
    uint32_t previous, sticky, id = 0, expected = 0;
    bool pending = false;
    Port(Bus& b, uint32_t cmd, uint32_t raw) : bus(b), previous(cmd), sticky(raw) {}
    uint32_t now_ms() const { return bus.now_ms(); }
    bool owns(uint32_t mask) {
        return bus.exclusive() && ep::retained(bus) && bus.word(0x880730f8u) == 3 &&
               bus.half(0x880730f4u) == ep::stock_rca && !bus.word(0x11b002a4u) && !bus.word(0x11b002a8u) &&
               !bus.word(0x88072d90u) && bus.mmr(ep::controller_base) == ep::enabled &&
               !(bus.mmr(ep::controller_base + 0x80) & 0x81u) && bus.mmr(ep::controller_base + 0x24) == mask;
    }
    uint32_t command() { return bus.mmr(ep::controller_base + 0x2c); }
    uint32_t raw() { return bus.mmr(ep::controller_base + 0x44); }
    bool latched() { return bus.word(0x11b002acu) != 0; }
    bool idle(uint32_t mask) { return owns(mask) && command() == previous && raw() == sticky && !latched(); }
    bool settled(uint32_t mask) {
        const uint32_t start = now_ms();
        for (uint32_t n = 0; n != poll_limit; ++n) {
            if (!idle(mask)) return false;
            const uint32_t elapsed = now_ms() - start;
            if (elapsed >= 100) return false;
            if (n && elapsed >= 2) return true;
        }
        return false;
    }
    bool issue(Command cmd, uint32_t arg, uint32_t serial) {
        if (id || !serial) return false;
        if (cmd == Command::flush ? arg != flush_arg : cmd != Command::status || arg != (ep::stock_rca << 16))
            return false;
        if (!idle(0)) return false;
        expected = no_data | uint32_t(cmd);
        bus.argument(arg);
        if (!idle(0)) return false;
        bus.submit(expected);
        bus.sync();
        // Immediate CIU acceptance is distinguishable only if the command actually changed. For
        // consecutive CMD13s the old word is identical, so seeing START asserted is mandatory.
        const uint32_t word = command();
        pending = word == (expected & ~ep::start) && word != previous;
        if ((word != expected && !pending) || raw() != sticky || latched() || !owns(0)) return false;
        id = serial;
        return true;
    }
    Reply poll() {
        constexpr Reply failed = {0, 0, 0, 0, false, true};
        if (!id || !owns(0)) return failed;
        const uint32_t word = command(), seen = raw(), accepted = expected & ~ep::start;
        if (latched() || (seen & ~done) != sticky) return failed;
        if (word == expected && !pending && seen == sticky) return {};
        if (word != accepted) return failed;
        if (seen == sticky) {
            pending = true;
            return {};
        }
        if (!pending) return failed;
        // CMDDONE can accompany an invalid response. Never clear an error, even if a later poll
        // would report ready. A single ISR or stale completion breaks continuity.
        const uint32_t status = bus.mmr(ep::controller_base + 0x30);
        if ((status != ready && status != programming) || command() != accepted || raw() != (sticky | done) ||
            latched() || !owns(0))
            return failed;
        bus.clear(done);
        bus.sync();
        previous = accepted;
        if (!settled(0)) return failed;
        const Reply r = {id, accepted & 63u, 48, status, true, false};
        id = 0;
        return r;
    }
};

// Model two owners, with no re-entry until the previous command and mask handoff are fully checked.
// Even if an error appears after the last acknowledgement, no other operation may reuse this session.
template<class Bus> bool flush(Bus& bus, Session& session) {
    if (session.uncertain) return false;
    session.uncertain = true;
    const auto report = ep::inspect(bus, bus.exclusive());
    if (report.flags || !(report.card & ep::cache_enabled) || report.raw > 1 ||
        (report.command != 0x2000204cu && report.command != 0x20002251u))
        return false;
    Port<Bus> port(bus, report.command, report.raw);
    if (!port.settled(ep::normal_mask)) return false;
    bus.mask(0);
    bus.sync();
    if (!port.settled(0)) return false;
    Session transaction = {session.serial, false};
    const bool ok = barrier(port, ep::stock_rca, transaction);
    session.serial = transaction.serial;
    if (!ok || !port.idle(0)) return false;
    bus.mask(ep::normal_mask);
    bus.sync();
    if (!port.settled(ep::normal_mask)) return false;
    session.uncertain = false;
    return true;
}
}}}
#endif
