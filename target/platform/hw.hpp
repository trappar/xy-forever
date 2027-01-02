#ifndef XYF_HW_HPP
#define XYF_HW_HPP
// The hardware layer: what device code does that plain C++ cannot say, once for the Blackfin compiler
// (__ADSPBLACKFIN__) and once for the simulator (XYF_SIM, docs/architecture/simulator.md), which compiles target/ as
// it is. A host test program that builds target code (even on B's path, -D__bfin__) gets the plain casts only.
// On the device each macro is exactly the cast or asm statement it names: a function there, even always inlined,
// changes GCC's call graph and so where it puts functions (other bytes for the same code), and a namespace-scope
// constant from a function needs a run-time initializer.
//  - XYF_DATA: initialized data in .data. XYF_BOOT_ZERO: explicitly cleared at entry. XYF_TEXT_ENTRY: a
//    stage's first function;
//  - XYF_PTR(T*, address), XYF_ADDR(U32, pointer): a device address as a pointer and back. In the simulator an
//    address maps to emulated device memory, and a host pointer device code keeps as a 32-bit word gets a stable
//    32-bit stand-in. Any other cast (pointer to pointer, uintptr_t arithmetic) stays a reinterpret_cast;
//  - XYF_FN(F, address): the stock function of type F at a fixed address (the simulator: host/sim/stock.cpp's shims);
//  - XYF_CYCLES(low, high), XYF_STACK_POINTER(sp): read the cycle counter, the stack pointer; XYF_FLUSH(a),
//    XYF_FLUSHINV(a), XYF_IFLUSH(a): a cache line; XYF_SSYNC(), XYF_CSYNC(); XYF_MODULE_END: the linked module's end;
//  - XYF_SIM_LOG(format, ...): a line in the simulator's log (its tests read it), XYF_SIM_ONLY(expression): one the
//    simulator runs; elsewhere neither compiles its arguments (so they may name the simulator's own code).
#include <stdint.h>
#include "../../native/boot_zero.hpp"

#if defined(XYF_SIM)
#include "../../host/sim/sim.hpp"
namespace xyf { namespace hw {
template<class P, class I> inline P ptr(I address) { return reinterpret_cast<P>(::xyf_sim::host(uint32_t(address))); }
template<class I, class P> inline I addr(P pointer) {
    return I(::xyf_sim::device(reinterpret_cast<uintptr_t>(pointer)));
}
template<class F> using Fn = ::xyf_sim::Call<F>;
}}
#define XYF_DATA
#define XYF_TEXT_ENTRY
#define XYF_PTR(T, address) (::xyf::hw::ptr<T>(address))
#define XYF_ADDR(T, pointer) (::xyf::hw::addr<T>(pointer))
#define XYF_FN(F, address) (::xyf::hw::Fn<F>{address})
#define XYF_CYCLES(low, high) ::xyf_sim::cycles(low, high)
#define XYF_STACK_POINTER(sp) ((sp) = ::xyf_sim::stack_pointer())
#define XYF_FLUSH(a) ((void)(a))
#define XYF_FLUSHINV(a) ((void)(a))
#define XYF_IFLUSH(a) ((void)(a))
#define XYF_SSYNC() ((void)0)
#define XYF_CSYNC() ((void)0)
#define XYF_MODULE_END (static_cast<char*>(::xyf_sim::host(::xyf_sim::module_end)))
#define XYF_SIM_LOG(...) ::xyf_sim::log(__VA_ARGS__)
#define XYF_SIM_ONLY(...) (__VA_ARGS__)
#else
#define XYF_SIM_LOG(...) ((void)0)
#define XYF_SIM_ONLY(...) ((void)0)
namespace xyf { namespace hw {
template<class F> using Fn = F*;
}}
#define XYF_PTR(T, address) reinterpret_cast<T>(address)
#define XYF_ADDR(T, pointer) reinterpret_cast<T>(pointer)
#define XYF_FN(F, address) reinterpret_cast<::xyf::hw::Fn<F>>(address)
#if defined(__ADSPBLACKFIN__)
extern "C" char xy_forever_module_end[] __asm__("__end");
#define XYF_DATA __attribute__((section(".data")))
#define XYF_TEXT_ENTRY __attribute__((section(".text.entry")))
// Low, high, low again, until the low half did not wrap between them (every 10.75 s): else the time could be 2^32 cycles
// off for one reading. Right whether or not reading CYCLES also latches CYCLES2.
#define XYF_CYCLES(low, high)                                                                                          \
    do {                                                                                                               \
        unsigned int xyf_again;                                                                                        \
        __asm__ volatile("1: %0 = CYCLES; %1 = CYCLES2; %2 = CYCLES; CC = %2 < %0 (IU); IF CC JUMP 1b;"                \
                         : "=&d"(low), "=&d"(high), "=&d"(xyf_again)                                                   \
                         :                                                                                             \
                         : "CC");                                                                                      \
    } while (0)
#define XYF_STACK_POINTER(sp) __asm__ volatile("%0 = SP;" : "=d"(sp))
#define XYF_FLUSH(a) __asm__ volatile("FLUSH [%0];" : : "a"(a) : "memory")
#define XYF_FLUSHINV(a) __asm__ volatile("FLUSHINV [%0];" : : "a"(a) : "memory")
#define XYF_IFLUSH(a) __asm__ volatile("IFLUSH [%0];" : : "a"(a) : "memory")
#define XYF_SSYNC() __asm__ volatile("SSYNC;" : : : "memory")
#define XYF_CSYNC() __asm__ volatile("CSYNC;" : : : "memory")
#define XYF_MODULE_END xy_forever_module_end
#else
#define XYF_DATA
#define XYF_TEXT_ENTRY
#endif
#endif
// XYF_STOCK_WRAPPER: declares stock<A, R>(args...), a call of the stock function at address A returning R. One
// noinline, noclone instantiation per stock entry: its address load sits beside the jump (the builder's
// straight-line call audit). A macro, so each user defines it in its own namespace: the builder scopes some
// stock entries by that namespace in the wrapper's mangled name (xyf_build.py check_scoped_calls).
#define XYF_STOCK_WRAPPER                                                                                              \
    template<unsigned int A, class R, class... Args> __attribute__((noinline, noclone)) R stock(Args... args) {        \
        return XYF_FN(R(Args...), A)(args...);                                                                         \
    }
#if defined(XYF_SSYNC) // not in a host test program
namespace xyf { namespace hw {
// The data cache lines over [address, address + bytes) written back (FLUSH), or written back and dropped (FLUSHINV),
// then SSYNC. Static: an inline (weak) function is a register call on Blackfin, which the builder's call audit rejects.
static inline void cache_lines(uint32_t address, uint32_t bytes, bool invalidate) {
    for (uint32_t a = address & ~31u; a < address + bytes; a += 32) {
        if (invalidate) XYF_FLUSHINV(a);
        else XYF_FLUSH(a);
    }
    XYF_SSYNC();
}
}}
#endif
#endif
