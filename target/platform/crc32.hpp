#ifndef XYF_CRC32_HPP
#define XYF_CRC32_HPP
#include <stdint.h>
// zlib-compatible CRC-32: crc = update(0, data, n); chain by passing the
// previous result. About 8x fewer operations than the bitwise loop used in
// the test builds (relevant for 2-4 MB firmware images at every boot).
namespace xyf { namespace crc {
uint32_t update(uint32_t crc, const uint8_t* data, uint32_t count);
uint32_t update_volatile(uint32_t crc, const volatile uint8_t* data, uint32_t count);
// entry[256 * n + i]: what the register i becomes after one byte and n zero bytes more. The Blackfin's loop uses all
// four tables, the others the first.
struct Tables {
    uint32_t entry[4 * 256];
};
#if defined(__ADSPBLACKFIN__)
// Empty until cold.cpp calls make_tables, first thing on each processor: every CRC over four bytes or more would be
// 0xffffffff before, so two of them compared with each other would always agree.
extern Tables tables;
void make_tables();
#else
extern const Tables tables; // made by the compiler
#endif
}}
#endif
