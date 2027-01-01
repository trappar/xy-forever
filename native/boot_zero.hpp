#ifndef XYF_BOOT_ZERO_HPP
#define XYF_BOOT_ZERO_HPP
// Large buffers that start empty on both processors, including after an update. The linker keeps their
// initializers for verification. cold.cpp clears them before use, so the boot image can omit them.
#if defined(__ADSPBLACKFIN__)
#define XYF_BOOT_ZERO __attribute__((section(".boot_zero")))
#else
#define XYF_BOOT_ZERO
#endif
#endif
