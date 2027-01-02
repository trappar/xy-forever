#include "content/blob_gc.hpp"
namespace xyf { namespace blob {
int compare(const uint8_t* a, const uint8_t* b) {
    for (uint32_t i = 0; i != 32; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
bool path(char* out, const char* a, const char* b) {
    uint32_t n = 0;
    for (; *a; ++a) {
        if (n == 239) return false;
        out[n++] = *a;
    }
    for (; *b; ++b) {
        if (n == 239) return false;
        out[n++] = *b;
    }
    out[n] = 0;
    return true;
}
bool matches(Copy& c) {
    xyf_core::hash::Digest d;
    if (!c.hash.finish(d)) return false;
    uint32_t diff = 0;
    for (uint32_t i = 0; i != 32; ++i) diff |= d.bytes[i] ^ c.expected[i];
    return !diff;
}
}}
