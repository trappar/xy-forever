// target/ui/battery.hpp: the PSoC's answers, the LED's rule, and when the menu asks, on a driven clock.
#include "doctest.h"
#include <cstring>
#include <initializer_list>
#include "ui/battery.hpp"
using namespace xyf;

static void reading(battery::State& s, int percent, int ma, bool supplies, uint32_t now) {
    const uint8_t cell[7] = {1, uint8_t(percent), 31, uint8_t(uint16_t(ma) >> 8), uint8_t(ma), 0x0f, 0xd2};
    const uint8_t power[2] = {uint8_t(supplies), uint8_t(supplies ? 0 : 120)};
    REQUIRE(battery::frame(s, battery::says_battery, cell, 7, now));
    REQUIRE(battery::frame(s, battery::says_power, power, 2, now));
}

TEST_CASE("battery: both answers make a reading, signed and big-endian; it goes stale") {
    battery::State s = {};
    CHECK(!battery::known(s, 0));
    reading(s, 82, -970, true, 1000);
    CHECK(battery::known(s, 1000));
    CHECK((s.percent == 82 && s.current_ma == -970 && s.voltage_mv == 4050 && s.temperature_c == 31));
    CHECK((s.supplies == 1 && s.limit_ma == 0));
    reading(s, 82, 640, false, 1000);
    CHECK((s.current_ma == 640 && s.supplies == 0 && s.limit_ma == 1200));
    CHECK(battery::known(s, 1000 + battery::stale_ms - 1));
    CHECK(!battery::known(s, 1000 + battery::stale_ms));
}

TEST_CASE("battery: a short answer, no battery or no gauge is no reading; other frames are left alone") {
    battery::State s = {};
    const uint8_t absent[7] = {0, 50, 20, 0, 0, 0, 0}, no_gauge[7] = {1, 255, 20, 0, 0, 0, 0};
    CHECK(!battery::frame(s, battery::says_battery, absent, 6, 0));
    CHECK(!battery::frame(s, 0x42, absent, 7, 0));
    reading(s, 50, 0, false, 0);
    CHECK(battery::frame(s, battery::says_battery, absent, 7, 0));
    CHECK(!battery::known(s, 0));
    reading(s, 50, 0, false, 0);
    CHECK(battery::frame(s, battery::says_battery, no_gauge, 7, 0));
    CHECK(!battery::known(s, 0));
}

TEST_CASE("battery: the LED is the stock OS's: orange charging below 90 %, red below 15 %, else green") {
    const struct {
        int percent, ma;
        bool supplies;
        uint32_t color;
    } cases[] = {
        {89, 500, false, battery::led_orange}, {90, 500, false, battery::led_green},
        {10, 500, false, battery::led_orange}, {100, 0, false, battery::led_green},
        {50, -300, false, battery::led_green}, {15, -300, false, battery::led_green},
        {14, -300, false, battery::led_red},   {60, -970, true, battery::led_green}, // no colour for the direction
        {14, -970, true, battery::led_red},
    };
    for (const auto& c : cases) {
        battery::State s = {};
        reading(s, c.percent, c.ma, c.supplies, 0);
        CAPTURE(c.percent);
        CAPTURE(c.ma);
        CHECK(battery::led(s) == c.color);
    }
}

TEST_CASE("battery: the mark's steps, charging and low") {
    struct Case {
        int percent, ma;
        bool supplies;
        uint32_t mark;
    };
    using namespace xyf::ui;
    for (const Case& c :
         {Case{0, -300, false, 1 | battery_low}, Case{14, -300, false, 1 | battery_low},
          Case{14, 300, false, 1 | battery_charging}, Case{14, -300, true, 1 | battery_low}, Case{15, -300, false, 1},
          Case{24, 0, false, 1}, Case{25, 0, false, 2}, Case{50, 640, false, 3 | battery_charging},
          Case{61, -900, true, 4}, Case{91, 0, false, 5}, Case{92, 0, false, 6}, Case{100, 0, false, 6}}) {
        battery::State s = {};
        reading(s, c.percent, c.ma, c.supplies, 0);
        CAPTURE(c.percent);
        CHECK(battery::mark(s) == c.mark);
    }
}

