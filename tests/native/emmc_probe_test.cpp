#include "doctest.h"
#include "link/emmc_sample.hpp"
#include "emmc_fake.hpp"

namespace {
using namespace xyf::emmc_probe;
using emmc_transport_mock::Bus;

TEST_CASE("eMMC observation: only known controller registers and fixed retained fields, no live operation") {
    Bus b;
    const auto r = inspect(b, true);
    CHECK(r.flags == 0);
    CHECK(r.command == 0x20002251);
    CHECK(r.card == 0x01c05a7e);
    CHECK(r.cache_kbit == 1024);
    CHECK(b.mmrs == 10);
    CHECK(b.reads == 0); // never interpret the response to a different command
    CHECK_FALSE(b.invalid);
    CHECK((b.requests == 0 && b.masks == 0 && b.ack == 0));
}

TEST_CASE("eMMC observation: no controller read unless context, card, partition and cached addresses check") {
    for (unsigned i = 0; i < 12; ++i) {
        Bus b;
        if (i == 1) b.role = 1;
        if (i == 2) b.handle = 0;
        if (i == 3) b.type = 4;
        if (i == 4) b.address = 0;
        if (i == 5) b.first = b.second;
        if (i == 6) b.second = 0xffffffff;
        if (i == 7) b.size = 1;
        if (i == 8) b.revision = 5;
        if (i == 9) b.partition = 1;
        if (i == 10) b.xfer = 512;
        if (i == 11) b.latch = 2;
        const auto r = inspect(b, i != 0);
        CHECK(r.flags != 0);
        CHECK_FALSE(b.invalid);
        CHECK(b.mmrs == 0);
        if (!i) CHECK(b.accesses == 0);
    }
}

TEST_CASE("eMMC observation: reject activity, status changes, IRQ mask changes and controller errors") {
    for (unsigned i = 0; i < 6; ++i) {
        Bus b;
        if (i == 0) b.control |= 1u << 25;
        if (i == 1) b.dma |= 0x80;
        if (i == 2) b.mask_bits |= 4;
        if (i == 3) b.raw = 2;
        if (i == 4) b.cmd |= 1u << 31;
        if (i == 5) b.drift = true;
        const auto r = inspect(b, true);
        CHECK(r.flags != 0);
        if (i == 5) CHECK(r.flags == changed);
        CHECK(b.reads == 0);
    }
}

TEST_CASE("eMMC observation: retained CMD13 summary, reversed buffers, all four cache size bytes") {
    Bus b;
    b.first = 0x11803180;
    b.second = 0x11802f80;
    b.size = b.earlier = 0x1020304;
    b.cmd = 0x2000204d;
    auto r = inspect(b, true);
    CHECK(r.flags == 0);
    CHECK(r.cache_kbit == 0x1020304);
    CHECK((r.card & status_seen));
    CHECK((r.card & status_ready));
    CHECK_FALSE((r.card & crc_requested));
    CHECK(b.reads == 2);
    b.cmd |= 0x100;
    b.response |= 1u << 19;
    r = inspect(b, true);
    CHECK(r.flags == invalid_status);
    CHECK((r.card & crc_requested));
    CHECK_FALSE((r.card & status_ready));
    b.cmd |= 1u << 21;
    CHECK_FALSE((inspect(b, true).card & status_seen));
    CHECK_FALSE(b.invalid);
}
}
