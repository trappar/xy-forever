// target/platform/packet_engine.cpp over a model of the engine's registers (only the device build has the real one):
// right answers, the self-test, a Hold, an engine that stops or answers wrongly, and the state it is left in.
#include "doctest.h"
#include "hash.hpp"
#include "aes.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace {
struct Model {
    std::map<uint32_t, uint32_t> regs;
    uint32_t in[64] = {}, out[64] = {}, fed = 0, given = 0, waiting = 0, polls = 0, operations = 0, writes = 0,
             clock = 0;
    uint32_t stop_after = ~0u, status_error = 0, control_error = 0, wrong_after = 0, right = 0, only = 0, state[8] = {};
    bool stopped = false, wrong = false, interrupted = false;
    std::vector<uint32_t> text;
} model;
uint32_t swap(uint32_t w) { return w >> 24 | (w >> 8 & 0xff00u) | (w << 8 & 0xff0000u) | w << 24; }
uint32_t turn(uint32_t x, int n) { return x >> n | x << (32 - n); }
// SHA-256's compression; its constants are the first primes' cube roots
void compress(uint32_t* s, const uint32_t* block) {
    static uint32_t k[64];
    for (uint32_t n = 2, at = 0; !k[63]; ++n) {
        bool prime = true;
        for (uint32_t d = 2; d * d <= n; ++d) prime = prime && n % d;
        const double root = std::cbrt(double(n));
        if (prime) k[at++] = uint32_t((root - std::floor(root)) * 4294967296.0);
    }
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; ++i) w[i] = swap(block[i]);
    for (int i = 16; i < 64; ++i)
        w[i] = w[i - 16] + w[i - 7] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) +
               (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
    std::memcpy(v, s, 32);
    for (int i = 0; i < 64; ++i) {
        const uint32_t a = v[0], e = v[4];
        const uint32_t x = v[7] + k[i] + w[i] + (turn(e, 6) ^ turn(e, 11) ^ turn(e, 25)) + ((e & v[5]) ^ (~e & v[6]));
        const uint32_t y = (turn(a, 2) ^ turn(a, 13) ^ turn(a, 22)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
        std::memmove(v + 1, v, 28);
        v[4] += x;
        v[0] = x + y;
    }
    for (int i = 0; i < 8; ++i) s[i] += v[i];
}
void work() {
    auto& r = model.regs;
    uint32_t started_from[8];
    for (int i = 0; i < 8; ++i) started_from[i] = r[0x518 + 4 * i];
    model.stopped = model.stopped || model.fed > model.stop_after;
    if (model.stopped || !r[0x47c]) return;
    const uint32_t wrong = model.wrong && model.fed > model.wrong_after && r[0x400] != model.right &&
                           (!model.only || model.only == model.operations);
    if (r[0x400] == 0xf3c8u) {
        uint32_t key[8], clear[4];
        for (int i = 0; i < 8; ++i) key[i] = r[0x408 + 4 * i];
        xyf_core::crypto::Aes256 aes;
        REQUIRE(aes.initialize(reinterpret_cast<const unsigned char*>(key)));
        for (; model.text.size() >= 4; model.text.erase(model.text.begin(), model.text.begin() + 4)) {
            REQUIRE(aes.decrypt(reinterpret_cast<const unsigned char*>(model.text.data()),
                                reinterpret_cast<unsigned char*>(clear)));
            for (int i = 0; i < 4; ++i, model.waiting += 4) {
                REQUIRE(model.waiting < 256);              // the output buffer never overruns
                model.out[model.given++ & 63] = clear[i] ^ r[0x500 + 4 * i] ^ wrong;
                r[0x500 + 4 * i] = model.text[i];
            }
        }
        return;
    }
    if (model.fed <= 32 && model.text.size() == model.fed) std::memcpy(model.state, started_from, 32);
    for (; model.text.size() >= 16; model.text.erase(model.text.begin(), model.text.begin() + 16))
        compress(model.state, model.text.data());
    model.state[0] ^= wrong;
}
// "Done" comes a few reads of the status after the last word, and with it the errors and SHA-256's digest.
bool done() {
    auto& r = model.regs;
    const bool sha = r[0x400] != 0xf3c8u;
    if (!r[0x47c] || model.stopped || model.fed * 4 != (r[0x1c] & 0xfffffu) || !model.text.empty()) return false;
    if ((!sha && model.waiting) || ++model.polls < 4) return false;
    if (sha)
        for (int i = 0; i < 8; ++i) r[0x518 + 4 * i] = model.state[i];
    r[0x104] = 1u << 9 | (sha ? 8u << 22 : 0) | model.status_error;
    return true;
}
void model_put(uint32_t at, uint32_t value) {
    auto& r = model.regs;
    ++model.writes;
    if (at >= 0x800) {
        model.in[(at - 0x800) / 4 & 63] = value;
        return;
    }
    if (at == 0x110) {
        for (uint32_t i = 0; i != value / 4; ++i) model.text.push_back(model.in[model.fed++ & 63]);
        work();
        return;
    }
    if (at == 0x114) {
        model.waiting -= value < model.waiting ? value : model.waiting;
        return;
    }
    if (at == 0x100 && value == 3) {                       // a reset: the key registers are not known to clear
        std::map<uint32_t, uint32_t> kept(r.lower_bound(0x408), r.lower_bound(0x428));
        r.swap(kept);
        model.fed = model.given = model.waiting = model.polls = 0;
        model.text.clear();
    }
    if (at == 0x090) ++model.operations;
    r[at] = value;
}
uint32_t model_get(uint32_t at) {
    if (at >= 0x800) return model.out[(at - 0x800) / 4 & 63];
    if (model.interrupted) { // not ready yet, then an interrupt of 12 ms
        model.interrupted = false;
        model.clock += 5000000u;
        return at == 0x110 ? 256 : 0;
    }
    if (at == 0x110) return uint32_t(model.text.size() * 4);
    if (at == 0x114) return model.waiting;
    if (at == 0x104) return done() ? model.regs[at] : 0;
    return at ? model.regs[at] : 2 | (model.polls > 3 ? model.control_error : 0);
}
struct Port {
    uint32_t at;
    Port& operator*() { return *this; }
    Port operator++(int) {
        const Port was = *this;
        at += 4;
        return was;
    }
    void operator=(uint32_t value) { model_put(at, value); }
};
}
#include "platform/smmr.hpp"
#undef XYF_CYCLES
#undef XYF_SSYNC
#define XYF_CYCLES(low, high) ((low) = model.clock += 100000u, (high) = 0)
#define XYF_SSYNC() ((void)0)
#define packet_engine packet_engine_model                  // the other sources here have the one that refuses
#undef XYF_PACKET_ENGINE_HPP
#define XYF_PACKET_ENGINE_MODEL "packet_engine_model.inc"
#include "../../target/platform/packet_engine.cpp"
#undef packet_engine

