#ifndef XYF_EMMC_PROBE_HPP
#define XYF_EMMC_PROBE_HPP
#include <stdint.h>

// Processor A only. This observation never grants access to a command or storage operation.
namespace xyf { namespace emmc_probe {
struct Report {
    uint32_t flags, command, raw, mask, irq, card, cache_kbit;
};
enum Flag : uint32_t {
    unsafe = 1,
    controller = 2,
    card_unknown = 4,
    other_partition = 8,
    active = 16,
    interrupt_mask = 32,
    error = 64,
    changed = 128,
    invalid_status = 256,
    cache_unknown = 512
};
// card: retained RCA [15:0], partition access [18:16], EXT_CSD revision [22:19], then these bits.
enum Card : uint32_t {
    cache_enabled = 1u << 23,
    cache_present = 1u << 24,
    status_seen = 1u << 25,
    status_ready = 1u << 26,
    crc_requested = 1u << 27
};
// safe: caller owns A's initial read-only mount with no open request, window or boot partition.
Report observe(bool safe);
}}
#endif
