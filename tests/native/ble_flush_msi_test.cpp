#include "doctest.h"
#include <initializer_list>
#include "link/ble_flush_msi.hpp"
#include "emmc_fake.hpp"

namespace {
using namespace xyf::ble_flush;
using namespace emmc_transport_mock;

TEST_CASE("MSI flush: mask, one command at a time, consume before acknowledging done and restore mask") {
    Bus b;
    Session session = {};
    REQUIRE(msi::flush(b, session));
    CHECK_FALSE(b.invalid);
    CHECK_FALSE(session.uncertain);
    CHECK(b.masks == 2);
    CHECK(b.mask_bits == 0xffc2);
    CHECK(b.requests == 5); // CMD13, CMD6, busy CMD13 and two clean statuses
    CHECK(b.switches == 1);
    CHECK(b.reads == 5);
    CHECK(b.ack == 5);
    CHECK(b.syncs == 12);
}

TEST_CASE("MSI flush: no takeover over a pending transfer, stale completion, missing ownership or disabled cache") {
    for (int prior = 0; prior < 5; ++prior) {
        Bus b;
        if (prior == 0) b.cmd = msi::ep::start;
        if (prior == 1) b.raw = msi::done;
        if (prior == 2) b.latch = 1u << 8;
        if (prior == 3) b.allowed = false;
        if (prior == 4) b.cache = 0;
        Session s = {};
        CHECK_FALSE(msi::flush(b, s));
        CHECK(b.requests == 0);
        CHECK(b.masks == 0);
        CHECK(b.ack == 0);
    }
}

TEST_CASE("MSI flush: reject every simultaneous error or unexpected data event before reading RESP0") {
    for (uint32_t bit = 1; bit <= 15; ++bit) {
        if (bit != 1 && bit != 3 && bit < 6) continue;
        Bus b;
        b.errors = 1u << bit;
        Session s = {};
        CHECK_FALSE(msi::flush(b, s));
        CHECK(b.reads == 1);
        CHECK(b.requests == 2);
        CHECK(b.ack == 1);
    }
}

TEST_CASE("MSI flush: command, IRQ and mask races, bad responses and timeouts make all later operations uncertain") {
    for (unsigned n = lost; n <= switch_error; ++n) {
        CAPTURE(n);
        Bus b;
        b.fault = Fault(n);
        Session s = {};
        CHECK_FALSE(msi::flush(b, s));
        CHECK(s.uncertain);
        CHECK_FALSE(b.invalid);
        CHECK(b.switches <= 1);
        if (n == mask_failed || n == mask_race) CHECK(b.requests == 0);
        else if (n == unmask_failed) CHECK(b.requests == 5);
        else if (n == stale || n == stale_timeout || n == consumed_timeout || n >= spurious) CHECK(b.requests == 4);
        else CHECK(b.requests == 2);
        const uint32_t mmrs = b.mmrs;
        CHECK_FALSE(msi::flush(b, s));
        CHECK(b.mmrs == mmrs);
    }
}

TEST_CASE("MSI flush: only the fixed flush and the selected card's status can reach the controller") {
    Bus b;
    msi::Port<Bus> port = {b, 0, 0};
    CHECK_FALSE(port.issue(Command::flush, flush_arg + 1, 1));
    CHECK_FALSE(port.issue(Command::status, 0, 1));
    CHECK_FALSE(port.issue(Command(8), 0x5a7e0000, 1));
    CHECK(b.mmrs == 0);
}
}

TEST_CASE("MSI flush: stale 0x900 with timeout and transient first-ready ERROR both stop before another status") {
    for (const auto fault : {stale_timeout, consumed_timeout, flush_error}) {
        Bus b;
        b.fault = fault;
        Session s = {};
        CHECK_FALSE(msi::flush(b, s));
        CHECK(s.uncertain);
        CHECK(b.requests == 4);
        CHECK(b.reads == (fault == flush_error ? 4u : 3u));
        CHECK(b.response == 0x900); // even when the next response would have looked normal
        if (fault == stale_timeout) CHECK(b.raw == 0x104);
        if (fault == consumed_timeout) CHECK(b.raw == 4);
    }
}

TEST_CASE("MSI flush: preserve CMD12's sticky card event and grant a second clean handoff") {
    Session session = {};
    for (unsigned pass = 1; pass <= 2; ++pass) {
        Bus bus; // a subsequent caller has completed its own read and close
        bus.cmd = 0x2000204c;
        bus.raw = 1;
        bus.immediate = 0x0e; // immediate acceptance on three distinct transitions
        REQUIRE(msi::flush(bus, session));
        CHECK(bus.ack == 5);
        CHECK(bus.raw == 1);
        CHECK(bus.switches == 1);
        CHECK(bus.mask_bits == 0xffc2);
        CHECK_FALSE(bus.invalid);
        CHECK(session.serial == pass * 5);
    }
}

TEST_CASE("MSI flush: a repeated CMD13 without a distinct start is ambiguous even beside a ready R1") {
    for (unsigned i : {4u, 5u}) {
        Bus bus;
        bus.cmd = 0x2000204c;
        bus.raw = 1;
        bus.immediate = 1u << i;
        Session session = {};
        CHECK_FALSE(msi::flush(bus, session));
        CHECK(session.uncertain);
        CHECK(bus.requests == i);
        CHECK(bus.ack == i - 1);
        CHECK(bus.reads == i - 1);
        CHECK(bus.masks == 1);
    }
}

TEST_CASE("MSI flush: late event after a clean read-back stops the next command and latches uncertainty") {
    for (auto fault : {lost_detect, late_done, after_clear, after_restore, changed_command}) {
        Bus bus;
        bus.cmd = 0x2000204c;
        bus.raw = 1;
        bus.fault = fault;
        Session session = {};
        CHECK_FALSE(msi::flush(bus, session));
        CHECK(session.uncertain);
        CHECK(bus.requests == (fault == after_restore ? 5u : 1u));
        CHECK(bus.ack == (fault == lost_detect ? 0u : bus.requests));
        Bus next;
        CHECK_FALSE(msi::flush(next, session));
        CHECK(next.mmrs == 0);
        CHECK(next.requests == 0);
    }
}

TEST_CASE("MSI flush: refuse a previous active command before masking, even on a later clean bus") {
    for (auto command : {0xa000214du, 0x2000214du, 0x20002146u}) {
        Bus slot;
        Session session = {};
        slot.cmd = command;
        CHECK_FALSE(msi::flush(slot, session));
        CHECK(slot.masks == 0);
        CHECK(slot.requests == 0);
        Bus clean;
        CHECK_FALSE(msi::flush(clean, session));
        CHECK(clean.mmrs == 0);
    }
}
