// The simulator rewrites both sides of the scratch alignment in xyf_library.hpp.
#include "doctest.h"
#include "../../sim/sim.hpp"

// The doctest binary does not link the simulator's board runtime.
namespace xyf_sim {
uintptr_t sdram_base = 0;
static unsigned char memory[16];
void* host_mapped(uint32_t address) { return address < sizeof(memory) ? memory + address : nullptr; }
}

TEST_CASE("simulator: scratch alignment keeps the host pointer") {
    alignas(8) unsigned char scratch[16];
    const uintptr_t align = 8;
    const auto p = xyf_sim::cast<uintptr_t>(scratch + 1);
    const auto aligned = xyf_sim::cast<unsigned char*>((p + align - 1u) & ~(align - 1u));
    CHECK(aligned == scratch + 8);
    CHECK(xyf_sim::cast<unsigned char*>(uint32_t(8)) == xyf_sim::memory + 8);
}
