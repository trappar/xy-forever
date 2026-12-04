// native/memory.cpp (the device's byte-at-a-time memcpy, memset, memmove, memcmp) against the host libc on random
// buffers, fixed seed; for tests/test_memory.py. The file is included with its symbols renamed, so it does not
// replace libc's. Built at -O0 (hosttest/CMakeLists.txt) so its loops stay loops, not calls back into libc.
#include <stdio.h>
#include <string.h>
#include <random>
#include <vector>

#define memcpy device_memcpy
#define memset device_memset
#define memmove device_memmove
#define memcmp device_memcmp
#include "memory.cpp"
#undef memcpy
#undef memset
#undef memmove
#undef memcmp

typedef std::vector<unsigned char> Bytes;
static int failures = 0;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            if (failures++ < 10) printf("line %d: %s\n", __LINE__, #condition);                                        \
        }                                                                                                              \
    } while (0)

static Bytes random_bytes(std::mt19937& rng, size_t count) {
    Bytes out(count);
    for (size_t i = 0; i != count; ++i) out[i] = static_cast<unsigned char>(rng());
    return out;
}

static int sign(int value) { return (value > 0) - (value < 0); }

int main() {
    std::mt19937 rng(0x5eed);
    for (int round = 0; round != 400; ++round) {
        const size_t size = 1 + rng() % 96;
        const size_t count = rng() % (size + 1);  // zero included
        const size_t from = rng() % (size - count + 1), to = rng() % (size - count + 1);
        const Bytes base = random_bytes(rng, size);

        // memcpy: disjoint buffers, and the return value
        Bytes got = random_bytes(rng, size), want = got;
        CHECK(device_memcpy(got.data() + to, base.data() + from, count) == got.data() + to);
        memcpy(want.data() + to, base.data() + from, count);
        CHECK(got == want);

        // memset: values above 0x7f and above 0xff too (the int is truncated to a byte)
        const int value = static_cast<int>(rng() % 600) - 100;
        got = want = base;
        CHECK(device_memset(got.data() + to, value, count) == got.data() + to);
        memset(want.data() + to, value, count);
        CHECK(got == want);

        // memmove: overlapping, forward and backward (and in place)
        got = want = base;
        CHECK(device_memmove(got.data() + to, got.data() + from, count) == got.data() + to);
        memmove(want.data() + to, want.data() + from, count);
        CHECK(got == want);

        // memcmp: the sign (the device returns the byte difference, libc only promises the sign), and equality
        Bytes other = base;
        if (count != 0 && rng() % 2) other[from + rng() % count] = static_cast<unsigned char>(rng());
        CHECK(sign(device_memcmp(base.data() + from, other.data() + from, count)) ==
              sign(memcmp(base.data() + from, other.data() + from, count)));
    }

    // memmove overlaps by every shift, both directions
    for (size_t shift = 1; shift != 8; ++shift) {
        Bytes forward(16), backward;
        for (size_t i = 0; i != 16; ++i) forward[i] = static_cast<unsigned char>(i + 1);
        backward = forward;
        Bytes want_forward = forward, want_backward = backward;
        device_memmove(forward.data() + shift, forward.data(), 16 - shift);
        memmove(want_forward.data() + shift, want_forward.data(), 16 - shift);
        CHECK(forward == want_forward);
        device_memmove(backward.data(), backward.data() + shift, 16 - shift);
        memmove(want_backward.data(), want_backward.data() + shift, 16 - shift);
        CHECK(backward == want_backward);
    }

    // zero lengths touch nothing; bytes compare as unsigned
    const unsigned char low[] = {0x01}, high[] = {0xff};
    unsigned char untouched[] = {7, 8};
    CHECK(device_memcmp(nullptr, nullptr, 0) == 0);
    CHECK(device_memcmp(low, high, 1) < 0);
    CHECK(device_memcmp(high, low, 1) > 0);
    CHECK(device_memcmp(high, high, 1) == 0);
    device_memset(untouched, 0, 0);
    device_memcpy(untouched, low, 0);
    device_memmove(untouched, low, 0);
    CHECK(untouched[0] == 7 && untouched[1] == 8);

    printf(failures ? "FAILED\n" : "ok\n");
    return failures != 0;
}
