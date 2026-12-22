#include "hash.hpp"
#include "../target/platform/packet_engine.hpp"
namespace xyf_core { namespace hash {
namespace {
const U32 constants[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
// the transform below is written for Blackfin, which has eight data registers. Eight working words held in
// variables spill to its pointer and index registers, and a pointer register written from a data register stalls
// the next sum made in it by several cycles: the working words stay in memory (read beside the arithmetic), and add
// keeps every sum in data registers.
#if defined(__ADSPBLACKFIN__) // the Blackfin compiler (host builds may define __bfin__)
__attribute__((always_inline)) inline U32 add(U32 x, U32 y) {
    U32 sum;
    asm("%0 = %1 + %2;" : "=d"(sum) : "d"(x), "d"(y));
    return sum;
}
#else
inline U32 add(U32 x, U32 y) { return x + y; }
#endif
U32 rotate(U32 x, U32 n) { return (x >> n) | (x << (32 - n)); }
U32 big32(const Byte* p) { return U32(p[0]) << 24 | U32(p[1]) << 16 | U32(p[2]) << 8 | U32(p[3]); }
// Boot images are hashed from uncached external memory, where every access is
// expensive: whole blocks are read in place, a word at a time when aligned.
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "word loads assume little-endian");
typedef U32 __attribute__((may_alias)) AliasU32;
U32 swap32(U32 w) { return w >> 24 | (w >> 8 & 0xff00u) | (w << 8 & 0xff0000u) | w << 24; }
U32 sigma0(U32 x) { return rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3); }
U32 sigma1(U32 x) { return rotate(x, 17) ^ rotate(x, 19) ^ (x >> 10); }
// One round. s[0..3] hold a, b, c, d and s[4..7] e, f, g, h, each four at slots (k + 3) & 3 down to k & 3 in round
// k: the round writes the new a and e over d and h, so nothing moves between rounds. volatile keeps them in memory.
template<U32 k> __attribute__((always_inline)) inline void sha_round(volatile U32* s, U32 kw) {
    volatile U32* const right = s + 4;
    const U32 e = right[(k + 3) & 3], f = right[(k + 2) & 3], g = right[(k + 1) & 3];
    const U32 x = add(add(right[k & 3], kw), add(rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25), g ^ (e & (f ^ g))));
    right[k & 3] = add(s[k & 3], x);
    const U32 a = s[(k + 3) & 3], b = s[(k + 2) & 3], c = s[(k + 1) & 3];
    s[k & 3] = add(x, add(rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22), (a & b) | (c & (a | b))));
}
void put32(Byte* p, U32 value) {
    p[0] = Byte(value >> 24);
    p[1] = Byte(value >> 16);
    p[2] = Byte(value >> 8);
    p[3] = Byte(value);
}
}
bool equal(const Digest& a, const Digest& b) {
    U32 different = 0;
    for (U32 i = 0; i < 32; ++i) different |= a.bytes[i] ^ b.bytes[i];
    return different == 0;
}
Sha256::Sha256() { reset(); }
void Sha256::reset() {
    const U32 initial[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    for (U32 i = 0; i < 8; ++i) state_[i] = initial[i];
    low_ = high_ = used_ = 0;
    finished_ = false;
}
bool Sha256::update(const Byte* data, U32 count) {
    if (finished_ || (!data && count)) return false;
    const U32 low = low_ + count, high = high_ + U32(low < low_);
    if (high >= 0x20000000u) return false;
    low_ = low;
    high_ = high;
    U32 i = 0;
    if (used_) {                                   // finish a partly filled block first
        while (used_ < 64 && i < count) block_[used_++] = data[i++];
        if (used_ < 64) return true;
        blocks(block_, 1);
        used_ = 0;
    }
    if (count - i >= 64) {                         // whole blocks straight from the input
        blocks(data + i, (count - i) / 64);
        i += (count - i) & ~63u;
    }
    while (i < count) block_[used_++] = data[i++];
    return true;
}
void Sha256::blocks(const Byte* data, U32 count) {
    if (xyf::packet_engine::sha256(reinterpret_cast<uint32_t*>(state_), data, count)) return;
    for (; count; --count, data += 64) transform(data);
}
void Sha256::transform(const Byte* block) {
    U32 w[64];                                     // the whole message schedule first, then the rounds
    if ((reinterpret_cast<unsigned long>(block) & 3u) == 0) {
        const AliasU32* in = reinterpret_cast<const AliasU32*>(block);
        for (U32 i = 0; i < 16; ++i) w[i] = swap32(in[i]);
    } else {
        for (U32 i = 0; i < 16; ++i) w[i] = big32(block + 4 * i);
    }
    for (U32 i = 16; i < 64; ++i) w[i] = add(add(w[i - 16], w[i - 7]), add(sigma0(w[i - 15]), sigma1(w[i - 2])));
    volatile U32 s[8] = {state_[3], state_[2], state_[1], state_[0], state_[7], state_[6], state_[5], state_[4]};
    for (U32 i = 0; i < 64; i += 4) {
        sha_round<0>(s, constants[i] + w[i]);
        sha_round<1>(s, constants[i + 1] + w[i + 1]);
        sha_round<2>(s, constants[i + 2] + w[i + 2]);
        sha_round<3>(s, constants[i + 3] + w[i + 3]);
    }
    for (U32 i = 0; i < 4; ++i) { // round 63 left a, b, c, d at s[3] down to s[0], e .. h at s[7] .. s[4]
        state_[i] += s[3 - i];
        state_[4 + i] += s[7 - i];
    }
}
bool Sha256::finish(Digest& digest) {
    if (finished_) return false;
    block_[used_++] = 0x80;
    if (used_ > 56) {
        while (used_ < 64) block_[used_++] = 0;
        blocks(block_, 1);
        used_ = 0;
    }
    while (used_ < 56) block_[used_++] = 0;
    put32(block_ + 56, (high_ << 3) | (low_ >> 29));
    put32(block_ + 60, low_ << 3);
    blocks(block_, 1);
    for (U32 i = 0; i < 8; ++i) put32(digest.bytes + 4 * i, state_[i]);
    finished_ = true;
    return true;
}
}}
