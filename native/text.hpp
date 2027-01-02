#ifndef XYF_TEXT_HPP
#define XYF_TEXT_HPP
#include <stdint.h>
// NUL-terminated ASCII text helpers for code without a C library (the device links none), shared by native/ and
// target/. Strong external definitions live in native/text.cpp; tiny wrappers stay static inline (weak inline
// functions emit register calls on Blackfin, which the builder's call audit rejects).
namespace xyf_core { namespace text {
uint32_t length(const char* s);
// Copy at most room - 1 bytes and keep the NUL. Leave any space after it alone.
void copy(char* out, const char* in, uint32_t room);
template<uint32_t n> static inline void copy(char (&out)[n], const char* in) { copy(out, in, n); }
static inline char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c; }
bool same(const char* a, const char* b);
// Below 0, 0 or above 0 as a sorts before, equal to or after b (bytes unsigned).
int compare(const char* a, const char* b);
// a[0..n) equals the NUL-terminated b.
bool same(const char* a, uint32_t n, const char* b);
bool same_ignoring_case(const char* a, const char* b);
// a[0..n) equals the NUL-terminated b, ASCII case ignored.
bool same_ignoring_case(const char* a, uint32_t n, const char* b);
// The NUL-terminated lowercase word appears in s[0..n), ASCII case ignored.
bool contains_ignoring_case(const char* s, uint32_t n, const char* word);
// A lowercase hex digit's value; 16 for any other character.
uint32_t hex_digit(char c);
static inline bool is_hex_digit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
// data[0..n) as 2 * n lowercase hex digits (no NUL).
void hex(char* out, const uint8_t* data, uint32_t n);
static inline void hex(uint8_t* out, const uint8_t* data, uint32_t n) { hex(reinterpret_cast<char*>(out), data, n); }
// The same, NUL-terminated.
void hex_text(char* out, const uint8_t* data, uint32_t n);
// value as 8 lowercase hex digits (no NUL).
void hex32(char* out, uint32_t value);
// s[0..n) as count bytes of lowercase hex into out; false unless n is 2 * count and every character a hex digit.
bool hex_bytes(const char* s, uint32_t n, uint8_t* out, uint32_t count);
}}
#endif
