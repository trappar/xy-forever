#ifndef XYF_COPY_HPP
#define XYF_COPY_HPP
#include <stdint.h>
// Bytes from one buffer to another a word at a time, whatever their alignment (Blackfin faults on an unaligned load):
// a byte loop costs about 8 cycles a byte on the OP-XY.
namespace xyf { namespace bytes {
void copy(uint8_t* to, const uint8_t* from, uint32_t n);
}}
#endif
