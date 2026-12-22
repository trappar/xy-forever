#ifndef XYF_PACKET_ENGINE_HPP
#define XYF_PACKET_ENGINE_HPP
#include <stdint.h>
// The BF707's security packet engine (PKTE, 0x200e0000): SHA-256 at about 60 MB/s and AES-256-CBC decryption at 15,
// against 5 and 2.4 in code. The core feeds and drains it through its registers, as the stock bootloader does
// (11a0292a and 11a02706 hash, 11a023a0 and 11a02288 decrypt): no DMA, no interrupt. native/hash.cpp and
// native/aes.cpp call it and do the work in code when it refuses.
//  - Only enabled for B's sound pack import. All other callers use the software path.
//  - Each call loads all it needs and leaves the engine reset, its configuration 0 and its key registers cleared, as the
//    stock routines expect it: each of theirs starts with a reset too. OP-XY OS 1.1.33 to 1.2.6 never touch it.
//  - The stock boot partition writer loads its key once and logs between the pieces it encrypts, into our sink. So the
//    wrapper of every stock function that can reach the engine has a Hold, and an install stops ours for good first.
namespace xyf { namespace packet_engine {
enum class Result { done, refused, lost };
const uint32_t work_bytes = 8192;
#if defined(__ADSPBLACKFIN__) || defined(XYF_PACKET_ENGINE_MODEL) // not __bfin__: host builds may define it
extern volatile uint32_t holds;
// The engine answers one known SHA-256 and one known AES block rightly, then 4 KiB of each as the code does, the hash
// from an aligned and an odd address: on. False: code only, until the next start. work: work_bytes to write over, word aligned.
bool start(uint8_t* work);
// End this import. The next one checks the hardware afresh.
void release();
// Off for good: only a new start of the processor ends it. An accepted install, before the stock writer runs.
void stop();
// Whole 64-byte blocks (count of them) into the working state, FIPS 180-4's words; the state only when it is done.
bool sha256(uint32_t* state, const uint8_t* blocks, uint32_t count);
// Whole 16-byte blocks decrypted in place, all words as they lie in memory. refused: nothing touched. lost: the engine
// stopped halfway, data is neither; it refuses from then on, so the caller fetches the ciphertext again and goes on.
Result aes256_cbc(const uint32_t* key, const uint32_t* iv, uint32_t* data, uint32_t count);
#else
__attribute__((weak)) volatile uint32_t holds = 0; // the simulator's stock functions ask for it
__attribute__((weak)) volatile uint32_t stopped = 0;
__attribute__((weak)) volatile uint32_t lose = 0; // tests: the next calls of aes256_cbc are lost
inline bool start(uint8_t*) { return !stopped; }
inline void release() {}
inline void stop() { stopped = 1; }
inline bool sha256(uint32_t*, const uint8_t*, uint32_t) { return false; }
inline Result aes256_cbc(const uint32_t*, const uint32_t*, uint32_t* data, uint32_t count) {
    if (!lose) return Result::refused;
    lose = lose - 1;
    for (uint32_t i = 0; i != count; ++i) data[4 * i] ^= 1;
    return Result::lost;
}
#endif
// While one lives, sha256 and aes256_cbc refuse.
struct Hold {
    __attribute__((always_inline)) Hold() { holds = holds + 1; }
    __attribute__((always_inline)) ~Hold() { holds = holds - 1; }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;
};
}}
#endif
