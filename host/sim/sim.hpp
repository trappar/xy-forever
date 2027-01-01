#ifndef XYF_SIM_HPP
#define XYF_SIM_HPP
// XY Forever device simulator (docs/architecture/simulator.md, "Simulator"): what target/platform/hw.hpp's simulator
// side stands on. A device address maps to emulated device memory (host), a host pointer device code keeps as a
// 32-bit word gets a stable stand-in (device), a stock call reaches the host shims in host/sim/stock.cpp (Call), and the
// cycle counter and stack pointer come from the board. Nothing here changes what the device code decides.
#include <stdint.h>
#include <stddef.h>
#include <type_traits>
namespace xyf_sim {
void* host_mapped(uint32_t address);          // emulated memory (or a fake address); aborts if unmapped
extern uintptr_t memory_base;                 // the address window, once mapped
extern uint8_t window_has[4096];              // by MiB: emulated memory there (0 before the window is mapped)
inline void* host(uint32_t address) {
    if (window_has[address >> 20])
        return reinterpret_cast<void*>(memory_base + address); // most of them, without a call
    return host_mapped(address);
}
uint32_t device(uintptr_t pointer);           // inverse of host()
void cycles(uint32_t& low, uint32_t& high);    // CYCLES/CYCLES2 at 400 MHz from the host clock
uint32_t hand_over_fault(); // the step of a start without a restart that fails (boot/hand_over.hpp), 0 none
uint32_t stack_pointer();                     // a fixed address in the emulated module stack
const uint32_t module_end = 0x8ab88000u;      // the linked module's end (__end), where the stack paint starts
uint64_t stock_call(uint32_t address, const uint64_t* args, unsigned count);
void log(const char* format, ...) __attribute__((format(printf, 1, 2))); // hw.hpp XYF_SIM_LOG (host/sim/runtime.cpp)

template<class T> inline uint64_t pack(T value) {
    if constexpr (std::is_pointer<T>::value) return uint64_t(reinterpret_cast<uintptr_t>(value));
    else return uint64_t(int64_t(value));
}
template<class R> inline R unpack(uint64_t value) {
    if constexpr (std::is_void<R>::value) return;
    else if constexpr (std::is_pointer<R>::value) return reinterpret_cast<R>(uintptr_t(value));
    else return R(value);
}
template<class F> struct Call;
template<class R, class... Args> struct Call<R(Args...)> {
    uint32_t address;
    R operator()(Args... args) const {
        const uint64_t packed[] = {pack(args)..., 0};
        return unpack<R>(stock_call(address, packed, sizeof...(Args)));
    }
};
}
#endif