TEST_CASE("battery: asked at the start, each minute, sooner without an answer") {
    battery::State s = {};
    CHECK(battery::due(s, 100, 0));
    CHECK(!battery::due(s, 100, 0));
    CHECK(!battery::due(s, 100 + battery::retry_ms - 1, 0));
    CHECK(battery::due(s, 100 + battery::retry_ms, 0)); // no answer
    const uint32_t asked = 100 + battery::retry_ms;
    reading(s, 82, 640, false, asked + 5);
    CHECK(!battery::due(s, asked + battery::every_ms - 1, 0));
    CHECK(battery::due(s, asked + battery::every_ms, 0));
}

TEST_CASE("battery: a USB change is read at once and once more when the port has settled") {
    for (int by_frame = 0; by_frame != 2; ++by_frame) {
        battery::State s = {};
        CHECK(battery::due(s, 0, 0));
        reading(s, 82, 640, false, 5);
        uint32_t bus = 0;
        if (by_frame) CHECK(battery::frame(s, battery::says_usb, nullptr, 0, 10000));
        else ++bus;
        CHECK(battery::due(s, 10000, bus));
        reading(s, 82, -970, true, 10005);
        CHECK(!s.stays); // the port may still change its role
        CHECK(!battery::due(s, 10000 + battery::settle_ms - 1, bus));
        CHECK(battery::due(s, 10000 + battery::settle_ms, bus));
        reading(s, 82, -970, true, 10005 + battery::settle_ms);
        CHECK(s.stays);
        CHECK(!battery::due(s, 10000 + 2 * battery::settle_ms, bus)); // then each minute again
    }
}

TEST_CASE("battery: a Bluetooth update needs answers to a request made after USB settled") {
    battery::State s = {};
    CHECK(battery::due(s, 10000, 1));
    reading(s, 80, 600, false, 10005);
    CHECK(!battery::update_power(s, 11200, 1));
    s.asked = 0; // even a forced refresh must not authorize an early confirmation
    CHECK(battery::due(s, 11200, 1));
    reading(s, 80, 600, false, 11205);
    CHECK(!battery::update_power(s, 13000, 1));
    s.asked = 0;
    CHECK(battery::due(s, 13000, 1));
    reading(s, 80, 600, false, 13005);
    CHECK(battery::update_power(s, 13005, 1));
    CHECK(!battery::update_power(s, 13005, 2));
    CHECK(!battery::update_power(s, 23005, 1));
}

TEST_CASE("battery: only a battery above 50 percent or actual incoming power permits the update") {
    battery::State s = {};
    REQUIRE(battery::due(s, 3100, 0));
    for (int percent : {0, 29, 49, 50, 51, 100}) {
        for (int ma : {-1, 0, 1}) {
            for (bool supplies : {false, true}) {
                CAPTURE(percent);
                CAPTURE(ma);
                CAPTURE(supplies);
                reading(s, percent, ma, supplies, 3110);
                CHECK(battery::update_power(s, 3111, 0) == (percent > 50 || (!supplies && ma > 0)));
                CHECK(battery::probe_power(s, 3111, 0) == (percent >= 30 && !supplies && ma >= 0));
                s.limit_ma = 0; // non-export alone does not show that a cable is plugged in
                CHECK(battery::update_power(s, 3111, 0) == (percent > 50));
            }
        }
    }
    reading(s, 50, 1, false, 3200);
    s.limit_ma = 100;
    CHECK(battery::update_power(s, 3200, 0));
    CHECK(!battery::probe_power(s, 3200, 0));
    s.known = battery::knows_power; // absent battery
    CHECK(!battery::update_power(s, 3200, 0));
    reading(s, 80, -10, false, 3300);
    s.known = battery::knows_battery;
    CHECK(!battery::update_power(s, 3300, 0));
    reading(s, 255, 600, false, 3310); // unavailable gauge
    CHECK(!battery::update_power(s, 3310, 0));
    reading(s, 51, -10, false, 3320);
    CHECK(battery::update_power(s, 13319, 0));
    s.battery_ms = 13320;
    CHECK(!battery::update_power(s, 13320, 0)); // stale USB
    s.power_ms = 13320;
    s.battery_ms = 3320;
    CHECK(!battery::update_power(s, 13320, 0)); // stale battery
    reading(s, 99, 0, false, 13320);
    uint8_t charging[7] = {1, 49, 31, 0, 30, 0x0f, 0xd2};
    CHECK(battery::valid_update_reply(s, battery::says_battery, charging, 7));
    charging[0] = 2; // stock also knows 2, charging
    CHECK(battery::valid_update_reply(s, battery::says_battery, charging, 7));
    for (int invalid : {0, 3, 255}) {
        charging[0] = uint8_t(invalid);
        CHECK(!battery::valid_update_reply(s, battery::says_battery, charging, 7));
        CHECK(!battery::update_power(s, 13320, 0));
        reading(s, 99, 0, false, 13320);
    }
    const uint8_t bad_role[2] = {2, 120};
    CHECK(!battery::valid_update_reply(s, battery::says_power, bad_role, 2));
    CHECK(!battery::update_power(s, 13320, 0));
    reading(s, 99, 0, false, 13320);
    CHECK(!battery::valid_update_reply(s, battery::says_battery, nullptr, 0));
    CHECK(!battery::update_power(s, 13320, 0));
    reading(s, 50, 40, false, 13321);
    battery::changed(s, 13322);
    CHECK(!battery::update_power(s, 13322, 0));
}