namespace {
namespace pe = xyf::packet_engine_model;
uint32_t work_area[pe::work_bytes / 4];
struct Started {
    Started() {
        model = Model();
        REQUIRE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
        model.operations = 0;
    }
};
void left_as_stock_expects() {
    CHECK(model.regs[0x100] == 0);
    CHECK(model.fed == 0);
    CHECK(model.waiting == 0);
    for (int i = 0; i < 8; ++i) CHECK(model.regs[0x408 + 4 * i] == 0);
}
std::vector<uint8_t> bytes(size_t n) {
    std::vector<uint8_t> out(n);
    uint32_t x = 1;
    for (auto& b : out) b = uint8_t((x = x * 1103515245u + 12345u) >> 16);
    return out;
}
}

TEST_CASE_FIXTURE(Started, "packet engine: SHA-256 as the code, at every alignment") {
    for (size_t offset = 0; offset != 4; ++offset)
        for (size_t blocks : {1, 2, 3, 9}) {
            auto data = bytes(offset + 64 * blocks + 64);
            uint8_t* const last = data.data() + offset + 64 * blocks;  // the padding
            std::memset(last, 0, 64);
            last[0] = 0x80;
            last[62] = uint8_t(blocks * 512 >> 8);
            uint32_t state[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
            REQUIRE(pe::sha256(state, data.data() + offset, uint32_t(blocks + 1)));
            xyf_core::hash::Sha256 sha;
            xyf_core::hash::Digest digest;
            REQUIRE(sha.update(data.data() + offset, unsigned(64 * blocks)));
            REQUIRE(sha.finish(digest));
            for (uint32_t& word : state) word = swap(word);
            CHECK(std::memcmp(state, digest.bytes, 32) == 0);
            left_as_stock_expects();
        }
}

TEST_CASE_FIXTURE(Started, "packet engine: AES-256-CBC as the code") {
    const auto key = bytes(32);
    uint32_t words[8];
    std::memcpy(words, key.data(), 32);
    xyf_core::crypto::Aes256 aes;
    REQUIRE(aes.initialize(key.data()));
    for (uint32_t blocks : {1u, 7u, 8u, 9u, 32u, 100u}) {
        const auto cipher = bytes(16 * blocks);
        std::vector<uint32_t> hard(4 * blocks), soft(4 * blocks);
        std::memcpy(hard.data(), cipher.data(), cipher.size());
        std::memcpy(soft.data(), cipher.data(), cipher.size());
        unsigned char before[16];
        std::memcpy(before, key.data(), 16);
        REQUIRE(pe::aes256_cbc(words, words, hard.data(), blocks) == pe::Result::done);
        REQUIRE(aes.decrypt_cbc(before, reinterpret_cast<unsigned char*>(soft.data()), blocks));
        CHECK(hard == soft);
        left_as_stock_expects();
    }
}

TEST_CASE_FIXTURE(Started, "packet engine: not a register written while held, however deep") {
    uint32_t state[8] = {}, key[8] = {}, data[4] = {};
    const uint8_t block[64] = {};
    const uint32_t writes = model.writes;
    {
        const pe::Hold outer;
        { const pe::Hold inner; }
        CHECK_FALSE(pe::sha256(state, block, 1));
        CHECK(pe::aes256_cbc(key, key, data, 1) == pe::Result::refused);
    }
    CHECK(model.writes == writes);
    CHECK(pe::sha256(state, block, 1));
}

TEST_CASE("packet engine: off until started, and after a wrong or missing answer") {
    uint32_t state[8] = {}, key[8] = {}, data[4] = {1, 2, 3, 4};
    const uint8_t block[64] = {};
    for (bool wrong : {true, false}) {
        model = Model();
        model.wrong = wrong;
        model.stopped = !wrong;
        CHECK_FALSE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
        left_as_stock_expects();
        model.wrong = model.stopped = false;
        const uint32_t writes = model.writes;
        CHECK_FALSE(pe::sha256(state, block, 1));
        CHECK(pe::aes256_cbc(key, key, data, 1) == pe::Result::refused);
        CHECK(model.writes == writes);
    }
    REQUIRE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
    model.stopped = true;                                  // later on: these blocks are lost, then the engine is off
    CHECK(pe::aes256_cbc(key, key, data, 1) == pe::Result::lost);
    left_as_stock_expects();
    model.stopped = false;
    CHECK(pe::aes256_cbc(key, key, data, 1) == pe::Result::refused);
}

TEST_CASE("packet engine: off when only a long run is wrong, of either kind") {
    for (uint32_t right : {0xf3c8u, 0x20803fc3u | 2u << 26}) { // the other one's command
        model = Model();
        model.wrong = true;
        model.wrong_after = 100;                               // words: past the known blocks
        model.right = right;
        CHECK_FALSE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
        left_as_stock_expects();
    }
}

// The known hash and AES block, then the long hash from an aligned and an odd address, then the long AES run
TEST_CASE("packet engine: off when any one run of the start is wrong") {
    for (uint32_t run = 1; run <= 6; ++run) {
        CAPTURE(run);
        model = Model();
        model.wrong = true;
        model.only = run;
        CHECK(pe::start(reinterpret_cast<uint8_t*>(work_area)) == (run == 6)); // there is no sixth
        CHECK(model.operations <= 5);
        left_as_stock_expects();
    }
}

TEST_CASE("packet engine: a stop or an error in the middle never gives a result") {
    const auto text = bytes(64 * 40);
    const auto key = bytes(32);
    uint32_t words[8];
    std::memcpy(words, key.data(), 32);
    for (int fault = 0; fault != 6; ++fault) {
        CAPTURE(fault);
        const bool aes = fault & 1;
        model = Model();
        REQUIRE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
        if (fault < 2) model.stop_after = 200;
        else if (fault < 4) model.control_error = 0x10000u;
        else model.status_error = 0x20;
        if (aes) {
            std::vector<uint32_t> data(text.size() / 4);
            std::memcpy(data.data(), text.data(), text.size());
            CHECK(pe::aes256_cbc(words, words, data.data(), uint32_t(text.size() / 16)) == pe::Result::lost);
        } else {
            uint32_t state[8] = {1, 2, 3, 4, 5, 6, 7, 8};
            CHECK_FALSE(pe::sha256(state, text.data(), 40));
            for (uint32_t i = 0; i < 8; ++i) CHECK(state[i] == i + 1); // as given: the code goes on from it
        }
        left_as_stock_expects();
        const uint32_t writes = model.writes;
        uint32_t state[8] = {};
        CHECK_FALSE(pe::sha256(state, text.data(), 1)); // off from here
        CHECK(model.writes == writes);
    }
}

TEST_CASE_FIXTURE(Started, "packet engine: a long interrupt in a wait is not a stopped engine") {
    uint32_t state[8] = {}, key[8] = {}, data[4] = {};
    const uint8_t block[64] = {};
    model.interrupted = true;
    CHECK(pe::sha256(state, block, 1));
    model.interrupted = true;
    CHECK(pe::aes256_cbc(key, key, data, 1) == pe::Result::done);
}

TEST_CASE_FIXTURE(Started, "packet engine: off between imports and tested afresh for each") {
    pe::release();
    uint32_t state[8] = {}, data[4] = {};
    const uint8_t block[64] = {};
    const uint32_t writes = model.writes;
    CHECK_FALSE(pe::sha256(state, block, 1));
    CHECK(pe::aes256_cbc(state, state, data, 1) == pe::Result::refused);
    CHECK(model.writes == writes);
    model.wrong = true;
    CHECK_FALSE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
    left_as_stock_expects();
}

TEST_CASE_FIXTURE(Started, "packet engine: stopped for an install, off for good") {
    uint32_t state[8] = {}, key[8] = {}, data[4] = {};
    const uint8_t block[64] = {};
    const uint32_t writes = model.writes;
    pe::stop();
    pe::release();
    CHECK_FALSE(pe::start(reinterpret_cast<uint8_t*>(work_area)));
    CHECK_FALSE(pe::sha256(state, block, 1));
    CHECK(pe::aes256_cbc(key, key, data, 1) == pe::Result::refused);
    CHECK(model.writes == writes);
    pe::engine = pe::off; // a new start of the processor
}
