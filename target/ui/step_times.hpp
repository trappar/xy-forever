#pragma once
// how long each kind of step takes on the device (ms), so the progress screen gives each step of a plan its
// share of the dots by its expected time (plan_bar). Rough by design: it only divides the dots; every count shown is
// the step's own. From device runs on 2026-12-14/15, unless dated (scripts/device/paces.py, the menu log's step lines):
// - a .tfw imported and turned on: snaps (28.4 MB) in 40.4 s, about 704 bytes a ms, plus the step's start;
// - a pack deleted, by its files (its record's "files"): snaps (25) 0.63 s, Douglas Carr (1733) 41.2 s: 24 ms each;
//   freeing space after, snaps 0.41-0.53 s, Douglas Carr 12 s: 300 ms and 7 ms each; files not known (a pack with no
//   record): 0.5 s; a .tfw removed (one file deleted, not timed): as little;
// - a pack turned on or off: the same whatever its size (its folder linked or unlinked as one), the whole step 0.47-0.54 s
//   for snaps;
// - installing a base's content 1.7-2.1 s with its record (it links the files the library holds: the same for any
//   size), saving settings about 0.3 s;
// - the first start (2026-12-21): checking the OS 1 s, adding it 2.7 s, reading content 28 s, saving the stock
//   recovery files 108 s (28 s when they are there already), the packs 0.1 s, saving settings 2 s;
// - a firmware deleted from the library: Development A (an Open-XY build, its 6 files) 0.48 s;
// - the uninstall with a complete recovery set (its rehearsal, 2026-12-21), by its stages: uninstall_ms below. The boot
//   write is from a real one (2026-12-25: 2.4 MB written and read back in about 8 s); removing XY Forever's files took
//   55 s there and under 20 s in a real uninstall (156 s in all).
#include <stdint.h>
namespace xyf { namespace step_times {
static const uint32_t import_bytes_per_ms = 704, import_ms = 500, import_unknown_ms = 40000, unknown_ms = 500,
                      delete_file_ms = 24, collect_ms = 300, collect_file_ms = 7, toggle_ms = 500, tfw_delete_ms = 200,
                      content_ms = 1700, record_ms = 300, build_ms = 10000, firmware_delete_ms = 500;
static const uint32_t setup_steps = 6;
static const uint32_t setup_ms[setup_steps] = {1000, 2700, 28000, 108000, 100, 2000}; // web/src/lib/job-bar.ts too
// The uninstall's stages, each the step of uninstall_steps the screen names for it: checking the device's files, the
// stock recovery files, the OS (1); restoring the content, checking it, restoring the workspace (2); restoring os.ldr,
// verifying it (3); checking the staged OS, writing the boot partition (4); removing XY Forever's files (5).
static const uint32_t uninstall_steps = 5, uninstall_stages = 11;
static const uint32_t uninstall_step[uninstall_stages] = {1, 1, 1, 2, 2, 2, 3, 3, 4, 4, 5};
static const uint32_t uninstall_ms[uninstall_stages] = {400, 32500, 1000, 102400, 2700, 1400,
                                                        900, 400,   1300, 8000,   30000}; // job-bar.ts too
// An import of a .tfw of bytes (0: its size not known).
inline uint32_t import_time(uint32_t bytes) {
    if (!bytes) return import_unknown_ms;
    uint32_t ms = 0; // bytes / import_bytes_per_ms (no division: B links no libgcc)
    for (uint32_t step = 1u << 20, chunk = import_bytes_per_ms << 20; step; step >>= 1, chunk >>= 1)
        if (bytes >= chunk) bytes -= chunk, ms += step;
    return import_ms + ms;
}
// A pack step's expected time by the work it does, not the pack's size: an import by the .tfw's bytes (0: not known);
// a delete by the files it removes (a .tfw: one); freeing space by the files the plan's deletes left (freed); turning a
// pack on or off a fixed cost; a take-over as an import of a size not known (its files are not read before).
enum Work : uint8_t { w_import, w_delete, w_collect, w_toggle, w_take };
inline uint32_t pack_step_time(Work w, bool tfw, uint32_t bytes, uint32_t files, uint32_t freed) {
    if (w == w_import || w == w_take) return import_time(w == w_take ? 0 : bytes);
    if (w == w_delete) return tfw ? tfw_delete_ms : files ? files * delete_file_ms : unknown_ms;
    if (w == w_collect) return collect_ms + freed * collect_file_ms;
    return toggle_ms;
}
// The share before step i of n (a table's first i) and the table's whole.
inline uint32_t before(const uint32_t* table, uint32_t i, uint32_t n) {
    uint32_t sum = 0;
    for (uint32_t k = 0; k != i && k != n; ++k) sum += table[k];
    return sum;
}
}}
