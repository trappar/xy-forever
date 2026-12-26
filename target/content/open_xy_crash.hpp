#ifndef XYF_OPEN_XY_CRASH_HPP
#define XYF_OPEN_XY_CRASH_HPP
#include "content/open_xy_mods.hpp"
#include "platform/hw.hpp"
#include "../../native/text.hpp"
// Open-XY's exception handler leaves a record in the SDRAM of the processor that crashed, at one address with standard
// memory and one with full memory; the next start of Open-XY there writes crash.json from it, skips the mod it names or
// keeps them all off, and clears it (its loadable/LoadCrash.hpp, docs/loadable-standard.md, read at 595be63b). SDRAM
// outlives a reset, and nothing of XY Forever's lies there. So the crash of a build tried once would be laid on the
// owner's mods: as they come back, each processor clears its own record. Not when they were put away in this same
// session: no build ran since, and the record is of a crash before the test, which is the owner's.
#if defined(XYF_SSYNC) // not in a host test program
namespace xyf { namespace open_xy {
static const uint32_t crash_records[2] = {0x8bfff800u, 0x800c1000u}, crash_magic = 0x52435850u; // "PXCR", ~"PXCR"
// After from became to; away: whether this session put the owner's away.
static inline void crash_moved(const char* from, const char* to, volatile unsigned int& away) {
    namespace xt = xyf_core::text;
    if (xt::same(from, folder) && xt::same(to, own_folder)) away = 1;
    if (away || !xt::same(from, own_folder) || !xt::same(to, folder)) return;
    for (uint32_t i = 0; i != 2; ++i) {
        volatile uint32_t* const r = XYF_PTR(volatile uint32_t*, crash_records[i]);
        if (r[0] != crash_magic || r[1] != ~crash_magic) continue;
        r[0] = 0;
        hw::cache_lines(crash_records[i], 4, false);
    }
}
}}
#endif
#endif
