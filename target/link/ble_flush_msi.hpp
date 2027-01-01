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
    uint32_t id, expected;
    uint32_t now_ms() const { return bus.now_ms(); }
    bool owns(uint32_t mask) {
        return bus.exclusive() && ep::retained(bus) && bus.word(0x880730f8u) == 3 &&
               bus.half(0x880730f4u) == ep::stock_rca && !bus.word(0x11b002a4u) && !bus.word(0x11b002a8u) &&
               !bus.word(0x88072d90u) && bus.mmr(ep::controller_base) == ep::enabled &&
               !(bus.mmr(ep::controller_base + 0x80) & 0x81u) && bus.mmr(ep::controller_base + 0x24) == mask;
    }
    uint32_t command() { return bus.mmr(ep::controller_base + 0x2c); }
    uint32_t pending() { return bus.mmr(ep::controller_base + 0x44) & ep::events; }
    bool latched() { return bus.word(0x11b002acu) != 0; }
    bool idle(uint32_t mask) { return owns(mask) && !(command() & ep::start) && !pending() && !latched(); }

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
        // Deliberately refuse a command accepted too quickly to observe START. No old done bit may
        // survive this point. A missed transition is an unknown outcome, never grounds for a retry.
        if (command() != expected || pending() || latched()) return false;
        id = serial;
        return true;
    }
    Reply poll() {
        constexpr Reply failed = {0, 0, 0, 0, false, true};
        if (!id || !owns(0)) return failed;
        const uint32_t seen = pending();
        if (latched() || (seen & ~done)) return failed;
        if (!seen) return {};
        // CMDDONE can accompany an invalid response. RE covers a response index mismatch. RCRC
        // matters only with CHKRESPCRC set. Check the command shape and error paths around RESP0.
        const uint32_t accepted = expected & ~ep::start;
        if (command() != accepted) return failed;
        const uint32_t status = bus.mmr(ep::controller_base + 0x30);
        if (command() != accepted || pending() != done || latched() || !owns(0)) return failed;
        bus.clear(done);
        bus.sync();
        if (!idle(0)) return failed;
        // A local receipt only after the full transition. No response tag is read from the bus.
        const Reply r = {id, accepted & 63u, 48, status, true, false};
        id = 0;
        return r;
    }
};

// Once the mock has touched the controller, every failure is terminal. In particular, no mask
// restoration over a possibly busy controller, no second attempt and no unrelated I/O.
template<class Bus> bool flush(Bus& bus, Session& session) {
    if (session.uncertain) return false;
    Port<Bus> port = {bus, 0, 0};
    const auto report = ep::inspect(bus, bus.exclusive());
    if (report.flags || !(report.card & ep::cache_enabled) || !port.idle(ep::normal_mask)) return false;
    bus.mask(0);
    bus.sync();
    if (!barrier(port, ep::stock_rca, session)) return false;
    session.uncertain = true;
    if (!port.idle(0)) return false;
    bus.mask(ep::normal_mask);
    bus.sync();
    if (!port.idle(ep::normal_mask)) return false;
    session.uncertain = false;
    return true;
}
}}}
#endif
