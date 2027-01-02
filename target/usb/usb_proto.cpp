#include "usb/usb_proto.hpp"
#include "platform/copy.hpp"
#include "platform/crc32.hpp"
namespace xyf { namespace usbp {
uint32_t field_end(const uint8_t* payload, uint32_t length, uint32_t at) {
    while (at < length && payload[at]) ++at;
    return at;
}
uint32_t get32(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16);
    p[3] = uint8_t(v >> 24);
}
uint32_t encode(uint8_t type, uint8_t seq, const uint8_t* payload, uint32_t length, uint8_t* out, uint32_t capacity) {
    return encode_after(type, seq, 0, 0, payload, length, out, capacity);
}
uint32_t encode_after(uint8_t type, uint8_t seq, const uint8_t* head, uint32_t first, const uint8_t* rest,
                      uint32_t count, uint8_t* out, uint32_t capacity) {
    const uint32_t length = first + count;
    if (length > max_payload || capacity < header_bytes + length + trailer_bytes) return 0;
    out[0] = 'X';
    out[1] = 'F';
    out[2] = type;
    out[3] = seq;
    put32(out + 4, length);
    bytes::copy(out + header_bytes, head, first);
    bytes::copy(out + header_bytes + first, rest, count);
    put32(out + header_bytes + length, crc::update(0, out, header_bytes + length));
    return header_bytes + length + trailer_bytes;
}

namespace {
typedef uint32_t __attribute__((may_alias)) Word;
const uint32_t mask_words = mask_block / 4, each_byte = 0x01010101u, high_bits = 0x80808080u;
// Whether one of the block's bytes is value.
bool holds(const Word* block, uint32_t value) {
    const uint32_t same = value * each_byte;
    for (uint32_t i = 0; i != mask_words; ++i) {
        const uint32_t w = block[i] ^ same; // value's bytes are 0 in it
        if ((w - each_byte) & ~w & high_bits) return true;
    }
    return false;
}
// A value above 0 that none of the n bytes has, from 0xFF down; there is one (n is at most mask_block).
uint32_t unused(const uint8_t* data, uint32_t n) {
    uint8_t held[256];
    for (uint32_t i = 0; i != sizeof held; ++i) held[i] = 0; // (no memset in the cold build)
    for (uint32_t i = 0; i != n; ++i) held[data[i]] = 1;
    uint32_t free = 0xff;
    while (held[free]) --free;
    return free;
}
}
// Speed: a whole block of aligned words tries the first values a word at a time (random bytes leave out one of the first
// 8 in 97 of 100 blocks), then the table; a byte at a time took 0.15-0.2 ms for 4 KiB on the OP-XY.
void mask(const uint8_t* data, uint32_t count, uint8_t* masks, uint8_t* out) {
    const uint32_t room = mask_bytes(count);
    for (uint32_t i = 0; i != room; ++i) masks[i] = 0;
    const bool aligned = !((reinterpret_cast<uintptr_t>(data) | reinterpret_cast<uintptr_t>(out)) & 3u);
    for (; count; ++masks) {
        const uint32_t n = count < mask_block ? count : mask_block;
        const Word* const from = reinterpret_cast<const Word*>(data);
        const bool words = aligned && n == mask_block;
        uint32_t free = 0xff;
        if (words)
            while (free != 0xf7 && holds(from, free)) --free;
        if (!words || free == 0xf7) free = unused(data, n);
        const uint32_t m = free ^ 0xffu; // 0 when no byte is 0xFF: the bytes as they are
        if (words) {
            Word* const to = reinterpret_cast<Word*>(out);
            for (uint32_t i = 0; i != mask_words; ++i) to[i] = from[i] ^ m * each_byte;
        } else
            for (uint32_t i = 0; i != n; ++i) out[i] = uint8_t(data[i] ^ m);
        *masks = uint8_t(m);
        data += n;
        out += n;
        count -= n;
    }
}

void reset(Parser& p, uint8_t* buffer) {
    p.buffer = buffer;
    p.have = 0;
    p.dropped = 0;
    p.bad_crc = 0;
}

namespace {
void drop(Parser& p, uint32_t n) {                      // remove n bytes from the front
    if (n > p.have) n = p.have;
    for (uint32_t i = n; i != p.have; ++i) p.buffer[i - n] = p.buffer[i];
    p.have -= n;
}
// Skip the rejected byte and scan for the next XF before moving anything. Keep a trailing X.
// A bad CRC accounts for the first byte in bad_crc. Only the extra bytes count as dropped.
void resync(Parser& p, bool bad_crc) {
    uint32_t n = 1;
    for (; n < p.have; ++n)
        if (p.buffer[n] == 'X' && (n + 1 == p.have || p.buffer[n + 1] == 'F')) break;
    p.dropped += n - uint32_t(bad_crc);
    if (bad_crc) ++p.bad_crc;
    drop(p, n);
}
bool settle(Parser& p) {
    for (;;) {
        if ((p.have && p.buffer[0] != 'X') || (p.have > 1 && p.buffer[1] != 'F')) {
            resync(p, false);
            continue;
        }
        if (p.have < header_bytes) return false;
        const uint32_t length = get32(p.buffer + 4);
        if (length > max_payload) {
            resync(p, false);
            continue;
        }
        const uint32_t total = header_bytes + length + trailer_bytes;
        if (p.have < total) return false;
        if (get32(p.buffer + total - trailer_bytes) == crc::update(0, p.buffer, total - trailer_bytes)) return true;
        resync(p, true);
    }
}
}

uint32_t room(const Parser& p) {
    if (p.have < header_bytes) return header_bytes - p.have;
    if (p.buffer[0] != 'X' || p.buffer[1] != 'F') return 0;
    const uint32_t length = get32(p.buffer + 4);
    const uint32_t total = header_bytes + length + trailer_bytes;
    return length > max_payload || p.have >= total ? 0 : total - p.have;
}

bool filled(Parser& p, uint32_t n) {
    p.have += n;
    return settle(p);
}

void next(Parser& p) {
    if (p.have >= header_bytes) drop(p, header_bytes + get32(p.buffer + 4) + trailer_bytes);
    else p.have = 0;
}

uint8_t frame_type(const Parser& p) { return p.buffer[2]; }
uint8_t frame_seq(const Parser& p) { return p.buffer[3]; }
uint32_t frame_length(const Parser& p) { return get32(p.buffer + 4); }
const uint8_t* frame_payload(const Parser& p) { return p.buffer + header_bytes; }
}}
