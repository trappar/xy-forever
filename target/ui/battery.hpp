#ifndef XYF_BATTERY_HPP
#define XYF_BATTERY_HPP
#include <stdint.h>
#include "ui/pages.hpp"
// The battery and the side LED while B's menu runs. The PSoC runs the charger, the fuel gauge and the USB-C port on its
// own; the menu asks it for two readings with stock's own two questions, and never changes charging or a limit:
//  - 0x36, answered by 0x37: {battery present, percent, temperature C, current mA (int16), voltage mV}, big-endian; the
//    current is what goes into the battery (negative: out of it);
//  - 0x33, answered by 0x35: {status, input limit in 10 mA}; status 0: the OP-XY takes power (or has no cable), 1: it
//    supplies the computer.
// Both are sent without waiting (pass); the answers come into the stock receive queue, which the knob reader walks after
// each stock poll (knob_input.cpp gives them to take). Asked at the menu's start, each every_ms, and when USB changes (a
// bus reset, or the PSoC's own 0x4d) at once and again once the port has settled.
// The LED follows the stock OS's rule (led). The bootloader's own, which the menu runs under, is green or red alone.
// While the OP-XY powers the computer the menu sends stock's 0x96: the PSoC drops the USB-C port and agrees the roles
// anew, trying to take power first. USB is gone for over a second, so only while nothing uses it (pass quiet), and at
// most max_tries times for one connection: a device that can only take power refuses each time (correct).
// Everything here but start, take and pass is pure and header-only (static: an inline, weak function is a register call
// on Blackfin).
namespace xyf { namespace battery {
static const uint32_t ask_battery = 0x36, ask_power = 0x33, ask_led = 0x40, ask_roles = 0x96; // to the PSoC
static const uint32_t says_battery = 0x37, says_power = 0x35, says_usb = 0x4d; // from it
static const uint32_t every_ms = 60000;   // between readings
static const uint32_t retry_ms = 5000;    // while one has no answer
static const uint32_t settle_ms = 3000;   // after a USB change: the port's role is agreed by then
static const uint32_t gap_ms = 500;       // never closer together (a cable's bus resets come in bursts)
static const uint32_t own_ms = 10000;     // a USB change this soon after our 0x96 is its own, not a new connection
static const uint32_t max_tries = 3;
static const uint32_t stale_ms = 180000;  // a reading older than this says nothing any more
static const uint32_t low_percent = 15, full_percent = 90; // the LED's red below, its orange below (the stock OS's)

enum Known : uint32_t { knows_battery = 1, knows_power = 2, knows_all = 3 };
struct State {
    uint32_t known;       // Known bits: what has been read
    uint32_t battery_ms, power_ms; // when
    uint32_t percent;     // 0..100
    int32_t current_ma;   // into the battery (negative: out of it)
    uint32_t voltage_mv;
    int32_t temperature_c;
    uint32_t supplies;    // 1: the OP-XY powers the computer (set_supplies alone writes it)
    uint32_t stays;       // it still did once the port had settled: the warning
    uint32_t limit_ma;    // the input limit while it takes power
    // the questions
    uint32_t asked, asked_ms; // asked once; when last
    uint32_t bus;         // the USB bus resets seen
    uint32_t changed_ms;  // the last USB change
    uint32_t again;       // readings still to make for it: 2 at once, 1 once settled
    uint32_t tries, tried_ms; // the 0x96 sent for this connection; when last
};
enum Color : uint32_t {
    led_none = 0,
    led_orange = 0x965300u,
    led_green = 0x00c800u,
    led_red = 0xc80000u
}; // r << 16 | g << 8 | b

// Whether a reading of both is there and fresh.
static inline bool known(const State& s, uint32_t now) {
    return s.known == knows_all && now - s.battery_ms < stale_ms && now - s.power_ms < stale_ms;
}
static inline bool charging(const State& s) { return !s.supplies && s.current_ma > 0; }
// The side LED: orange while charging below 90 %, red below 15 %, else green. The power's direction has no colour of its
// own: red means a low battery and nothing else.
static inline uint32_t led(const State& s) {
    if (charging(s) && s.percent < full_percent) return led_orange;
    return !charging(s) && s.percent < low_percent ? led_red : led_green;
}
// The one place the power's direction becomes known, at each answer to ask_power (correct acts on it).
static inline void set_supplies(State& s, bool supplies) {
    s.supplies = supplies ? 1u : 0u;
    if (!supplies) s.stays = 0;
    else if (s.power_ms - s.changed_ms >= settle_ms) s.stays = 1;
}

// The mark: the nearest sixth (one at least), whether it charges, and low by the LED's own rule.
static inline uint32_t mark(const State& s) {
    static const uint8_t from[ui::battery_steps - 1] = {25, 42, 59, 75, 92};
    uint32_t steps = 1;
    for (; steps != ui::battery_steps && s.percent >= from[steps - 1]; ++steps) {}
    return steps | (charging(s) ? uint32_t(ui::battery_charging) : 0u) |
           (led(s) == led_red ? uint32_t(ui::battery_low) : 0u);
}
// USB changed: read again. Not by our own 0x96: a new connection, with its own tries.
static inline void changed(State& s, uint32_t now) {
    s.changed_ms = now;
    s.again = 2;
    if (now - s.tried_ms >= own_ms) s.tries = 0;
}
// Refuse stale authorization if a malformed reply follows a valid one. Stock reads the first byte as 0: no battery,
// 2: charging, anything else: a battery; its power controller sends 0 or 1 (docs/hardware/battery.md).
static inline bool valid_update_reply(State& s, uint32_t type, const volatile uint8_t* p, uint32_t length) {
    if (type == says_battery && (length != 7 || p[0] - 1u > 1u || p[1] > 100 || !(p[5] | p[6])))
        s.known &= ~uint32_t(knows_battery);
    else if (type == says_power && (length != 2 || p[0] > 1)) s.known &= ~uint32_t(knows_power);
    else return true;
    return false;
}
// A frame from the PSoC (p: its payload, length bytes). True: it was one of the two answers, or says USB changed.
static inline bool frame(State& s, uint32_t type, const volatile uint8_t* p, uint32_t length, uint32_t now) {
    if (type == says_battery && length >= 7) {
        if (!p[0] || p[1] > 100) { // no battery, or no gauge
            s.known &= ~uint32_t(knows_battery);
            return true;
        }
        s.percent = p[1];
        s.temperature_c = int8_t(p[2]);
        s.current_ma = int16_t(uint16_t(p[3] << 8 | p[4]));
        s.voltage_mv = uint32_t(p[5]) << 8 | p[6];
        s.battery_ms = now;
        s.known |= knows_battery;
        return true;
    }
    if (type == says_power && length >= 2) {
        s.limit_ma = p[0] ? 0u : p[1] * 10u;
        s.power_ms = now;
        s.known |= knows_power;
        set_supplies(s, p[0] != 0);
        return true;
    }
    if (type != says_usb) return false;
    changed(s, now);
    return true;
}
static inline bool answered(const State& s) {
    return s.known == knows_all && int32_t(s.battery_ms - s.asked_ms) >= 0 && int32_t(s.power_ms - s.asked_ms) >= 0;
}
// A recent pair from this USB connection, after role negotiation settled.
static inline bool settled(const State& s, uint32_t now, uint32_t bus) {
    return known(s, now) && answered(s) && s.asked && !s.again && s.asked_ms - s.changed_ms >= settle_ms &&
           now - s.power_ms < 10000 && now - s.battery_ms < 10000 && s.bus == bus;
}
// The separate mode-only diagnostic retains its original qualification thresholds.
static inline bool probe_power(const State& s, uint32_t now, uint32_t bus) {
    return settled(s, now, bus) && !s.supplies && s.limit_ma >= 500 && s.current_ma >= 0 && s.percent >= 30;
}
// 0x35 status zero can mean no cable. A positive input limit by itself does not establish incoming power.
static inline bool update_allowed(uint32_t percent, int32_t current_ma, bool supplies, uint32_t limit_ma) {
    return percent <= 100 && (percent > 50 || (!supplies && limit_ma && current_ma > 0));
}
static inline bool update_power(const State& s, uint32_t now, uint32_t bus) {
    return settled(s, now, bus) && update_allowed(s.percent, s.current_ma, s.supplies, s.limit_ma);
}
// Whether to ask now. bus: the USB bus resets so far.
static inline bool due(State& s, uint32_t now, uint32_t bus) {
    if (bus != s.bus) {
        s.bus = bus;
        changed(s, now);
    }
    const uint32_t since = now - s.asked_ms;
    const bool ask = !s.asked || since >= (answered(s) ? every_ms : retry_ms) || (s.again == 2 && since >= gap_ms) ||
                     (s.again == 1 && now - s.changed_ms >= settle_ms);
    if (!ask) return false;
    if (s.again) s.again = s.again == 2 && now - s.changed_ms < settle_ms ? 1u : 0u;
    s.asked = 1;
    s.asked_ms = now;
    return true;
}
// Whether to send 0x96 now: a reading made once the port had settled says the OP-XY powers the computer, nothing uses
// USB (quiet), and tries are left. The next reading comes once the port has settled again.
static inline bool correct(State& s, uint32_t now, bool quiet) {
    if (!quiet || !known(s, now) || !s.supplies || s.tries == max_tries ||
        now - s.changed_ms < settle_ms + (now - s.power_ms))
        return false;
    ++s.tries;
    s.tried_ms = s.changed_ms = now;
    s.again = 1;
    return true;
}
extern State state;
// The menu opened: nothing is known yet. on: the stock code is the known one (else nothing is ever sent).
void start(bool on);
// A frame of the stock receive queue, by the address of its payload.
void take(uint32_t type, uint32_t payload, uint32_t length);
// Each menu pass, after the stock poll: the questions that are due, 0x96 (quiet: USB may go for a moment), and the LED
// when its colour changes.
void pass(uint32_t bus, bool quiet);
// What the screen shows: the battery mark (0: not known) and the line while the OP-XY powers the computer (0: none).
uint32_t mark();
const char* warning();
static const char warning_text[] = "The OP-XY is charging your computer: replug USB.";
// Changes with either.
uint32_t view();
}}
#endif
