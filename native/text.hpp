#ifndef XYF_TEXT_HPP
#define XYF_TEXT_HPP
#include <stdint.h>
// NUL-terminated ASCII text helpers for code without a C library (the device links none), shared by native/ and
// target/. Static: an inline (weak) function is a register call on Blackfin, which the builder's call audit rejects.
namespace xyf_core { namespace text {
static inline uint32_t length(const char* s) {
    uint32_t n = 0;
    while (s[n]) ++n;
    return n;
}
// Copy at most room - 1 bytes and keep the NUL. Leave any space after it alone.
static inline void copy(char* out, const char* in, uint32_t room) {
    if (!room) return;
    uint32_t i = 0;
    for (; i + 1 < room && in[i]; ++i) out[i] = in[i];
    out[i] = 0;
}
template<uint32_t n> static inline void copy(char (&out)[n], const char* in) { copy(out, in, n); }
static inline char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c; }
static inline bool same(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}
// Below 0, 0 or above 0 as a sorts before, equal to or after b (bytes unsigned).
static inline int compare(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return int(static_cast<unsigned char>(*a)) - int(static_cast<unsigned char>(*b));
}
// a[0..n) equals the NUL-terminated b.
static inline bool same(const char* a, uint32_t n, const char* b) {
    for (uint32_t i = 0; i != n; ++i)
        if (!b[i] || a[i] != b[i]) return false;
    return !b[n];
}
static inline bool same_ignoring_case(const char* a, const char* b) {
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return lower(*a) == lower(*b);
}
// a[0..n) equals the NUL-terminated b, ASCII case ignored.
static inline bool same_ignoring_case(const char* a, uint32_t n, const char* b) {
    for (uint32_t i = 0; i != n; ++i)
        if (!b[i] || lower(a[i]) != lower(b[i])) return false;
    return !b[n];
}
// The NUL-terminated lowercase word appears in s[0..n), ASCII case ignored.
static inline bool contains_ignoring_case(const char* s, uint32_t n, const char* word) {
    const uint32_t w = length(word);
    for (uint32_t i = 0; i + w <= n; ++i) {
        uint32_t j = 0;
        while (j != w && lower(s[i + j]) == word[j]) ++j;
        if (j == w) return true;
    }
    return false;
}
// A lowercase hex digit's value; 16 for any other character.
static inline uint32_t hex_digit(char c) {
    return c >= '0' && c <= '9' ? uint32_t(c - '0') : c >= 'a' && c <= 'f' ? uint32_t(c - 'a' + 10) : 16;
}
static inline bool is_hex_digit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
// data[0..n) as 2 * n lowercase hex digits (no NUL).
template<class C> static inline void hex(C* out, const uint8_t* data, uint32_t n) {
    for (uint32_t i = 0; i != n; ++i) {
        out[2 * i] = C("0123456789abcdef"[data[i] >> 4]);
        out[2 * i + 1] = C("0123456789abcdef"[data[i] & 15]);
    }
}
// The same, NUL-terminated.
static inline void hex_text(char* out, const uint8_t* data, uint32_t n) {
    hex(out, data, n);
    out[2 * n] = 0;
}
// value as 8 lowercase hex digits (no NUL).
static inline void hex32(char* out, uint32_t value) {
    for (uint32_t i = 0; i != 8; ++i) out[i] = "0123456789abcdef"[value >> (28 - 4 * i) & 15];
}
// s[0..n) as count bytes of lowercase hex into out; false unless n is 2 * count and every character a hex digit.
static inline bool hex_bytes(const char* s, uint32_t n, uint8_t* out, uint32_t count) {
    if (n != 2 * count) return false;
    for (uint32_t i = 0; i != count; ++i) {
        const uint32_t hi = hex_digit(s[2 * i]), lo = hex_digit(s[2 * i + 1]);
        if (hi == 16 || lo == 16) return false;
        out[i] = uint8_t(hi << 4 | lo);
    }
    return true;
}
}}
#endif
