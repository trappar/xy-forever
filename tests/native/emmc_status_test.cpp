#include "doctest.h"
#include "link/emmc_query.hpp"
#include "emmc_fake.hpp"

namespace {
namespace card = xyf::emmc_status;
using Base = emmc_transport_mock::Bus;
struct Status : Base {
    uint32_t calls = 0, turns = 0, high = 0, complete = 2, step = 1, sticky = 1;
    uint32_t raw_error = 0, command_flip = 0;
    bool stuck = false, fast = false, reverse = false, late = false, early_done = false;
    bool mask_error = false, masked_irq = false, argument_fault = false, irq_lost = false;
    bool late_time = false, mask_changed = false;
    volatile uint32_t used = 0;
    Status() { cmd = 0x2000204c; }
    uint32_t now_ms() {
        if (!(calls == 3 && stuck)) clock += step;
        return clock;
    }
    void mask_irq() {
        REQUIRE(calls++ == 0);
        if (!mask_error) mask_bits = 0;
        if (masked_irq) latch = 0x100; // timeout consumed by the stock interrupt on entry
    }
    void set_rca() {
        REQUIRE(calls++ == 1);
        REQUIRE(mask_bits == 0);
        if (argument_fault) raw = 4;
    }
    void send_status() {
        REQUIRE(calls++ == 2);
        REQUIRE(mask_bits == 0);
        cmd = 0x2000214d;
    }
    uint32_t mmr(uint32_t at) {
        switch (at) {
        case 0x2007602c:
            ++mmrs;
            if (calls != 3) return cmd;
            ++turns;
            return (cmd ^ command_flip) | (turns <= high || (reverse && turns == 2) ? 1u << 31 : 0);
        case 0x20076044:
            if (calls == 3 && (fast || turns >= complete)) {
                raw = 4 | raw_error;
                if (irq_lost) latch = 0x100;
                if (mask_changed) mask_bits = 0xffc2;
                if (late && reads) raw |= 2;
            }
            if (early_done && calls == 0 && samples == 1) raw = 4;
            return raw | sticky;
        case 0x20076030:
            REQUIRE(calls == 3);
            REQUIRE(raw == 4);
            ++reads;
            if (late_time) clock += card::limit_ms;
            return response;
        default: return Base::mmr(at);
        }
    }
    card::Report run(bool safe = true) {
        card::Report out = {};
        out.flags = card::once(*this, out, safe, used);
        CHECK_FALSE(invalid);
        CHECK(ack == 0);
        CHECK(requests == 0); // no generic command submission
        return out;
    }
};
TEST_CASE("CMD13: preserve sticky card detect, observe acceptance even when START clears immediately") {
    for (unsigned i = 0; i != 4; ++i) {
        Status bus;
        bus.clock = 0xfffffffbu;
        if (i & 1) {
            bus.sticky = 0;
            bus.cmd = 0x20002251;
        }
        bus.high = (i >> 1) * 3;
        bus.complete = bus.high + 2;
        const auto r = bus.run();
        CHECK(r.flags == 0);
        CHECK(r.command == 0x2000214d);
        CHECK(r.response == 0x900);
        CHECK(r.raw == (4u | bus.sticky));
        CHECK((r.mask == 0 && r.irq == 0));
        CHECK(bus.reads == 1);
        CHECK(bus.calls == 3);
        const auto count = bus.mmrs;
        CHECK(bus.run().flags == card::repeated);
        CHECK(bus.calls == 3);
        CHECK(bus.mmrs == count);
    }
}
TEST_CASE("CMD13: no controller access without the expected card, owner and read-only gate") {
    for (unsigned i = 0; i != 6; ++i) {
        Status bus;
        if (i == 1) bus.role = 1;
        if (i == 2) bus.type = 0;
        if (i == 3) bus.address = 1;
        if (i == 4) bus.partition = 1;
        if (i == 5) bus.cache = 0;
        CHECK(bus.run(i != 0).flags == (i ? card::initial : card::unsafe));
        CHECK(bus.mmrs == 0);
        CHECK(bus.calls == 0);
    }
}
TEST_CASE("CMD13: require an idle transmitter and stable IRQ handoff before sending") {
    for (unsigned i = 0; i != 11; ++i) {
        Status bus;
        if (i == 0) bus.cmd = 0x2000214d; // old CMD13
        if (i == 1) bus.raw = 4;
        if (i == 2) bus.dma = 0x80;
        if (i == 3) bus.xfer = 512;
        if (i == 4) bus.early_done = true;
        if (i == 5) bus.mask_bits = 0;
        if (i == 6) bus.cmd |= 1u << 31;
        if (i == 7) bus.cmd |= 1u << 9;
        if (i == 8) bus.mask_error = true;
        if (i == 9) bus.masked_irq = true;
        if (i == 10) bus.argument_fault = true;
        CHECK(bus.run().flags != 0);
        CHECK(bus.calls == (i < 8 ? 0u : i < 10 ? 1u : 2u));
        CHECK(bus.reads == 0);
    }
}
TEST_CASE("CMD13: never trust an immediate completion, lost command, stale timeout or changed mask") {
    for (unsigned i = 0; i != 8; ++i) {
        Status bus;
        if (i == 0) bus.fast = true;
        if (i == 1) bus.high = 2;
        if (i == 2) bus.reverse = true;
        if (i == 3) bus.command_flip = 1u << 8;
        if (i == 4) bus.command_flip = 1;
        if (i == 5) bus.raw_error = 0x100;
        if (i == 6) bus.irq_lost = true;
        if (i == 7) bus.mask_changed = true;
        const auto r = bus.run();
        CHECK(r.flags != 0);
        CHECK(bus.calls == 3);
        CHECK(bus.reads == 0);
        CHECK(r.response == 0);
    }
}
TEST_CASE("CMD13: every additional raw event and every unexpected R1 status bit fails") {
    for (unsigned bit = 0; bit != 32; ++bit) {
        if (bit != 2) {
            Status bus;
            bus.sticky = 0;
            bus.raw_error = 1u << bit;
            CHECK(bus.run().flags == card::failed);
            CHECK(bus.reads == 0);
        }
        Status bus;
        bus.response ^= 1u << bit;
        CHECK(bus.run().flags == card::not_ready);
        CHECK(bus.reads == 1);
    }
}
TEST_CASE("CMD13: bounded on no completion or frozen clock and fail closed on a late event") {
    for (unsigned i = 0; i != 4; ++i) {
        Status bus;
        if (!i) bus.late = true;
        if (i == 1) bus.late_time = true;
        if (i > 1) bus.complete = 0xffffffff;
        if (i == 3) bus.stuck = true;
        const auto r = bus.run();
        CHECK(r.flags == (i ? card::timeout : card::changed));
        CHECK(r.response == 0);
        CHECK(bus.calls == 3);
        if (i == 3) CHECK(bus.turns == card::polls);
    }
}
}
