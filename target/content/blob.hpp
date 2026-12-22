#ifndef XYF_BLOB_HPP
#define XYF_BLOB_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "../../native/hash.hpp"
// Raw content-addressed files: their name is the SHA-256 of their complete bytes.
// One bounded IO per step; publication only after the source and read-back hashes agree.
namespace xyf { namespace blob {
XYF_SHARED_CONST char root[] = "/yaffs2/xy-forever/blobs";
XYF_SHARED_CONST char pack_refs[] = "xyf-pack-v1.sha256";
// an imported pack's records (pack_refs and its identity record) live in pack_records/<pack id>/, outside the pack
// folder the OS reads, and stay there whether the pack is retained or active.
XYF_SHARED_CONST char pack_records[] = "/yaffs2/xy-forever/pack-records";
static const uint32_t write_piece = 4096; // bytes per write request (file_client::piece_max)
struct Copy {
    char source[240], temporary[240], target[240];
    uint8_t expected[32], spare[write_piece]; // spare: read_keep's
    const uint8_t* bytes;                     // its last answer, count bytes
    xyf_core::hash::Sha256 hash;
    uint32_t stage, count, written;
    int input, output;
};
static inline bool path(char* out, const char* a, const char* b) {
    uint32_t n = 0;
    for (; *a; ++a) {
        if (n == 239) return false;
        out[n++] = *a;
    }
    for (; *b; ++b) {
        if (n == 239) return false;
        out[n++] = *b;
    }
    out[n] = 0;
    return true;
}
static inline void scratch_name(char* out, uint32_t size) {
    static const char prefix[] = "/yaffs2/xy-forever/tmp/put-";
    uint32_t n = 0;
    for (; prefix[n]; ++n) out[n] = prefix[n];
    for (uint32_t i = 0; i != 8; ++i) out[n + i] = "0123456789abcdef"[(size >> (28 - 4 * i)) & 15u];
    static const char tail[] = "-b10bcace";
    for (uint32_t i = 0; i != sizeof(tail); ++i) out[n + 8 + i] = tail[i];
}
static inline bool begin(Copy& c, const char* source, const char* temporary, const uint8_t* expected) {
    c.stage = 0;
    c.input = c.output = -1;
    for (uint32_t i = 0; i != 32; ++i) c.expected[i] = expected[i];
    char name[66];
    name[0] = '/';
    for (uint32_t i = 0; i != 32; ++i) {
        name[1 + 2 * i] = "0123456789abcdef"[expected[i] >> 4];
        name[2 + 2 * i] = "0123456789abcdef"[expected[i] & 15];
    }
    name[65] = 0;
    return path(c.source, source, "") && path(c.temporary, temporary, "") && path(c.target, root, name);
}
// Copy an immutable blob to a fresh, ordinary file.
static inline bool begin_restore(Copy& c, const char* source, const char* scratch, const char* destination,
                                 const uint8_t* expected) {
    return begin(c, source, scratch, expected) && path(c.target, destination, "");
}
static inline bool matches(Copy& c) {
    xyf_core::hash::Digest d;
    if (!c.hash.finish(d)) return false;
    uint32_t diff = 0;
    for (uint32_t i = 0; i != 32; ++i) diff |= d.bytes[i] ^ c.expected[i];
    return !diff;
}
// 0 more, 2 ready to publish, -1 failed. A failed/cut copy leaves only scratch bytes.
template<class Io> static int advance(Copy& c, Io& io) {
    int n;
    switch (c.stage) {
    case 0:
        c.input = io.open(c.source, false);
        if (c.input < 0) return -1;
        c.hash.reset();
        c.stage = 1;
        return 0;
    case 1:
        c.output = io.open(c.temporary, true);
        if (c.output < 0) return -1;
        c.stage = 2;
        return 0;
    case 2:
        n = io.read_keep(c.input, c.hash, c.spare, c.bytes);
        if (n < 0) return -1;
        if (!n) {
            c.stage = matches(c) ? 4u : 15u;
            return 0;
        }
        c.count = uint32_t(n);
        c.written = 0;
        c.stage = 3;
        return 0;
    case 3: {
        const uint32_t left = c.count - c.written, want = left < write_piece ? left : write_piece;
        n = io.write(c.output, c.bytes + c.written, want);
        if (n <= 0 || uint32_t(n) > want) return -1;
        c.written += uint32_t(n);
        if (c.written == c.count) c.stage = 2;
        return 0;
    }
    case 4:
        n = io.close(c.input);
        c.input = -1;
        if (n) return -1;
        c.stage = 5;
        return 0;
    case 5:
        n = io.close(c.output);
        c.output = -1;
        if (n) return -1;
        c.stage = 6;
        return 0;
    case 6:
        c.input = io.open(c.temporary, false);
        if (c.input < 0) return -1;
        c.hash.reset();
        c.stage = 7;
        return 0;
    case 7:
        n = io.read_hash(c.input, c.hash);
        if (n) return n < 0 ? -1 : 0;
        c.stage = matches(c) ? 8u : 15u;
        return 0;
    case 8:
        n = io.close(c.input);
        c.input = -1;
        if (n) return -1;
        c.stage = 9;
        return 0;
    case 9: return 2;
    default: return -1;
    }
}
// Also after a lost link: close then sends nothing, but takes the read still out.
template<class Io> static void abandon(Copy& c, Io& io) {
    if (c.input >= 0) io.close(c.input);
    if (c.output >= 0) io.close(c.output);
    c.input = c.output = -1;
}
}}
#endif
