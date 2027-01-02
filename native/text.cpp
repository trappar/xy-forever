#include "text.hpp"
namespace xyf_core { namespace text {
uint32_t length(const char* s) {
    uint32_t n = 0;
    while (s[n]) ++n;
    return n;
}
void copy(char* out, const char* in, uint32_t room) {
    if (!room) return;
    uint32_t i = 0;
    for (; i + 1 < room && in[i]; ++i) out[i] = in[i];
    out[i] = 0;
}
bool same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
int compare(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return int(static_cast<unsigned char>(*a)) - int(static_cast<unsigned char>(*b));
}
bool same(const char* a, uint32_t n, const char* b) {
    for (uint32_t i = 0; i != n; ++i)
        if (!b[i] || a[i] != b[i]) return false;
    return !b[n];
}
bool same_ignoring_case(const char* a, const char* b) {
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return lower(*a) == lower(*b);
}
bool same_ignoring_case(const char* a, uint32_t n, const char* b) {
    for (uint32_t i = 0; i != n; ++i)
        if (!b[i] || lower(a[i]) != lower(b[i])) return false;
    return !b[n];
}
bool contains_ignoring_case(const char* s, uint32_t n, const char* word) {
    const uint32_t w = length(word);
    for (uint32_t i = 0; i + w <= n; ++i) {
        uint32_t j = 0;
        while (j != w && lower(s[i + j]) == word[j]) ++j;
        if (j == w) return true;
    }
    return false;
}
uint32_t hex_digit(char c) {
    return c >= '0' && c <= '9' ? uint32_t(c - '0') : c >= 'a' && c <= 'f' ? uint32_t(c - 'a' + 10) : 16;
}
void hex(char* out, const uint8_t* data, uint32_t n) {
    for (uint32_t i = 0; i != n; ++i) {
        out[2 * i] = "0123456789abcdef"[data[i] >> 4];
        out[2 * i + 1] = "0123456789abcdef"[data[i] & 15];
    }
}
void hex_text(char* out, const uint8_t* data, uint32_t n) {
    hex(out, data, n);
    out[2 * n] = 0;
}
void hex32(char* out, uint32_t value) {
    for (uint32_t i = 0; i != 8; ++i) out[i] = "0123456789abcdef"[value >> (28 - 4 * i) & 15];
}
bool hex_bytes(const char* s, uint32_t n, uint8_t* out, uint32_t count) {
    if (n != 2 * count) return false;
    for (uint32_t i = 0; i != count; ++i) {
        const uint32_t hi = hex_digit(s[2 * i]), lo = hex_digit(s[2 * i + 1]);
        if (hi == 16 || lo == 16) return false;
        out[i] = uint8_t(hi << 4 | lo);
    }
    return true;
}
}}
