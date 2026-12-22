// target/ui/usb_pulse.hpp: the USB mark's turns follow the host's work, and stop with it.
#include "doctest.h"
#include "ui/usb_pulse.hpp"
using namespace xyf::usb_pulse;

static uint32_t turns(Pulse& p, uint32_t& now, uint32_t ms, uint32_t& progress, uint32_t each) {
    uint32_t n = 0;
    bool was = p.hollow != 0;
    for (const uint32_t end = now + ms; now != end; ++now) {
        progress += each;
        const bool hollow = step(p, true, progress, now);
        n += hollow != was;
        was = hollow;
    }
    return n;
}

TEST_CASE("usb pulse: solid without work, whatever else is answered") {
    Pulse p = {};
    for (uint32_t now = 0; now != 5000; ++now) CHECK_FALSE(step(p, false, now, now));
}

TEST_CASE("usb pulse: turns while the work advances, at most one each turn_ms") {
    Pulse p = {};
    uint32_t now = 100, progress = 0;
    CHECK(turns(p, now, 2000, progress, 1) == 2000 / turn_ms);
    CHECK_FALSE(step(p, false, progress, now)); // done: solid at once
}

TEST_CASE("usb pulse: files that follow each other closely turn it twice each turn_ms at most, solid after each") {
    Pulse p = {};
    uint32_t turned = 0;
    bool was = false;
    for (uint32_t now = turn_ms; now != turn_ms + 2000; ++now) {
        const bool work = now % 15 < 10, hollow = step(p, work, now, now); // 10 ms of work, 5 ms without
        if (!work) CHECK_FALSE(hollow);
        turned += hollow != was;
        was = hollow;
    }
    CHECK(turned >= 2);
    CHECK(turned <= 2 * (2000 / turn_ms));
}

TEST_CASE("usb pulse: a stalled transfer is held hollow, never turning, until it moves again") {
    for (uint32_t phase = 0; phase != 2; ++phase) { // stopped on a solid or a hollow turn
        Pulse p = {};
        uint32_t now = 0xfffffe00u, progress = 0;       // (the clock wraps)
        turns(p, now, turn_ms * phase + 1, progress, 1);
        CHECK(turns(p, now, stall_ms, progress, 0) <= 1); // at most the turn to hollow
        CHECK(p.hollow == 1);
        CHECK(turns(p, now, 60000, progress, 0) == 0);
        CHECK(p.hollow == 1);
        CHECK(turns(p, now, 1000, progress, 1) >= 1000 / turn_ms);
    }
}
