#ifndef XYF_BOOT_ZERO_HPP
#define XYF_BOOT_ZERO_HPP
#include <stdint.h>
// Globals that start empty on both processors, including after an update. The linker keeps their
// initializers for verification. cold.cpp clears them before use, so the boot image can omit them.
// XYF_BOOT_HEAD(object, first, second): an XYF_BOOT_ZERO object that starts with these two words instead (a magic
// number, a version, the rest empty). The image holds one row of 12 bytes for it, which cold.cpp writes right after the
// clearing. The build checks every row (xyf_build.py check_boot_heads). On a host a constructor writes the same words
// before main.
#if defined(__ADSPBLACKFIN__)
#define XYF_BOOT_ZERO __attribute__((section(".boot_zero")))
#define XYF_BOOT_HEADS __attribute__((section(".boot_heads"), used))
#else
#include <string.h>
#define XYF_BOOT_ZERO
#define XYF_BOOT_HEADS __attribute__((used))
#endif
namespace xyf {
struct BootHead {
    void* at;
    uint32_t first, second;
#if !defined(__ADSPBLACKFIN__)
    BootHead(void* object, uint32_t a, uint32_t b) : at(object), first(a), second(b) {
        memcpy(at, &first, 4);
        memcpy(static_cast<char*>(at) + 4, &second, 4);
    }
#endif
};
}
#define XYF_BOOT_HEAD_NAME2(line) boot_head_##line
#define XYF_BOOT_HEAD_NAME(line) XYF_BOOT_HEAD_NAME2(line)
#define XYF_BOOT_HEAD(object, first, second)                                                                           \
    static const ::xyf::BootHead XYF_BOOT_HEAD_NAME(__LINE__) XYF_BOOT_HEADS = {&(object), (first), (second)}
#endif
