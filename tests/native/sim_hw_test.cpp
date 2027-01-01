// target/platform/hw.hpp's simulator side: a device address maps through emulated memory and back, and a stock
// function at a fixed address reaches the simulator's shims with its address and arguments.
#include "doctest.h"
#define XYF_SIM 1
#include "platform/hw.hpp"
#undef XYF_SIM

// The doctest binary does not link the simulator's board runtime.
namespace xyf_sim {
uintptr_t memory_base = 0;
uint8_t window_has[4096];
static unsigned char memory[16];
void* host_mapped(uint32_t address) { return address < sizeof(memory) ? memory + address : nullptr; }
uint32_t device(uintptr_t pointer) { return uint32_t(pointer - reinterpret_cast<uintptr_t>(memory)); }
static uint32_t called;
static uint64_t passed[2];
uint64_t stock_call(uint32_t address, const uint64_t* args, unsigned count) {
    called = address;
    for (unsigned i = 0; i != count && i != 2; ++i) passed[i] = args[i];
    return 7;
}
}

TEST_CASE("simulator: a device address maps through emulated memory and back") {
    CHECK(XYF_PTR(unsigned char*, uint32_t(8)) == xyf_sim::memory + 8);
    CHECK(XYF_ADDR(uint32_t, xyf_sim::memory + 8) == 8u);
}

TEST_CASE("simulator: a stock function reaches the shims with its address and arguments") {
    CHECK(XYF_FN(int(int, const char*), 0x889fbfe6u)(3, nullptr) == 7);
    CHECK(xyf_sim::called == 0x889fbfe6u);
    CHECK(xyf_sim::passed[0] == 3u);
    CHECK(xyf_sim::passed[1] == 0u);
}
