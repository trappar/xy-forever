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
        CHECK(!battery::due(s, 10000 + battery::settle_ms - 1, bus));
        CHECK(battery::due(s, 10000 + battery::settle_ms, bus));
        reading(s, 82, -970, true, 10005 + battery::settle_ms);
        CHECK(!battery::due(s, 10000 + 2 * battery::settle_ms, bus)); // then each minute again
    }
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
