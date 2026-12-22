#include "platform/packet_engine.hpp"
#if defined(__ADSPBLACKFIN__) || defined(XYF_PACKET_ENGINE_MODEL)
#include "platform/hw.hpp"
#include "platform/smmr.hpp"
#include "../../native/aes.hpp"
#include "../../native/hash.hpp"
namespace xyf { namespace packet_engine {
volatile uint32_t holds XYF_DATA = 0;
namespace {
typedef uint32_t U32;
// Offsets, as in the public Linux driver for this engine (drivers/crypto/adi) and the stock routines; every value
// written is one the stock routines write.
enum : U32 {
    ctl_stat = 0x000,
    length = 0x01c,
    command_count = 0x090,   // written: commands added; result_count: results taken
    result_count = 0x094,
    config = 0x100,
    status = 0x104,
    in_count = 0x110,        // read: bytes in the buffer; written: bytes added (in) or taken (out)
    out_count = 0x114,
    sa_command = 0x400,      // two words
    sa_key = 0x408,
    sa_ready = 0x47c,
    state_iv = 0x500,
    state_bytes = 0x510,     // two words
    state_digest = 0x518,
    buffer = 0x800           // 64 words: written, the input's; read, the output's
};
const U32 batch = 32;                                 // words moved at a time: half the buffer
const U32 most = 0xfffc0u;                            // bytes in one command
const U32 patience = 4000000u;                        // cycles (10 ms) without progress: the engine is given up
const U32 idle = 1, busy = 2, off = 3, ended = 4;
volatile U32 engine XYF_DATA = off;

#if defined(XYF_PACKET_ENGINE_MODEL) // tests/native/packet_engine_test.cpp: Port, reg, put, get and read
#include XYF_PACKET_ENGINE_MODEL
#else
const U32 base = 0x200e0000u;
typedef volatile U32* Port;
Port reg(U32 at) { return XYF_PTR(volatile U32*, base + at); } // to write; reads go through smmr
void put(U32 at, U32 value) { *reg(at) = value; }
__attribute__((always_inline)) inline U32 read(U32 at) { return smmr::read32(base + at); }
__attribute__((noinline)) U32 get(U32 at) { return read(at); }
#endif
U32 now() {
    U32 low, high;
    XYF_CYCLES(low, high);
    (void)high;
    return low;
}
bool take() {
    if (holds || engine != idle) return false; // the stock code's, off, given up, or this call interrupted another one
    engine = busy;
    return true;
}
void begin(U32 bytes, U32 command0, U32 command1) {
    put(ctl_stat, 1);
    put(length, bytes | 1u << 22);
    put(command_count, 1);
    put(sa_command, command0);
    put(sa_command + 4, command1);
}
void reset() {
    put(config, 3);
    XYF_SSYNC();
    put(config, 0);
}
// Waits until the register's bits below mask are at least (or, less set, at most) the bound. The time is taken before
// the read, so an interrupt of any length between the two is followed by another read, never taken for a stopped engine.
bool wait(U32 at, U32 mask, U32 bound, bool less) {
    const U32 start = now();
    for (;;) {
        const bool late = now() - start > patience;
        const U32 value = get(at) & mask;
        if (less ? value <= bound : value >= bound) return true;
        if (late) return false;
    }
}
bool finished() { return wait(status, 1u << 9, 1u << 9, false); } // only now are the error bits all there
bool hash(U32* state, const uint8_t* from, U32 words) {
    reset();
    begin(words * 4, 0x20803fc3u | 2u << 26, 1); // SHA-256, not its last blocks, on from the state given
    put(state_bytes, 64);
    put(state_bytes + 4, 0);
    for (U32 i = 0; i != 8; ++i) put(state_digest + 4 * i, state[i]);
    put(sa_ready, 1);
    const bool aligned = (reinterpret_cast<unsigned long>(from) & 3u) == 0;
    for (U32 at = 0; at != words;) {
        const U32 n = words - at < batch ? words - at : batch;
        if (!wait(in_count, 0x1ffu, (64 - batch) * 4, true)) return false;
        Port to = reg(buffer + 4 * (at & 63u));
        if (aligned) {
            const U32* in = reinterpret_cast<const U32*>(from);
            for (U32 i = 0; i != n; ++i) *to++ = *in++;
            from += 4 * n;
        } else {
            for (U32 i = 0; i != n; ++i, from += 4)
                *to++ = U32(from[0]) | U32(from[1]) << 8 | U32(from[2]) << 16 | U32(from[3]) << 24;
        }
        put(in_count, n * 4);
        at = at + n;
    }
    if (!finished()) return false;
    const U32 end = get(status), left = end >> 22, result = get(ctl_stat);
    if (left) put(out_count, left * 4); // the running digest, also left in the output buffer
    U32 words_out[8];
    for (U32 i = 0; i != 8; ++i) words_out[i] = get(state_digest + 4 * i);
    put(result_count, 1);
    if ((end & 0x1e0u) || (result & 0xf0000u)) return false;
    for (U32 i = 0; i != 8; ++i) state[i] = words_out[i];
    return true;
}
bool decrypt(const U32* key, const U32* iv, U32* data, U32 words) {
    reset();
    for (U32 i = 0; i != 8; ++i) put(sa_key + 4 * i, key[i]);
    for (U32 i = 0; i != 4; ++i) put(state_iv + 4 * i, iv[i]);
    begin(words * 4, 0xf3c8u, 0x04000100u); // AES-256-CBC, decrypt
    put(sa_ready, 1);
    bool good = true;
    for (U32 in = 0, out = 0; out != words;) {
        // At most two batches are inside, so there is always room for this one, and the engine has the next to work
        // on while this one's words are read (that is what takes the time: some 50 cycles each).
        while (in != words && in - out <= batch) {
            const U32 n = words - in < batch ? words - in : batch;
            Port to = reg(buffer + 4 * (in & 63u));
            const U32* from = data + in;
            for (U32 i = 0; i != n; ++i) *to++ = *from++;
            put(in_count, n * 4);
            in += n;
        }
        const U32 n = words - out < batch ? words - out : batch;
        good = wait(out_count, 0x1ffu, n * 4, false);
        if (!good) break;
        for (U32 i = 0; i != n; ++i) data[out + i] = read(buffer + 4 * ((out + i) & 63u));
        put(out_count, n * 4);
        out += n;
    }
    good = good && finished() && !(get(status) & 0x1e0u) && !(get(ctl_stat) & 0xf0000u);
    put(result_count, 1);
    for (U32 i = 0; i != 8; ++i) put(sa_key + 4 * i, 0);
    return good;
}
const U32 initial[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u}; // FIPS 180-4's
// One block says nothing about a run through the whole buffer, which every file is.
bool as_code(uint8_t* work) {
    const U32 bytes = 4096;
    uint8_t* const text = work + 1;
    U32 state[8], fast[8], key[8], wrong = 0;
    for (U32 i = 0, x = 1; i != bytes; ++i) work[i] = uint8_t((x = x * 1103515245u + 12345u) >> 16);
    for (U32 i = 0; i != 64; ++i) work[bytes + i] = 0; // SHA-256's padding
    work[bytes] = 0x80;
    work[bytes + 62] = uint8_t(bytes * 8 >> 8);
    for (U32 i = 0; i != 8; ++i) state[i] = fast[i] = initial[i];
    if (!sha256(fast, work, bytes / 64 + 1)) return false; // aligned: fed faster
    for (U32 i = bytes + 64; i; --i) work[i] = work[i - 1];
    if (!sha256(state, text, bytes / 64 + 1)) return false;
    xyf_core::hash::Digest digest;
    {
        const Hold code;
        xyf_core::hash::Sha256 sha;
        if (!sha.update(text, bytes) || !sha.finish(digest)) return false;
    }
    for (U32 i = 0; i != 32; ++i) wrong |= digest.bytes[i] ^ uint8_t(state[i / 4] >> (24 - 8 * (i & 3)));
    for (U32 i = 0; i != 8; ++i) wrong |= state[i] ^ fast[i];
    U32 *const soft = reinterpret_cast<U32*>(work), *const hard = soft + bytes / 4;
    for (U32 i = 0; i != bytes / 4; ++i) hard[i] = soft[i];
    for (U32 i = 0; i != 8; ++i) key[i] = soft[i];
    if (aes256_cbc(key, key, hard, bytes / 16) != Result::done) return false; // the key's first half as the IV
    {
        const Hold code;
        xyf_core::crypto::Aes256 aes;
        uint8_t chain[16];
        for (U32 i = 0; i != 16; ++i) chain[i] = work[i];
        if (!aes.initialize(reinterpret_cast<const uint8_t*>(key)) || !aes.decrypt_cbc(chain, work, bytes / 16))
            return false;
    }
    for (U32 i = 0; i != bytes / 4; ++i) wrong |= hard[i] ^ soft[i];
    return !wrong;
}
}
bool start(uint8_t* work) {
    static const U32 abc[16] = {0x80636261u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x18000000u}; // FIPS 180-4's
    static const U32 digest[8] = {0xba7816bfu, 0x8f01cfeau, 0x414140deu, 0x5dae2223u,
                                  0xb00361a3u, 0x96177a9cu, 0xb410ff61u, 0xf20015adu};
    static const U32 cipher[4] = {0xcab7a28eu, 0xbf456751u, 0x9049fceau, 0x8960494bu}; // FIPS 197's C.3
    U32 state[8], key[8], data[4], wrong = 0;
    if (engine == ended) return false;
    for (U32 i = 0; i != 8; ++i) state[i] = initial[i];
    for (U32 i = 0; i != 8; ++i) key[i] = 0x03020100u + i * 0x04040404u;
    for (U32 i = 0; i != 4; ++i) data[i] = cipher[i];
    engine = idle;
    if (!sha256(state, reinterpret_cast<const uint8_t*>(abc), 1)) wrong = 1;
    if (aes256_cbc(key, key, data, 1) != Result::done) wrong = 1; // the key's first half as the IV
    for (U32 i = 0; i != 8; ++i) wrong |= state[i] ^ digest[i];
    for (U32 i = 0; i != 4; ++i) wrong |= data[i] ^ key[i] ^ (0x33221100u + i * 0x44444444u);
    if (wrong || !as_code(work)) engine = off;
    return engine == idle;
}
void release() {
    if (engine == idle) engine = off;
}
void stop() { engine = ended; }
bool sha256(U32* state, const uint8_t* blocks, U32 count) {
    if (!take()) return false;
    U32 next[8];
    for (U32 i = 0; i != 8; ++i) next[i] = state[i];
    bool good = true;
    for (U32 left = count * 64; good && left;) {
        const U32 bytes = left < most ? left : most;
        good = hash(next, blocks, bytes / 4);
        blocks += bytes;
        left -= bytes;
    }
    reset();
    engine = good ? idle : off;
    if (!good) return false;
    for (U32 i = 0; i != 8; ++i) state[i] = next[i];
    return true;
}
Result aes256_cbc(const U32* key, const U32* iv, U32* data, U32 count) {
    if (count > most / 16 || !take()) return Result::refused;
    const bool good = decrypt(key, iv, data, count * 4);
    reset();
    engine = good ? idle : off;
    return good ? Result::done : Result::lost;
}
}}
#endif
