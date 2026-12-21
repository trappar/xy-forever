#ifndef XYF_SMMR_HPP
#define XYF_SMMR_HPP
#include "platform/hw.hpp"
#include <stdint.h>
// System MMR reads (0x2000_0000 up: SEC, ports, SPI, DMA, RSI, USB) with the workaround for the ADSP-BF70x silicon
// anomaly 19000058, "System MMR Reads Can Cause Core Hang" (#314): under rare timing around a change in program
// flow (an interrupt, a branch), depending on where the load sits and on the instruction prefetch, such a read
// pends forever and no maskable interrupt gets in. The anomaly list's workaround is the read buffered on both sides
// by NOPs and aligned to an 8-byte boundary. Analog Devices' toolchain applies it to every system MMR read (the
// stock 1.2.1 code has it around each one, e.g. 11a00250, 11a00262); our GCC does not, so every such read in our
// own code goes through these (docs/architecture/code-rules.md; tests/test_smmr_reads.py). Core MMRs (0x1fc0_0000
// up: IMASK, IPEND, EVT, the core timer) and writes are not affected. .p2align pads with zero halfwords, which are
// NOPs on Blackfin; both loads are 16-bit instructions (an indirect load through a pointer register).
namespace xyf { namespace smmr {
inline bool is(uint32_t address) { return address >= 0x20000000u && address < 0x30000000u; }
#if defined(__bfin__)
__attribute__((always_inline)) inline uint32_t read32(uint32_t address) {
    uint32_t value;
    __asm__ volatile("NOP; NOP; NOP;\n\t.p2align 3\n\t%0 = [%1];\n\tNOP; NOP; NOP;"
                     : "=d"(value)
                     : "a"(address)
                     : "memory");
    return value;
}
__attribute__((always_inline)) inline uint32_t read16(uint32_t address) {
    uint32_t value;
    __asm__ volatile("NOP; NOP; NOP;\n\t.p2align 3\n\t%0 = W [%1] (Z);\n\tNOP; NOP; NOP;"
                     : "=d"(value)
                     : "a"(address)
                     : "memory");
    return value;
}
#else   // host builds (the simulator, tests): plain reads, never of a real register
inline uint32_t read32(uint32_t address) { return *XYF_PTR(const volatile uint32_t*, address); }
inline uint32_t read16(uint32_t address) { return *XYF_PTR(const volatile uint16_t*, address); }
#endif
}}
#endif
