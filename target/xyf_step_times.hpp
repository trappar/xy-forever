#pragma once
// #418: how long each kind of step takes on the device (ms), so the progress screen gives each step of a plan its
// share of the dots by its expected time (plan_bar). Rough by design: it only divides the dots; every count shown is
// the step's own. From device runs on 2026-12-14/15 (scripts/paces.py, the menu log's step lines):
// - a .tfw imported: snaps (28.4 MB) in 40.4 s, about 704 bytes a ms, plus the step's start;
// - a pack turned on or off 0.47 s, its folder deleted 0.63 s, freeing space 0.41-0.53 s; a .tfw removed (one file
//   deleted, not timed): as little;
// - installing a base's content 1.7-2.1 s with its record (it links the files the library holds: the same for any
//   size), saving settings about 0.3 s; a mods build 9-12 s (xyf_mods.cpp's stage table);
// - the first start: checking the OS 1.1 s, adding it 3 s, reading content 36 s, the packs 0.1 s, saving 0.8 s;
// - the uninstall: checking 3.1-3.5 s, removing XY Forever's files 0.5 s (its rehearsal); the content (a switch, as
//   above), publishing and the boot write not timed: estimates.
#include <stdint.h>
namespace xyf { namespace step_times {
static const uint32_t import_bytes_per_ms = 704, import_ms = 500, import_unknown_ms = 40000, link_ms = 500,
                      delete_ms = 650, collect_ms = 500, tfw_delete_ms = 200, content_ms = 1700, record_ms = 300,
                      build_ms = 10000;
static const uint32_t setup_ms[5] = {1100, 3000, 36000, 200, 800};
static const uint32_t uninstall_ms[5] = {3300, 1700, 500, 3000, 500};
// An import of a .tfw of bytes (0: its size not known).
inline uint32_t import_time(uint32_t bytes) {
    if (!bytes) return import_unknown_ms;
    uint32_t ms = 0; // bytes / import_bytes_per_ms (no division: B links no libgcc)
    for (uint32_t step = 1u << 20, chunk = import_bytes_per_ms << 20; step; step >>= 1, chunk >>= 1)
        if (bytes >= chunk) bytes -= chunk, ms += step;
    return import_ms + ms;
}
// The share before step i of n (a table's first i) and the table's whole.
inline uint32_t before(const uint32_t* table, uint32_t i, uint32_t n) {
    uint32_t sum = 0;
    for (uint32_t k = 0; k != i && k != n; ++k) sum += table[k];
    return sum;
}
}}
