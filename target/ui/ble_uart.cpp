#include "ui/ble_uart.hpp"
#include "platform/clock.hpp"
#include "spans/span_check.hpp"
#include "boot/boot.hpp"
#include "menu/usb_menu.hpp"
#include "ui/battery.hpp"
#include "ui/key_ui.hpp"
#if !defined(XYF_BLE_SENDER)
#include "../../native/ble_session.hpp"
#endif

namespace xyf { namespace ble_uart {
using namespace xyf_core;
using namespace xyf_core::ble;
namespace boot = xy_forever::xyf_boot;
namespace menu = xy_forever::usb_menu;
namespace {
XYF_STOCK_WRAPPER
constexpr U32 ble_handler = 0x88a3e014u, uart = ble_handler + 0x80f8u;
U32 word(U32 address) { return *XYF_PTR(const volatile U32*, address); }
U32 byte(U32 address) { return *XYF_PTR(const volatile Byte*, address); }
// DDR paths for open, DMA and cache maintenance, and UART1's table. Never CRC L1 instructions.
const U32 uart_spans[][3] = {
    {0x88a30798u, 0x99cu, 0x9d6a2bc5u}, {0x88a31140u, 0xb0u, 0x5db58982u},  {0x88a318fcu, 0x1c4u, 0xc2de52e7u},
    {0x88a33becu, 0x320u, 0x1ebad950u}, {0x88a33f10u, 0x302u, 0xc722f0cau}, {0x8803d000u, 0x2au, 0x481c7547u},
    {0x11b0122cu, 0x30u, 0xc81c6cc4u},
};
bool ram(U32 address, U32 length) { return address >= 0x88000000u && address <= 0x8ab00000u - length; }
bool idle() { return !byte(uart + 4) && word(uart + 0x10) == word(uart + 0x14); }
// What stock's own start left in the driver: an address, then its word there.
const U32 uart_words[][2] = {
    {ble_handler, 0x88a24220u}, {uart, 0x11b0122cu},     {ble_handler + 0x80f0u, uart},
    {uart + 0x18u, 0x2000u},    {uart + 0x20u, 0x1000u}, {ble_handler + 0x80d4u, 0u},
};
bool binding() {
    for (const auto& w : uart_words)
        if (word(w[0]) != w[1]) return false;
    return !spans::mismatch(uart_spans) && byte(0x8807cac4u) == 1 && ram(word(uart + 0x1c), 0x2000) &&
           ram(word(uart + 0x24), 0x1000) && idle() && !byte(uart + 12) && !byte(ble_handler + 0x7f61) &&
           !byte(ble_handler + 0x80ec);
}
// Keep A alive during a silent wait too. Never re-enter the USB request loop here.
bool service() {
    boot::tick();
    return boot::link_up();
}
bool drained() {
    const U32 start = clock::ms();
    while (!idle() && clock::ms() - start < 50 && service()) {}
    return idle();
}
#if !defined(XYF_BLE_SENDER) // (its own gate is right before the send: ble_sender.cpp)
// A second check at enqueue: exactly six requests, one exit, never a prepare, header, chunk or finish.
bool permitted(const Wire& wire, U32 index) {
    static const Byte ops[] = {9, 0xee, 0x10, 9, 0x18, 9};
    Frame f;
    if (index >= sizeof(ops) || !decode(wire, f) || f.sequence != index) return false;
    const Byte op = ops[index];
    const bool reply = op == 9 || op == 0x10;
    if (f.route != (reply ? 0x83 + ((index & 3) << 4) : 0x13)) return false;
    return op == 9 ? f.type == 9 && !f.size : f.type == 13 && f.size == 1 && f.data[0] == op;
}
U32 armed XYF_DATA = 0, since XYF_DATA = 0;
#endif
}
U32 Port::now_ms() { return clock::ms(); }
U32 Port::marker() { return word(0x11b0128cu); }
bool Port::powered() { return battery::probe_power(battery::state, now_ms(), menu::usb_resets()); }
bool Port::open() {
    cleared = false;
    return batch && binding() && service() && stock<0x11a049aau, U32>(uart, 1u, 1000000u, 1u, "BLE") && byte(uart + 12);
}
bool Port::end() {
    // Stock close spins on TX. Never enter it on a stuck queue.
    if (!drained()) return false;
    stock<0x11a04c80u, void>(uart);
    return !byte(uart + 12) && idle();
}
#if defined(XYF_BLE_SENDER) || defined(XYF_SIM)
bool Port::ready() { return service() && drained() && byte(uart + 12); }
#endif
#if !defined(XYF_BLE_SENDER)
bool Port::send(const Wire& wire) {
    if (!wire.size || wire.size > sizeof(wire.data) || !service() || !drained() || !byte(uart + 12)) return false;
    const bool opening = !cleared;
    cleared = true;
    if (opening) {
        if (marker() || wire.size != clearing || wire.data[0] || wire.data[1] || wire.data[2]) return false;
        stock<0x11a04b42u, void>(uart, wire.data, wire.size, 0u);
        return true;
    }
#if defined(XYF_SIM)
    if (!writing)
#endif
        if (marker() || !permitted(wire, sent) || (sent == 1 && !powered())) return false;
    ++sent;
    stock<0x11a04b42u, void>(uart, wire.data, wire.size, 0u);
    return true;
}
#endif
bool Port::receive(Wire& wire, U32 timeout_ms) {
    const U32 start = now_ms();
    U32 n = 0;
    while (now_ms() - start < timeout_ms && service()) {
        if (at == count) {
            at = count = 0;
            const Byte* data = nullptr;
            stock<0x11a04b88u, void>(uart, &data, &count); // both outputs: raw bytes, never stock dispatch
            if (!count) { // nothing is there: the one place where the page may draw while the line is open
#if defined(XYF_BLE_SENDER) || defined(XYF_SIM)
                xy_forever::key_ui::bluetooth_frame(done, all);
#endif
                continue;
            }
            const U32 base = word(uart + 0x24), address = XYF_ADDR(U32, data);
            if (count > batch_bytes || address < base || address - base > batch_bytes - count) return false;
            for (U32 i = 0; i < count; ++i) batch[i] = data[i];
        }
        while (at < count) {
            const Byte b = batch[at++];
            if (n < sizeof(wire.data)) wire.data[n] = b;
            if (n <= sizeof(wire.data)) ++n;
            if (!b) {
                wire.size = n <= sizeof(wire.data) ? n : 0;
                return true;
            }
        }
    }
    return false;
}
#if !defined(XYF_BLE_SENDER)
void arm() { armed = 1; }
const char* pass() {
    if (!armed) return nullptr;
    const U32 now = clock::ms();
    if (armed == 1) {
        armed = 2;
        since = now;
    }
    if (now - since < 5000) return nullptr;
    armed = 0; // no automatic retry on any failure
    static Byte room[batch_bytes] XYF_DATA = {};
    static Port io XYF_DATA = {room};
    Result result = Result::conflict;
    if (!io.marker() && boot::link_up() && boot::storage_start.phase == 2 && !menu::menu_busy() && menu::usb_quiet()) {
        if (!io.powered()) result = Result::battery;
        else if (begin(io)) {
            Serial<Port> protocol = {io, 0, false, false};
            result = protocol.probe();
            if (!io.end()) result = Result::power_cycle;
        }
    }
    XYF_SIM_ONLY(::xyf_sim::ble_diagnostic(int(result), io.sent));
    const char* line = result == Result::probed  ? "Bluetooth mode check passed" :
                       result == Result::battery ? "Bluetooth check refused: charge first" :
                                                   "Bluetooth check failed: turn off and on";
    menu::menu_log_event("Bluetooth: ", line);
    return line;
}
#endif
}}
