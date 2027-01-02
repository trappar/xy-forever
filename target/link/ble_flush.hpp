#ifndef XYF_BLE_FLUSH_HPP
#define XYF_BLE_FLUSH_HPP
#include <stdint.h>
#if defined(__bfin__) || defined(__ADSPBLACKFIN__)
#error The eMMC flush model has no qualified device transport.
#endif

// Offline only. The owner serializes access on A and checks the partition and close before calling.
// A timeout means unknown durability. No command can be issued again in an uncertain session.
namespace xyf { namespace ble_flush {
struct Session {
    uint32_t serial;
    bool uncertain;
};
enum class Command : uint32_t { status = 13, flush = 6 };
constexpr uint32_t flush_arg = 0x03200100; // SWITCH, write byte, EXT_CSD[32] FLUSH_CACHE = 1
constexpr uint32_t ready = (4u << 9) | (1u << 8), programming = 7u << 9;
// Model budgets only. A card need not finish within these times. The poll limit also bounds a stalled clock.
constexpr uint32_t limit_ms = 30000, poll_limit = 65536;

struct Reply {
    // serial is the host's fresh completion identifier, not a field in the card response.
    uint32_t serial, opcode, bits, status;
    bool done, error; // error includes controller, framing and CRC failures, even without command done
};

// Each Port method must return without waiting. issue clears prior completion and errors before submission,
// rejecting any outstanding request. poll consumes a fresh completion at most once. See bluetooth-flush.md.
template<class Port> bool barrier(Port& port, uint16_t rca, Session& session) {
    if (!rca || session.uncertain) return false;
    session.uncertain = true;
    const uint32_t start = port.now_ms();
    const uint32_t address = uint32_t(rca) << 16;
    Command next = Command::status;
    bool in_flight = false, switched = false, confirming = false;
    for (uint32_t polls = 0; polls < poll_limit && port.now_ms() - start < limit_ms; ++polls) {
        if (!in_flight) {
            if (!++session.serial || !port.issue(next, next == Command::flush ? flush_arg : address, session.serial))
                return false;
            in_flight = true;
        }
        const Reply r = port.poll();
        if (r.error || port.now_ms() - start >= limit_ms) return false;
        if (!r.done) {
            if (r.serial || r.opcode || r.bits || r.status) return false;
            continue;
        }
        if (r.serial != session.serial || r.opcode != uint32_t(next) || r.bits != 48) return false;
        // Strict R1 allowlist. Even one extra bit (including SWITCH_ERROR) invalidates the barrier.
        if (r.status != ready && r.status != programming) return false;
        in_flight = false;
        if (next == Command::flush) {
            switched = true;
            next = Command::status;
        } else if (!switched) {
            if (r.status != ready) return false;
            next = Command::flush;
        } else if (confirming) {
            if (r.status != ready) return false;
            session.uncertain = false;
            return true;
        } else if (r.status == ready) {
            // A single spurious ready observation must never suffice.
            confirming = true;
        }
    }
    return false;
}

// One simulated transaction. The board keeps Session across successive calls until a power cycle.
struct Card {
    uint32_t fault, ms, commands, serial;
    Command command;
    uint32_t now_ms() const { return ms; }
    bool issue(Command cmd, uint32_t arg, uint32_t id) {
        ++commands;
        command = cmd;
        serial = id;
        return fault <= 7 && arg == (cmd == Command::flush ? flush_arg : 1u << 16);
    }
    Reply poll() {
        ms += 10;
        Reply r = {serial, uint32_t(command), 48, ready, true, false};
        if (commands == 2 && fault == 3) return {};
        if (commands == 3 || (commands > 3 && fault == 2)) r.status = programming;
        if (commands == 4 && fault == 1) r.status |= 1u << 7;
        if (commands == 4 && fault == 7) r.status |= 1u << 19;
        if (commands == 5 && fault == 4) --r.serial;
        if (commands == 5 && fault == 5) r.bits = 47;
        if (commands == 5 && fault == 6) r.error = true;
        return r;
    }
};
inline bool simulate(uint32_t fault, Session& session) {
    Card card = {fault, 0, 0, 0, Command::status};
    return barrier(card, 1, session);
}
}}
#endif
