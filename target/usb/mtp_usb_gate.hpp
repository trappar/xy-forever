#ifndef XYF_MTP_USB_GATE_HPP
#define XYF_MTP_USB_GATE_HPP
// Whether the MTP USB driver may start (usb_menu_composite.cpp probe_spans; host test
// tests/native/mtp_usb_gate_test.cpp): the stock code it reaches is the code we know.
#include "spans/span.hpp"
namespace xyf { namespace mtp_usb_gate {
// crc_at(address, length): CRC-32 of stock code at a device address; a template argument, so the device
// calls it directly (the builder admits no indirect call).
typedef uint32_t CrcAt(uint32_t address, uint32_t length);
struct Spans {
    const spans::Span* table;
    uint32_t count;
};     // {address, length, CRC of the stock image}

template<CrcAt crc_at> bool match(const Spans& s) {
    for (uint32_t i = 0; i != s.count; ++i)
        if (crc_at(s.table[i].address(), s.table[i].bytes()) != s.table[i].crc) return false;
    return true;
}
// identity() (usb_spans.hpp) is not run again here: the serial USB service, live since the menu started
// it, changes five stock words in its spans #65 (0x88a13460) and #86 (0x88a32128) (device census
// 2026-11-15). The result of the boot-time run is used instead (rule: the MTP start skips
// that second fingerprint; the power-on one stays, and the two MTP-specific ones stay and pass):
// engine_identity()'s spans (mtp_spans.hpp), then the driver's own (mtp_usb_spans.hpp).
template<CrcAt crc_at> bool passes(bool boot_identity_passed, const Spans& engine, const Spans& driver) {
    return boot_identity_passed && match<crc_at>(engine) && match<crc_at>(driver);
}
}}
#endif
