#include "spans/span_check.hpp"
namespace xyf { namespace spans {
uint32_t mismatch(const Row* rows, uint32_t count) {
    uint32_t bits = 0;
    for (uint32_t i = 0; i != count; ++i)
        if (crc_at(rows[i][0], rows[i][1]) != rows[i][2]) bits |= 1u << (i & 31u);
    return bits;
}
uint32_t mismatch(const Span* spans, uint32_t count) {
    uint32_t bits = 0;
    for (uint32_t i = 0; i != count; ++i)
        if (crc_at(spans[i].address(), spans[i].bytes()) != spans[i].crc) bits |= 1u << (i & 31u);
    return bits;
}
}}
