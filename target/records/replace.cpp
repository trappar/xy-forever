#include "records/replace.hpp"
namespace xyf { namespace records {
void scratch_name(char* out, uint32_t size) {
    uint32_t n = 0;
    for (; scratch_folder[n]; ++n) out[n] = scratch_folder[n];
    for (const char* c = "/put-"; *c; ++c) out[n++] = *c;
    xyf_core::text::hex32(out + n, size);
    for (uint32_t i = 0; i != sizeof(scratch_tail); ++i) out[n + 8 + i] = scratch_tail[i];
}
}}