TEST_CASE("battery: a burst of bus resets asks at most every gap_ms") {
    battery::State s = {};
    CHECK(battery::due(s, 0, 0));
    uint32_t asked = 0;
    for (uint32_t t = 1; t <= 2000; ++t) {
        reading(s, 82, 640, false, t);
        asked += battery::due(s, t, t) ? 1 : 0;
    }
    CHECK(asked == 2000 / battery::gap_ms);
}

// A device on the port, a pass every 100 ms: after `right` 0x96 (0: never) the OP-XY takes power. Each 0x96 changes USB
// at once and again 1.3 s later. The 0x96 sent up to `until`.
struct Port {
    battery::State s = {};
    uint32_t now = 0, bus = 0, sent = 0, right = 0, back = 0;
    bool supplies = true, quiet = true;
    explicit Port(uint32_t turns) : right(turns) { battery::changed(s, 0); }
    uint32_t run(uint32_t until) {
        const uint32_t before = sent;
        for (; now < until; now += 100) {
            if (back && now >= back) {
                ++bus;
                back = 0;
            }
            if (battery::due(s, now, bus)) reading(s, 60, supplies ? -300 : 600, supplies, now);
            if (!battery::correct(s, now, quiet)) continue;
            if (++sent == right) supplies = false;
            battery::frame(s, battery::says_usb, nullptr, 0, now);
            back = now + 1300;
        }
        return sent - before;
    }
};

TEST_CASE("battery: 0x96 until the OP-XY takes power, at most 3 for a connection, none while USB is used") {
    CHECK(Port(1).run(600000) == 1);
    CHECK(Port(3).run(600000) == 3);
    Port right(0);
    right.supplies = false;
    CHECK(right.run(600000) == 0);

    Port never(0);
    CHECK(never.run(battery::settle_ms) == 0); // not before the port has settled
    CHECK(never.run(600000) == 3); // its own USB changes give no new tries
    CHECK(never.s.supplies == 1);
    ++never.bus; // replugged
    CHECK(never.run(1200000) == 3);

    Port used(1);
    used.quiet = false;
    CHECK(used.run(600000) == 0);
    used.quiet = true;
    CHECK(used.run(600200) == 1);
}

TEST_CASE("battery: no 0x96 without a fresh reading") {
    battery::State s = {};
    CHECK(!battery::correct(s, 50000, true));
    reading(s, 60, -300, true, 50000);
    CHECK(!battery::correct(s, 50000 + battery::stale_ms, true));
    CHECK(battery::correct(s, 50001, true));
    CHECK(!battery::correct(s, 60000, true)); // not on the reading before it
}
