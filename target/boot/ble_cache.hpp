#ifndef XYF_BLE_CACHE_HPP
#define XYF_BLE_CACHE_HPP
#include "platform/hw.hpp"
#include "platform/decimal.hpp"
#include "menu/usb_menu.hpp"
#include "boot/boot.hpp"

// Passive observation in the diagnostic only. A already has the card's EXT_CSD in stock data RAM.
// No card request, controller register, serial number or arbitrary pointer read. Never use this to waive a flush.
namespace xyf { namespace ble_cache {
static const uint32_t bytes = 8;
static_assert(catalog::max_bytes + bytes <= xy_forever::xyf_boot::catalog_capacity, "diagnostic trailer fits");

static bool enabled() {
#if defined(XYF_SIM)
    return xyf_sim::ble_observe();
#else
    return true;
#endif
}

// Stock 1.2.1, 88a07e4a: the last successful 512-byte read went into one of two buffers.
// The pointer at 11802f50 names it, 11802f4c names its predecessor. Refuse inconsistent static fields.
static uint32_t append(uint8_t* data, uint32_t length) {
    if (!enabled() || !length || length > catalog::max_bytes) return length;
    uint8_t* out = data + length;
    out[0] = 'B';
    out[1] = 'C';
    out[2] = 1;
    out[3] = 0xff; // unknown
    for (uint32_t i = 4; i < bytes; ++i) out[i] = 0;
    const uint32_t at = *XYF_PTR(const volatile uint32_t*, 0x11802f50u);
    const uint32_t before = *XYF_PTR(const volatile uint32_t*, 0x11802f4cu);
    if ((at != 0x11802f80u && at != 0x11803180u) || before != (at == 0x11802f80u ? 0x11803180u : 0x11802f80u))
        return length + bytes;
    const volatile uint8_t* now = XYF_PTR(const volatile uint8_t*, at);
    const volatile uint8_t* last = XYF_PTR(const volatile uint8_t*, before);
    if (now[33] > 1 || now[192] < 6 || now[192] > 8 || last[192] != now[192]) return length + bytes;
    for (uint32_t i = 249; i <= 252; ++i)
        if (now[i] != last[i]) return length + bytes;
    out[3] = now[33];
    for (uint32_t i = 0; i < 4; ++i) out[4 + i] = now[249 + i];
    return length + bytes;
}

// Diagnostic trailer outside the catalog. Its data is informational only. The catalog's own CRC still applies.
static uint32_t take(const uint8_t* data, uint32_t length) {
    if (!enabled() || length < bytes || length > catalog::max_bytes + bytes) return length;
    const uint8_t* p = data + length - bytes;
    if (p[0] != 'B' || p[1] != 'C' || p[2] != 1) return length;
    if (p[3] > 1) {
        xy_forever::usb_menu::menu_log_event("eMMC cache unknown");
        XYF_SIM_LOG("eMMC cache unknown");
    } else {
        uint32_t size = 0;
        for (uint32_t i = 0; i < 4; ++i) size |= uint32_t(p[i + 4]) << (8 * i);
        char number[11];
        decimal_text(number, size);
        xy_forever::usb_menu::menu_log_event("eMMC cache", p[3] ? "on" : "off", number, "Kbit");
        XYF_SIM_LOG("eMMC cache %s %s Kbit", p[3] ? "on" : "off", number);
    }
    return length - bytes;
}
}}
#endif
