#include "aes.hpp"
#include "boot_zero.hpp"
#include "../target/platform/packet_engine.hpp"
#include <stdint.h>
// AES-256 decryption (FIPS 197) for what the packet engine doesn't do: an install's and a hand-over's check of the boot
// partition, and everything once the engine is off. The image holds only the inverse S-box; the table that makes the
// rounds fast is made from it by the first key.
namespace {
using xyf_core::Byte;
using xyf_core::U32;
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "column words assume little-endian");

// FIPS 197 Figure 14 (InvSbox)
const Byte inv_sbox[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb, 0x7c, 0xe3, 0x39,
    0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb, 0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2,
    0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e, 0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76,
    0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25, 0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc,
    0x5d, 0x65, 0xb6, 0x92, 0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d,
    0x84, 0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06, 0xd0, 0x2c,
    0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b, 0x3a, 0x91, 0x11, 0x41, 0x4f,
    0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73, 0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85,
    0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e, 0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62,
    0x0e, 0xaa, 0x18, 0xbe, 0x1b, 0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd,
    0x5a, 0xf4, 0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f, 0x60,
    0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef, 0xa0, 0xe0, 0x3b, 0x4d,
    0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61, 0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6,
    0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d,
};

// InvMixColumns of each inv_sbox value as a column's first byte. Nothing of a key.
uint32_t mixed[256] XYF_BOOT_ZERO = {};

uint32_t get32(const Byte* p) { return U32(p[0]) | U32(p[1]) << 8 | U32(p[2]) << 16 | U32(p[3]) << 24; }

// Forward S-box (key expansion only: 52 lookups per key), inverted from inv_sbox so only one table is stored.
Byte sbox(Byte x) {
    for (U32 i = 0; i < 256; ++i)
        if (inv_sbox[i] == x) return static_cast<Byte>(i);
    return 0;
}

uint32_t rotr(uint32_t w, U32 n) { return (w >> n) | (w << (32 - n)); }

uint32_t sub_word(uint32_t w) {
    uint32_t out = 0;
    for (U32 i = 0; i < 32; i += 8) out |= U32(sbox(static_cast<Byte>(w >> i))) << i;
    return out;
}

// Multiply each byte of a 4-byte column word by 2 in GF(2^8) (polynomial 0x11b).
uint32_t xtime4(uint32_t w) {
    const uint32_t hi = w & 0x80808080u;
    return ((w ^ hi) << 1) ^ ((hi >> 7) * 0x1bu);
}

// InvMixColumns as preprocessing by (04 x^2 + 05) followed by MixColumns, all four bytes of a column in parallel.
uint32_t inv_mix_column(uint32_t w) {
    w ^= xtime4(xtime4(w ^ rotr(w, 16)));
    const uint32_t r8 = rotr(w, 8);
    return r8 ^ rotr(w, 16) ^ rotr(w, 24) ^ xtime4(w ^ r8);
}

// One column of InvSubBytes, InvShiftRows and InvMixColumns: a to d are the words its bytes 0 to 3 come from. Byte n's
// share is mixed[] turned by n bytes, so one table does for the usual four.
__attribute__((always_inline)) inline uint32_t column(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const uint32_t odd = mixed[(b >> 8) & 0xffu] ^ rotr(mixed[d >> 24], 16);
    return mixed[a & 0xffu] ^ rotr(mixed[(c >> 16) & 0xffu], 16) ^ rotr(odd, 24);
}

// The equivalent inverse cipher (FIPS 197, 5.3.5) on column words.
void decrypt_block(const uint32_t* key, uint32_t* s) {
    key += 56;
    uint32_t a = s[0] ^ key[0], b = s[1] ^ key[1], c = s[2] ^ key[2], d = s[3] ^ key[3];
    for (U32 round = 13; round; --round) {
        key -= 4;
        const uint32_t e = column(a, d, c, b) ^ key[0], f = column(b, a, d, c) ^ key[1],
                       g = column(c, b, a, d) ^ key[2];
        d = column(d, c, b, a) ^ key[3];
        a = e;
        b = f;
        c = g;
    }
    key -= 4;
    const uint32_t last[7] = {a, b, c, d, a, b, c};
    for (U32 i = 0; i < 4; ++i)
        s[i] = key[i] ^ (U32(inv_sbox[last[i] & 0xffu]) | U32(inv_sbox[(last[i + 3] >> 8) & 0xffu]) << 8 |
                         U32(inv_sbox[(last[i + 2] >> 16) & 0xffu]) << 16 | U32(inv_sbox[last[i + 1] >> 24]) << 24);
}
}

