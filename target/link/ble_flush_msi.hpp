#ifndef XYF_BLE_FLUSH_MSI_HPP
#define XYF_BLE_FLUSH_MSI_HPP
#include "link/ble_flush.hpp"

// Host test only. Bus is a script of controller events, never a register address or a stock call.
// It supplies independent evidence of the response's origin. See bluetooth-flush.md for this gap.
namespace xyf { namespace ble_flush { namespace msi {
constexpr uint32_t done = 1u << 2, start = 1u << 31;
constexpr uint32_t events = 0xffceu; // command done, data over and the stock IRQ's 0xffc2
constexpr uint32_t no_data = start | (1u << 29) | (1u << 13) | (1u << 8) | (1u << 6);
// START, use hold register, wait for previous data, check response CRC, expect short response.

template<class Bus> struct Port {
    Bus& bus;
    uint16_t rca;
    bool active;
    uint32_t now_ms() const { return bus.now_ms(); }
    bool issue(Command cmd, uint32_t arg, uint32_t id) {
        if (active || !id || !rca || !bus.exclusive()) return false;
        if (cmd == Command::flush ? arg != flush_arg : cmd != Command::status || arg != (uint32_t(rca) << 16))
            return false;
        // Do not erase evidence of a prior completion or failure on entry. Require an idle controller.
        if ((bus.command() & start) || (bus.raw() & events) || bus.latched()) return false;
        bus.argument(arg);
        bus.submit(no_data | uint32_t(cmd));
        active = true;
        return true;
    }
    Reply poll() {
        constexpr Reply failed = {0, 0, 0, 0, false, true};
        if (!active || !bus.exclusive()) return failed;
        const uint32_t seen = bus.raw() & events;
        if (bus.latched() || (seen & ~done)) return failed;
        if (!seen) return {};
        if (bus.command() & start) return failed;
        // The script provides a completion tag independently of issue(). Never stamp a fresh id onto RESP0.
        const Reply r = bus.response();
        if (!r.done || r.error || (bus.raw() & events) != done || bus.latched()) return failed;
        bus.clear(done); // W1C only the event consumed
        if ((bus.raw() & events) || bus.latched()) return failed;
        active = false;
        return r;
    }
};
}}}
#endif
