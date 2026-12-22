#ifndef XYF_SIM_BOOT_CRYPTO_HPP
#define XYF_SIM_BOOT_CRYPTO_HPP
#include <stdint.h>
#include <string.h>
#include "../../native/aes.hpp"
namespace xyf_sim {
// The stock writer's in-place encryption, from the 1.2.1 listing. 88a06a0c loads the key (OTP selectors 3 and 4) and the IV
// into the packet engine once an image; 11a02170 then runs per batch of 128 sectors with a stride of 2 (88a06e08): it
// feeds words 0, 2, 4, ... of the batch and stores each result where its word was. So AES-256-CBC over the even words, one
// chain through all batches, the odd words as they are. The reader does the same (88a07428, header version 3). The IV
// is made up here (the real one is the stock image's, 11802908).
const uint8_t boot_iv[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
class BootEncrypt { // FIPS 197, plainly: native/aes.cpp has the decryption only
public:
    explicit BootEncrypt(const uint8_t* key) {
        uint8_t p = 1, q = 1;                         // the S-box from its definition: q = 1 / p
        do {
            p = uint8_t(p ^ twice(p));
            q = uint8_t(q ^ q << 1);
            q = uint8_t(q ^ q << 2);
            q = uint8_t(q ^ q << 4);
            if (q & 0x80) q ^= 0x09;
            sbox_[p] = uint8_t(q ^ turn(q, 1) ^ turn(q, 2) ^ turn(q, 3) ^ turn(q, 4) ^ 0x63);
        } while (p != 1);
        sbox_[0] = 0x63;
        memcpy(round_, key, 32);
        uint8_t constant = 1;
        for (int i = 32; i != 240; i += 4) {
            uint8_t t[4];
            memcpy(t, round_ + i - 4, 4);
            if (i % 32 == 0) {
                const uint8_t first = t[0];
                t[0] = uint8_t(sbox_[t[1]] ^ constant);
                t[1] = sbox_[t[2]];
                t[2] = sbox_[t[3]];
                t[3] = sbox_[first];
                constant = twice(constant);
            } else if (i % 32 == 16)
                for (uint8_t& b : t) b = sbox_[b];
            for (int k = 0; k != 4; ++k) round_[i + k] = uint8_t(round_[i + k - 32] ^ t[k]);
        }
    }
    void batch(uint8_t* chain, uint8_t* data, uint32_t bytes) const { // chain: the last cipher block afterwards
        for (uint32_t at = 0; at != bytes; at += 32) {
            for (int i = 0; i != 16; ++i) chain[i] ^= data[at + 2 * (i & ~3) + (i & 3)];
            block(chain);
            for (int i = 0; i != 16; ++i) data[at + 2 * (i & ~3) + (i & 3)] = chain[i];
        }
    }

private:
    static uint8_t twice(uint8_t v) { return uint8_t(v << 1 ^ (v & 0x80 ? 0x1b : 0)); }
    static uint8_t turn(uint8_t v, int n) { return uint8_t(v << n | v >> (8 - n)); }
    void block(uint8_t* s) const {
        for (int i = 0; i != 16; ++i) s[i] ^= round_[i];
        for (int round = 1; round != 15; ++round) {
            uint8_t t[16];
            for (int i = 0; i != 16; ++i) t[i] = sbox_[s[(i + 4 * (i % 4)) % 16]];
            for (int c = 0; c != 16; c += 4) {
                const uint8_t all = uint8_t(t[c] ^ t[c + 1] ^ t[c + 2] ^ t[c + 3]);
                for (int i = 0; i != 4; ++i)
                    s[c + i] = uint8_t(round == 14 ? t[c + i] :
                                                     t[c + i] ^ all ^ twice(uint8_t(t[c + i] ^ t[c + (i + 1) % 4])));
            }
            for (int i = 0; i != 16; ++i) s[i] ^= round_[16 * round + i];
        }
    }
    uint8_t sbox_[256], round_[240];
};
inline void boot_decrypt(const uint8_t* key, uint8_t* data, uint32_t bytes,
                         const uint8_t* iv = boot_iv) { // the stock reader's
    xyf_core::crypto::Aes256 aes;
    aes.initialize(key);
    uint8_t chain[16], cipher[16], plain[16];
    memcpy(chain, iv, 16);
    for (uint32_t at = 0; at != bytes; at += 32) {
        for (int i = 0; i != 16; ++i) cipher[i] = data[at + 2 * (i & ~3) + (i & 3)];
        aes.decrypt(cipher, plain);
        for (int i = 0; i != 16; ++i) data[at + 2 * (i & ~3) + (i & 3)] = uint8_t(plain[i] ^ chain[i]);
        memcpy(chain, cipher, 16);
    }
}
}
#endif
