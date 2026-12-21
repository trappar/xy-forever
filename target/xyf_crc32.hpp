#ifndef XYF_CRC32_HPP
#define XYF_CRC32_HPP
#include <stdint.h>
// zlib-compatible CRC-32: crc = update(0, data, n); chain by passing the
// previous result. About 8x fewer operations than the bitwise loop used in
// the test builds (relevant for 2-4 MB firmware images at every boot).
namespace xyf { namespace crc {
uint32_t update(uint32_t crc, const uint8_t* data, uint32_t count);
uint32_t update_volatile(uint32_t crc, const volatile uint8_t* data, uint32_t count);
// One byte into a running (inverted: start at ~0u, finish with ~) CRC, bit by bit: for code that cannot carry the
// table (the storage probe reporter, a blob of at most 4 KiB) or reads one byte at a time. Static: an inline (weak)
// function is a register call on Blackfin, which the builder's call audit rejects.
static inline uint32_t step_bitwise(uint32_t running, uint8_t byte) {
    running ^= byte;
    for (uint32_t bit = 0; bit != 8; ++bit) running = (running >> 1) ^ (0xedb88320u & (0u - (running & 1u)));
    return running;
}
}}
#endif