namespace xyf_core { namespace crypto {
Aes256::Aes256() : ready_(false) {}
Aes256::~Aes256() { erase(); }
void Aes256::erase() {
    volatile uint32_t* key = schedule_;
    for (U32 i = 0; i < sizeof(schedule_) / 4; ++i) key[i] = 0;
    key = key_;
    for (U32 i = 0; i < 8; ++i) key[i] = 0;
    ready_ = false;
}
bool Aes256::initialize(const Byte* key) {
    erase();
    if (!key) return false;
    for (U32 i = 0; i < 8; ++i) schedule_[i] = key_[i] = get32(key + 4 * i);
    U32 rcon = 1; // 7 round constants for AES-256: 0x01..0x40
    for (U32 i = 8; i < 60; ++i) {
        uint32_t t = schedule_[i - 1];
        if ((i & 7) == 0) {
            t = sub_word(rotr(t, 8)) ^ rcon;
            rcon <<= 1;
        } else if ((i & 7) == 4) t = sub_word(t);
        schedule_[i] = schedule_[i - 8] ^ t;
    }
    if (!mixed[255])
        for (U32 i = 0; i < 256; ++i) mixed[i] = inv_mix_column(inv_sbox[i]);
    for (U32 i = 4; i < 56; ++i) schedule_[i] = inv_mix_column(schedule_[i]);
    ready_ = true;
    return true;
}
bool Aes256::decrypt(const Byte* input, Byte* output) const {
    if (!ready_ || !input || !output) return false;
    uint32_t s[4];
    for (U32 i = 0; i < 4; ++i) s[i] = get32(input + 4 * i);
    decrypt_block(schedule_, s);
    for (U32 i = 0; i < 4; ++i, output += 4) {
        output[0] = static_cast<Byte>(s[i]);
        output[1] = static_cast<Byte>(s[i] >> 8);
        output[2] = static_cast<Byte>(s[i] >> 16);
        output[3] = static_cast<Byte>(s[i] >> 24);
    }
    return true;
}
bool Aes256::decrypt_cbc(Byte* chain, Byte* data, U32 blocks) const {
    typedef uint32_t __attribute__((may_alias)) Word;
    if (!ready_ || !chain || !data || (reinterpret_cast<uintptr_t>(data) & 3u)) return false;
    if (!blocks) return true;
    uint32_t before[4], last[4];
    for (U32 i = 0; i < 4; ++i) {
        before[i] = get32(chain + 4 * i);
        last[i] = reinterpret_cast<const Word*>(data)[4 * (blocks - 1) + i];
    }
    const xyf::packet_engine::Result result =
        xyf::packet_engine::aes256_cbc(key_, before, reinterpret_cast<uint32_t*>(data), blocks);
    if (result == xyf::packet_engine::Result::lost) return false;
    if (result == xyf::packet_engine::Result::refused)
        for (Word* block = reinterpret_cast<Word*>(data); blocks; --blocks, block += 4) {
            uint32_t clear[4];
            for (U32 i = 0; i < 4; ++i) clear[i] = block[i];
            decrypt_block(schedule_, clear);
            for (U32 i = 0; i < 4; ++i) {
                const uint32_t cipher = block[i];
                block[i] = clear[i] ^ before[i];
                before[i] = cipher;
            }
        }
    for (U32 i = 0; i < 16; ++i) chain[i] = static_cast<Byte>(last[i / 4] >> 8 * (i & 3));
    return true;
}
}}
