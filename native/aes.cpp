#include "aes.hpp"
#include "../target/platform/packet_engine.hpp"
// rijndael-alg-fst (third_party/rijndael-fst: version, licence and its one local change in the README): the
// table-driven AES reference code, AES-256 decryption only (the .tfw reader runs its own random-access CBC over
// single blocks). Included in an unnamed namespace, so its unused encryption and tables are dropped.
#include <stdint.h>
namespace {
typedef uint8_t u8;
typedef uint32_t u32;
#define XYF_RIJNDAEL_FREESTANDING 1
#define KASSERT(exp, msg)
// The round constants computed, not a table: rcon[2] (0x04000000) is a boot-ROM address to the builder's audit of
// stored words (xyf_dev/build/otp_audit.py).
#define XYF_RIJNDAEL_RCON 1
struct RoundConstants {
    u32 operator[](int i) const {
        u32 c = 1;
        while (i-- > 0) c = (c << 1) ^ (c & 0x80u ? 0x11bu : 0u);
        return c << 24;
    }
};
const RoundConstants rcon = {};
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../third_party/rijndael-fst/rijndael-alg-fst.c"
#pragma GCC diagnostic pop
#undef KASSERT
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
    for (U32 i = 0; i < 32; ++i) key_[i / 4] |= static_cast<uint32_t>(key[i]) << 8 * (i & 3);
    ready_ = rijndaelKeySetupDec(schedule_, key, 256) == rounds;
    return ready_;
}
bool Aes256::decrypt(const Byte* input, Byte* output) const {
    if (!ready_ || !input || !output) return false;
    rijndaelDecrypt(schedule_, rounds, input, output);
    return true;
}
bool Aes256::decrypt_cbc(Byte* chain, Byte* data, U32 blocks) const {
    typedef uint32_t __attribute__((may_alias)) Word;
    if (!ready_ || !chain || !data || (reinterpret_cast<uintptr_t>(data) & 3u)) return false;
    if (!blocks) return true;
    uint32_t before[4], last[4];
    for (U32 i = 0; i < 4; ++i) {
        const Byte* const p = chain + 4 * i;
        before[i] = U32(p[0]) | U32(p[1]) << 8 | U32(p[2]) << 16 | U32(p[3]) << 24;
        last[i] = reinterpret_cast<const Word*>(data)[4 * (blocks - 1) + i];
    }
    const xyf::packet_engine::Result result =
        xyf::packet_engine::aes256_cbc(key_, before, reinterpret_cast<uint32_t*>(data), blocks);
    if (result == xyf::packet_engine::Result::lost) return false;
    if (result == xyf::packet_engine::Result::refused)
        for (Word* block = reinterpret_cast<Word*>(data); blocks; --blocks, block += 4) {
            uint32_t clear[4];
            rijndaelDecrypt(schedule_, rounds, reinterpret_cast<const Byte*>(block), reinterpret_cast<Byte*>(clear));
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
