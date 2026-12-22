#ifndef XYF_AES_HPP
#define XYF_AES_HPP
#include <stdint.h>
#include "ldr.hpp"
namespace xyf_core { namespace crypto {
// AES-256 decryption, FIPS 197: the packet engine, or rijndael-alg-fst (native/aes.cpp). Key and schedule are
// transient and explicitly erased.
class Aes256 {
public:
    Aes256();
    ~Aes256();
    bool initialize(const Byte* key32);
    bool decrypt(const Byte* input16, Byte* output16) const;
    // CBC (SP 800-38A) over whole blocks, in place; data word aligned. chain: the ciphertext block before them, then
    // their last one. False with a key: the packet engine gave up halfway and data is lost; the same ciphertext
    // fetched again decrypts (in code, from then on).
    bool decrypt_cbc(Byte* chain16, Byte* data, U32 blocks) const;
    void erase();

private:
    Aes256(const Aes256&);
    Aes256& operator=(const Aes256&);
    static const int rounds = 14;
    uint32_t schedule_[4 * (rounds + 1)], key_[8];     // key_: the key's bytes as they come
    bool ready_;
};
}}
#endif
