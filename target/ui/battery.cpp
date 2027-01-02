#include "ui/battery.hpp"
#include "platform/clock.hpp"
#include "platform/hw.hpp"
// The battery's questions to the PSoC and the side LED (battery.hpp).
namespace xyf { namespace battery {
// Initialized data, not BSS: the cold link has no zero-initialization.
State state XYF_BOOT_ZERO = {};
namespace { // inside battery: the builder scopes the stock call by its wrapper's name
XYF_STOCK_WRAPPER
const uint32_t psoc_link = 0x88a522ccu;  // the stock PSoC handler's link (0x88a522c8 + 4)
const uint32_t stock_led = 0x8807d7c8u;  // the colour stock's own LED code sent last: r, g, b (88a25700)
const uint32_t power_state = 0x88a1cdb4u; // the PSoC's power state as stock keeps it: 0x10 on (else the LED is stock's)
uint32_t led_sent XYF_DATA = led_none; // the colour sent last
uint32_t enabled XYF_DATA = 0;
uint32_t led_over XYF_DATA = 0; // stock_led then: another one means stock sent its own since

// Sends a message and waits for nothing: stock's own call for it, with the arguments its battery request has
// (88a1cd0c): no flag, the default routes. The function lies in L1 instruction memory, which data loads cannot read, so
// no CRC covers it: the build allows it by its address (xyf_build.py BATTERY_L1_CALLS).
void send(uint32_t type, const uint8_t* payload, uint32_t length) {
    stock<0x11a070c0u, void>(psoc_link, type, payload, length, 0u, 0xffu, 0xffu);
}
uint32_t stock_color() {
    const volatile uint8_t* const c = XYF_PTR(const volatile uint8_t*, stock_led);
    return uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | c[2];
}
// The LED message of stock's 88a25700, without its record of the last colour: stock's code then sees its own colour
// unchanged and sends nothing at each battery answer.
void led_pass(uint32_t now) {
    if (!known(state, now) || *XYF_PTR(const volatile uint32_t*, power_state) != 0x10u) return;
    const uint32_t color = led(state), stock_now = stock_color();
    if (color == led_sent && stock_now == led_over) return;
    const uint8_t message[4] = {3, uint8_t(color >> 16), uint8_t(color >> 8), uint8_t(color)};
    send(ask_led, message, sizeof(message));
    led_sent = color;
    led_over = stock_now;
}
}

void start(bool on) {
    for (uint32_t i = 0; i != sizeof(state) / 4; ++i) reinterpret_cast<uint32_t*>(&state)[i] = 0;
    changed(state, clock::ms()); // the port may still be settling: read at once and again then
    led_sent = led_none;
    enabled = on ? 1u : 0u;
}
void take(uint32_t type, uint32_t payload, uint32_t length) {
#if defined(XYF_BLE_PAGE) || defined(XYF_SIM)
    if (!valid_update_reply(state, type, XYF_PTR(const volatile uint8_t*, payload), length)) return;
#endif
    frame(state, type, XYF_PTR(const volatile uint8_t*, payload), length, clock::ms());
}
void pass(uint32_t bus, bool quiet) {
    if (!enabled) return;
    const uint32_t now = clock::ms();
    if (due(state, now, bus)) {
        send(ask_battery, 0, 0);
        send(ask_power, 0, 0);
    }
    if (correct(state, now, quiet)) send(ask_roles, 0, 0);
    led_pass(now);
}
uint32_t mark() { return known(state, clock::ms()) ? mark(state) : 0u; }
const char* warning() { return known(state, clock::ms()) && state.stays ? warning_text : 0; }
uint32_t view() { return mark() | (warning() ? 0x100u : 0u); }
}}
