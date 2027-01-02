// The BF707's packet engine (target/platform/packet_engine.hpp) as the simulator and the Bluetooth test programs have
// it: with the computer's own SHA-256 instructions, a fraction of the work of native/hash.cpp's rounds, which the tests
// of hash.cpp itself run. Without such instructions it refuses, and the code does the work. AES always runs in code.
#include "platform/packet_engine.hpp"
#include <string.h>
#if defined(__ARM_FEATURE_SHA2)
#include <arm_neon.h>
#endif
namespace xyf { namespace packet_engine {
volatile uint32_t holds = 0, started = 0, stopped = 0; // the stock functions look (host/sim/stock.cpp)
bool start(uint8_t*) { return started = 1; }
void stop() { stopped = 1; }
Result aes256_cbc(const uint32_t*, const uint32_t*, uint32_t*, uint32_t) { return Result::refused; }
#if defined(__ARM_FEATURE_SHA2)
bool sha256(uint32_t* state, const uint8_t* blocks, uint32_t count) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32x4_t abcd = vld1q_u32(state), efgh = vld1q_u32(state + 4);
    for (; count; --count, blocks += 64) {
        const uint32x4_t abcd0 = abcd, efgh0 = efgh;
        uint32x4_t w[4];
        for (int i = 0; i != 4; ++i) w[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(blocks + 16 * i)));
        for (int i = 0; i != 16; ++i) {
            const uint32x4_t kw = vaddq_u32(w[i & 3], vld1q_u32(k + 4 * i)), before = abcd;
            abcd = vsha256hq_u32(abcd, efgh, kw);
            efgh = vsha256h2q_u32(efgh, before, kw);
            if (i < 12)
                w[i & 3] = vsha256su1q_u32(vsha256su0q_u32(w[i & 3], w[(i + 1) & 3]), w[(i + 2) & 3], w[(i + 3) & 3]);
        }
        abcd = vaddq_u32(abcd, abcd0);
        efgh = vaddq_u32(efgh, efgh0);
    }
    vst1q_u32(state, abcd);
    vst1q_u32(state + 4, efgh);
    return true;
}
#else
bool sha256(uint32_t*, const uint8_t*, uint32_t) { return false; }
#endif
}}
