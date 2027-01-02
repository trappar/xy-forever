#ifndef XYF_EMMC_STATUS_HPP
#define XYF_EMMC_STATUS_HPP
#include <stdint.h>

// One terminal diagnostic. The result cannot authorize a subsequent storage operation.
namespace xyf { namespace emmc_status {
struct Report {
    uint32_t flags, command, raw, mask, irq, response;
};
enum Flag : uint32_t {
    unsafe = 1,
    initial = 2,
    unstable = 4,
    takeover = 8,
    setup = 16,
    ambiguous = 32,
    failed = 64,
    timeout = 128,
    changed = 256,
    not_ready = 512,
    repeated = 1024
};
Report query(bool safe);
}}
#endif
