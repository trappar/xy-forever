#include "doctest.h"
#include "link/ble_flush_msi.hpp"
#include <string>

namespace {
using namespace xyf::ble_flush;
enum class Fault { none, lost, early, stale, irq, late, late_irq, uncleared, silent };

// A scripted MSI bus. Number the replies from observed submissions independently of the caller's tags.
struct Bus {
    Fault fault = Fault::none;
    uint32_t requests = 0, status = 0, irq = 0, errors = 0, cmd = 0, arg = 0, clock = 0, reads = 0;
    std::string trace;
    bool exclusive() const { return fault != Fault::lost || requests < 2; }
    uint32_t now_ms() const { return clock; }
    uint32_t command() {
        trace += 'C';
        return cmd;
    }
    uint32_t raw() {
        trace += 'R';
        if (requests == 2 && fault == Fault::silent) clock += 10000;
        return status;
    }
    uint32_t latched() {
        trace += 'L';
        return irq;
    }
    void argument(uint32_t value) {
        trace += 'A';
        arg = value;
    }
    void submit(uint32_t word) {
        trace += 'S';
        ++requests;
        const bool switching = requests == 2;
        CHECK(arg == (switching ? 0x03200100u : 0x45670000u));
        CHECK(word == (switching ? 0xa0002146u : 0xa000214du)); // short reply with CHKRESPCRC
        cmd = word & ~msi::start;
        status = msi::done;
        if (switching) {
            status |= errors;
            if (fault == Fault::early) cmd = word;
            if (fault == Fault::irq) irq = 1u << 6; // ISR consumed raw RCRC
            if (fault == Fault::silent) status = 0;
        }
    }
    Reply response() {
        trace += 'D';
        ++reads;
        if (requests == 2 && fault == Fault::late) status |= 1u << 8;
        const bool old = requests == 4 && fault == Fault::stale;
        return {old ? 1 : requests, cmd & 63u, 48, ready, true, false};
    }
    void clear(uint32_t mask) {
        trace += 'W';
        CHECK(mask == msi::done);
        if (requests == 2 && fault == Fault::uncleared) return;
        if (requests == 2 && fault == Fault::late_irq) irq = 1u << 1;
        status &= ~mask;
    }
    bool run() {
        Session session = {};
        msi::Port<Bus> port = {*this, 0x4567, false};
        const bool ok = barrier(port, 0x4567, session);
        CHECK(session.uncertain == !ok);
        return ok;
    }
};

TEST_CASE("MSI flush: argument before submit, consume one response before acknowledging done, recheck IRQ") {
    Bus b;
    CHECK(b.run());
    const std::string one = "CRLASRLCDRLWRL";
    CHECK(b.trace == one + one + one + one);
    CHECK(b.reads == 4);
}

TEST_CASE("MSI flush: no submission over an active controller, leftover done or an earlier error") {
    for (int prior = 0; prior < 3; ++prior) {
        Bus b;
        if (prior == 0) b.cmd = msi::start;
        if (prior == 1) b.status = msi::done;
        if (prior == 2) b.irq = 1u << 8;
        CHECK_FALSE(b.run());
        CHECK(b.requests == 0);
        CHECK(b.trace.find('W') == std::string::npos);
    }
}

TEST_CASE("MSI flush: reject each simultaneous error or unexpected data event before reading RESP0") {
    for (uint32_t bit = 1; bit <= 15; ++bit) {
        if (bit != 1 && bit != 3 && bit < 6) continue;
        Bus b;
        b.errors = 1u << bit;
        CHECK_FALSE(b.run());
        CHECK(b.reads == 1);
        CHECK(b.requests == 2);
    }
}

TEST_CASE("MSI flush: lost ownership, early or stale done, IRQ races, failed clear and timeout never pass") {
    const Fault faults[] = {Fault::lost, Fault::early,    Fault::stale,     Fault::irq,
                            Fault::late, Fault::late_irq, Fault::uncleared, Fault::silent};
    for (const Fault fault : faults) {
        Bus b;
        b.fault = fault;
        CHECK_FALSE(b.run());
        CHECK(b.requests == (fault == Fault::stale ? 4u : 2u));
    }
}

TEST_CASE("MSI flush: only the fixed flush and the selected card's status can reach the controller") {
    Bus b;
    msi::Port<Bus> port = {b, 0x4567, false};
    CHECK_FALSE(port.issue(Command::flush, flush_arg + 1, 1));
    CHECK_FALSE(port.issue(Command::status, 0, 1));
    CHECK_FALSE(port.issue(Command(8), 0x45670000, 1));
    CHECK(b.trace.empty());
}
}
