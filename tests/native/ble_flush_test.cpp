#include "doctest.h"
#include "link/ble_flush.hpp"

namespace {
using namespace xyf::ble_flush;
// One request at a time, with one empty poll before each completion. The first status after the switch
// can already be ready. No busy interval is required by this script.
struct Script {
    uint32_t ms = 0, issued = 0, polls = 0, delay = 1;
    uint32_t fail = 0, flip = 0, stale = 0, stop = 0;
    bool outstanding = false, silent = false;
    Reply reply = {};
    uint32_t now_ms() const { return ms; }
    bool issue(Command cmd, uint32_t arg, uint32_t id) {
        REQUIRE_FALSE(outstanding);
        ++issued;
        REQUIRE(issued <= 4);
        REQUIRE(id == issued);
        const bool flush = issued == 2;
        CHECK(uint32_t(cmd) == (flush ? 6u : 13u));
        CHECK(arg == (flush ? 0x03200100u : 0x12340000u));
        if (stop == issued) return false;
        outstanding = true;
        reply = {id, uint32_t(cmd), 48, 0x900, true, false};
        return true;
    }
    Reply poll() {
        if (!outstanding) FAIL("poll without an outstanding command");
        ++polls;
        ms += delay;
        if (silent) return {};
        if (polls & 1) {
            if (fail == issued) return {0, 0, 0, 0, false, true};
            return {};
        }
        outstanding = false;
        if (flip && issued == 2) reply.status ^= flip;
        if (issued == stale) reply.serial = 1;
        return reply;
    }
};

TEST_CASE("eMMC flush: ordered fresh replies, a wrapped clock, and only one switch") {
    Script port;
    Session s = {};
    port.ms = 0xfffffffdu;
    CHECK(barrier(port, 0x1234, s));
    CHECK_FALSE(s.uncertain);
    CHECK(port.polls == 8);
    CHECK(s.serial == 4);
    CHECK(simulate(0, s)); // a second flush on the same controller, this time initially busy after CMD6
    CHECK(s.serial == 9);
}

TEST_CASE("eMMC flush: switch error, permanent busy, missing reply, stale, malformed, CRC and generic error") {
    for (uint32_t fault = 1; fault <= 7; ++fault) {
        CAPTURE(fault);
        Session s = {};
        CHECK_FALSE(simulate(fault, s));
        CHECK(s.uncertain);
        const uint32_t serial = s.serial;
        CHECK_FALSE(simulate(0, s)); // no retry or other command after an uncertain result
        CHECK(s.serial == serial);
    }
}

TEST_CASE("eMMC flush: refused submission or error without done stops at that command") {
    for (uint32_t n = 1; n <= 4; ++n) {
        Script refused, error;
        refused.stop = error.fail = n;
        Session a = {}, b = {};
        CHECK_FALSE(barrier(refused, 0x1234, a));
        CHECK_FALSE(barrier(error, 0x1234, b));
        CHECK(refused.issued == n);
        CHECK(error.issued == n);
    }
}

TEST_CASE("eMMC flush: stale success, a wrong opcode, or a single spurious ready cannot complete") {
    struct Bad : Script {
        Reply poll() {
            Reply r = Script::poll();
            if (r.done && issued == 4) {
                if (mode == 1) r.opcode = 6;
                if (mode == 2) r.status = programming;
                if (mode == 3) r.done = false;
                if (mode == 4) ms = limit_ms;
            }
            return r;
        }
        uint32_t mode;
    };
    for (uint32_t mode = 0; mode <= 4; ++mode) {
        Bad port;
        Session s = {};
        port.mode = mode;
        if (!mode) port.stale = 4;
        CHECK_FALSE(barrier(port, 0x1234, s));
        CHECK(s.uncertain);
    }
}

TEST_CASE("eMMC flush: reject any one-bit corruption of the switch status, including ERROR and SWITCH_ERROR") {
    for (uint32_t bit = 0; bit < 32; ++bit) {
        Script port;
        Session s = {};
        port.flip = 1u << bit;
        CHECK_FALSE(barrier(port, 0x1234, s));
        CHECK(port.issued == 2);
    }
}

TEST_CASE("eMMC flush: no invalid RCA, tag reuse or unlimited wait on a stopped clock") {
    Card port = {};
    Session s = {};
    CHECK_FALSE(barrier(port, 0, s));
    s.serial = 0xffffffffu;
    CHECK_FALSE(barrier(port, 1, s));
    CHECK(port.commands == 0);
    Script silent;
    silent.delay = 0;
    silent.silent = true;
    Session fresh = {};
    CHECK_FALSE(barrier(silent, 0x1234, fresh));
    CHECK(silent.polls == poll_limit);
    CHECK(silent.issued == 1);
}
}
