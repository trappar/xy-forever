// Original bounded decoder implementing RFC 1951 (https://www.rfc-editor.org/rfc/rfc1951).
// No source is copied from zlib, puff, miniz or another implementation.
#include "inflate.hpp"
#include "../target/platform/crc32.hpp"

namespace xyf_core { namespace zip {
namespace {
// the root tables' bits (Huffman::table): the longest code is 15 bits, so a second table needs at most
// 15 - root bits, which fit an entry's three (the code-length code's longest is 7).
const U32 literal_root = 10, distance_root = 8, code_root = 7;
// the input run() needs buffered to start a symbol: its worst case, and what it reads ahead
const U32 fast_input = 12;
struct Bits {
    const Reader& reader;
    InflateWorkspace& workspace;
    Work* work;
    U32 start, size, consumed, buffered, cursor, value, count;
    Status status;
    Bits(const Reader& r, InflateWorkspace& w, U32 offset, U32 length, Work* service)
        : reader(r), workspace(w), work(service), start(offset), size(length), consumed(0), buffered(0), cursor(0),
          value(0), count(0), status(Status::ok) {}
    // the input buffer's unread bytes moved to its start, then filled behind them from the reader, to a 16-byte
    // boundary of the input where it can (an AES reader then decrypts no block twice); what is read lands word
    // aligned, for the reader's sake. False with status set.
    bool refill() {
        if (!checkpoint(work)) {
            status = Status::cancelled;
            return false;
        }
        const U32 kept = buffered - cursor, at = start + consumed + kept, head = (kept + 3u) & ~3u;
        Byte held[fast_input];                             // fewer are ever left (fast)
        for (U32 i = 0; i != kept; ++i) held[i] = workspace.input[cursor + i];
        cursor = head - kept;
        for (U32 i = 0; i != kept; ++i) workspace.input[cursor + i] = held[i];
        U32 more = size - consumed - kept;
        if (more > sizeof(workspace.input) - head) {
            more = sizeof(workspace.input) - head;
            if (more > ((at + more) & 15u)) more -= (at + more) & 15u;
        }
        buffered = head + more;
        if (more && !reader.read(reader.context, at, workspace.input + head, more)) {
            status = cancelled(work) ? Status::cancelled : Status::io;
            return false;
        }
        return true;
    }
    // One more input byte into value (count < 25), refilling the input buffer; false with status set.
    bool load() {
        if (consumed == size) {
            status = Status::truncated;
            return false;
        }
        if (cursor == buffered && !refill()) return false;
        value |= static_cast<U32>(workspace.input[cursor++]) << count;
        ++consumed;
        count += 8;
        return true;
    }
    // an odd cursor made even: a buffered byte put back, or else one more loaded
    bool even() {
        if (count < 8) return load();
        count -= 8;
        workspace.input[--cursor] = static_cast<Byte>(value >> count);
        value &= (1u << count) - 1u;
        --consumed;
        return true;
    }
    bool take(U32 n, U32& result) {
        while (count < n)
            if (!load()) return false;
        result = value & ((1u << n) - 1u);
        value >>= n;
        count -= n;
        return true;
    }
    // at least n (<= 16) bits buffered when the input has them; false only for a read failure or a cancel.
    // Bytes buffered ahead of what was taken are not consumed: used() leaves them out.
    bool fill(U32 n) {
        while (count < n && consumed != size)
            if (!load()) return false;
        return true;
    }
    U32 used() const { return consumed - (count >> 3); }
    void align() {                                         // the rest of the current byte dropped
        value >>= count & 7u;
        count &= ~7u;
    }
};

typedef U32 __attribute__((may_alias)) Pair;               // two table entries
// A tree's lengths checked, its symbols sorted by code, then its look-up tables (Huffman::table). root: the root
// table's bits; codes up to that long take one look-up, longer ones a second (a table per root entry they share, as
// large as the longest of them needs).
// Codes in order: by length, then by symbol. A code's bits arrive first bit first, so its table index is the code
// reversed, and the next code is one more, counted from the top bit down. One bit longer appends a zero to the code: a
// zero on top of the index, which stays. The root table grows with the length the same way: a copy of it follows it,
// so each code is stored once, not at every index that ends in it.
bool build(Huffman& tree, const Byte* lengths, U32 symbols, bool allow_empty, bool require_complete, U32 root) {
    for (U32 i = 0; i != 16; ++i) tree.count[i] = 0;
    U32 seen = 0;
    for (U32 i = 0; i != symbols; ++i) {
        const U32 length = lengths[i];
        seen |= length;
        ++tree.count[length & 15u];
    }
    if (seen > 15) return false;
    const U32 used = symbols - tree.count[0], root_size = 1u << root;
    tree.count[0] = 0;
    tree.first[0] = tree.offset[0] = 0;
    tree.root = root;
    if (!used) {
        for (U32 i = 0; i != root_size; ++i) tree.table[i] = table_none;
        return allow_empty;
    }
    int remaining = 1;
    U32 next[16], offset = 0;
    for (U32 length = 1; length != 16; ++length) {
        remaining = remaining * 2 - static_cast<int>(tree.count[length]);
        if (remaining < 0) return false;
        tree.first[length] = (tree.first[length - 1] + tree.count[length - 1]) << 1;
        tree.offset[length] = next[length] = offset;
        offset += tree.count[length];
    }
    // incomplete: one code of one bit alone
    if (remaining && (require_complete || used != 1 || tree.count[1] != 1)) return false;
    for (U32 i = 0; i != symbols; ++i) {
        const U32 length = lengths[i];
        if (length) tree.symbols[next[length]++] = static_cast<unsigned short>(i);
    }

    unsigned short* const table = tree.table;
    const unsigned short* symbol = tree.symbols;
    U32 index = 0, size = 1, free = root_size; // size: the root table's so far; free: the next second one's
    U32 shared = root_size, start = 0, bits = 0; // the root entry of the last second table, and the table
    table[0] = table_none;
    for (U32 length = 1; length != 16; ++length) {
        if (length <= root) { // two entries at a time once there are two
            if (size == 1) table[1] = table[0];
            else
                for (U32 i = 0; i != size; i += 2)
                    *reinterpret_cast<Pair*>(table + size + i) = *reinterpret_cast<const Pair*>(table + i);
            size <<= 1;
        }
        const U32 top = 1u << (length - 1);
        for (U32 left = tree.count[length]; left; --left) {
            const unsigned short entry = static_cast<unsigned short>(*symbol++ << 4 | length);
            if (length <= root) table[index] = entry;
            else {
                if ((index & (root_size - 1u)) != shared) { // the first and shortest of the codes that share it
                    shared = index & (root_size - 1u);
                    bits = length - root;
                    // The codes from here on fill it, in order: longer until they do (the tree is complete).
                    for (U32 codes = left; codes < 1u << bits && root + bits < 15;) {
                        ++bits;
                        codes = codes * 2 + tree.count[root + bits];
                    }
                    start = 0;
                    if (1u << bits <= table_entries - free) { // else no room: the careful decoder takes these codes
                        start = free;
                        free += 1u << bits;
                        table[shared] = static_cast<unsigned short>(table_link | start << 3 | bits);
                    }
                }
                if (start)
                    for (U32 at = index >> root; at < 1u << bits; at += 1u << (length - root))
                        table[start + at] = entry;
            }
            U32 bit = top;
            while (index & bit) {
                index ^= bit;
                bit >>= 1;
            }
            index |= bit;
        }
    }
    return true;
}

// The table entry for the next input bits, or 0 (also when fewer bits are buffered than the look-up needs).
U32 look_up(const Huffman& tree, U32 value, U32 count) {
    if (count < tree.root) return 0;
    U32 entry = tree.table[value & ((1u << tree.root) - 1u)];
    if (entry & table_link && entry != table_none) {
        const U32 bits = entry & 7u;
        if (count < tree.root + bits) return 0;
        entry = tree.table[(entry >> 3 & 0xfffu) + (value >> tree.root & ((1u << bits) - 1u))];
    }
    return entry == table_none ? 0 : entry;
}

bool symbol(Bits& bits, const Huffman& tree, U32& result) {
    if (!bits.fill(15)) return false;
    const U32 entry = look_up(tree, bits.value, bits.count);
    if (entry) { // a code in one or two look-ups
        bits.value >>= entry & 15u;
        bits.count -= entry & 15u;
        result = entry >> 4;
        return true;
    }
    U32 code = 0;
    for (U32 length = 1; length != 16; ++length) {
        U32 bit;
        if (!bits.take(1, bit)) return false;
        code = (code << 1) | bit;
        if (code >= tree.first[length] && code - tree.first[length] < tree.count[length]) {
            result = tree.symbols[tree.offset[length] + code - tree.first[length]];
            return true;
        }
    }
    bits.status = Status::deflate;
    return false;
}

struct Output {
    InflateWorkspace& workspace;
    const Sink& sink;
    Work* work;
    U32 expected, produced, crc;
    Status status;
    Output(InflateWorkspace& w, const Sink& s, U32 size, Work* service)
        : workspace(w), sink(s), work(service), expected(size), produced(0), crc(0xffffffffu), status(Status::ok) {}
    bool flush(U32 count) {
        if (!checkpoint(work)) {
            status = Status::cancelled;
            return false;
        }
        const Byte* const piece = workspace.window + ((produced - count) & 32767u);
        crc = crc32_update(crc, piece, count);
        if (count && sink.write && !write_to_sink(sink, piece, count)) {
            status = Status::sink;
            return false;
        }
        return true;
    }
    bool byte(Byte value) {
        if (produced == expected) {
            status = Status::bounds;
            return false;
        }
        workspace.window[produced & 32767u] = value;
        ++produced;
        return (produced % output_piece) || flush(output_piece);
    }
    bool finish() {
        if (produced != expected) {
            status = Status::bounds;
            return false;
        }
        return flush(produced % output_piece);
    }
};

bool fixed(InflateWorkspace& workspace) {
    for (U32 i = 0; i != 288; ++i)
        workspace.lengths[i] = static_cast<Byte>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
    if (!build(workspace.literal, workspace.lengths, 288, false, true, literal_root)) return false;
    for (U32 i = 0; i != 32; ++i) workspace.lengths[i] = 5;
    return build(workspace.distance, workspace.lengths, 32, false, true, distance_root);
}

bool dynamic(Bits& bits, InflateWorkspace& workspace) {
    U32 literals, distances, codes;
    if (!bits.take(5, literals) || !bits.take(5, distances) || !bits.take(4, codes)) return false;
    literals += 257;
    ++distances;
    codes += 4;
    if (literals > 286) {
        bits.status = Status::deflate;
        return false;
    }
    static const Byte order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    for (U32 i = 0; i != 19; ++i) workspace.lengths[i] = 0;
    for (U32 i = 0; i != codes; ++i) {
        U32 length;
        if (!bits.take(3, length)) return false;
        workspace.lengths[order[i]] = static_cast<Byte>(length);
    }
    if (!build(workspace.code, workspace.lengths, 19, false, true, code_root)) {
        bits.status = Status::deflate;
        return false;
    }
    U32 total = literals + distances, index = 0;
    while (index < total) {
        U32 code;
        if (!symbol(bits, workspace.code, code)) return false;
        if (code < 16) workspace.lengths[index++] = static_cast<Byte>(code);
        else {
            U32 count, value = 0;
            if (code == 16) {
                if (!index) {
                    bits.status = Status::deflate;
                    return false;
                }
                value = workspace.lengths[index - 1];
                if (!bits.take(2, count)) return false;
                count += 3;
            } else if (code == 17) {
                if (!bits.take(3, count)) return false;
                count += 3;
            } else if (code == 18) {
                if (!bits.take(7, count)) return false;
                count += 11;
            } else {
                bits.status = Status::deflate;
                return false;
            }
            if (count > total - index) {
                bits.status = Status::deflate;
                return false;
            }
            while (count--) workspace.lengths[index++] = static_cast<Byte>(value);
        }
    }
    if (!workspace.lengths[256] || !build(workspace.literal, workspace.lengths, literals, false, false, literal_root) ||
        !build(workspace.distance, workspace.lengths + literals, distances, true, false, distance_root)) {
        bits.status = Status::deflate;
        return false;
    }
    return true;
}

const unsigned short length_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const Byte length_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
// The first four distance codes each encode one distance. Later pairs encode two equally sized ranges, doubling on
// every pair: a code's extra bits, and the distance before them (computed, not a table).
const Byte distance_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
U32 distance_base(U32 code, U32 shift) { return code < 4 ? code + 1 : ((2 + (code & 1u)) << shift) + 1; }

// A match's distance, then its bytes, the careful way.
bool match(Bits& bits, Output& output, const InflateWorkspace& workspace, U32 length) {
    U32 code, extra;
    if (!symbol(bits, workspace.distance, code)) return false;
    if (code > 29) {
        bits.status = Status::deflate;
        return false;
    }
    if (!bits.take(distance_extra[code], extra)) return false;
    const U32 distance = distance_base(code, distance_extra[code]) + extra;
    if (distance > output.produced || length > output.expected - output.produced) {
        bits.status = Status::bounds;
        return false;
    }
    for (U32 i = 0; i != length; ++i) {
        Byte value = workspace.window[(output.produced - distance) & 32767u];
        if (!output.byte(value)) return false;
    }
    return true;
}

// Whole symbols with no call per bit or per byte, while the input buffer holds fast_input bytes and the window has
// room. Run's state, in and out of run() (inflate_blackfin.s knows its layout).
struct Run {
    U32 value, count, history; // history: the bytes produced before window[0]
    const Byte *in, *in_last; // in: halfword aligned
    Byte *out, *end; // end: the window's last byte, or the member's end
    Byte* window;
    const unsigned short *literals, *distances;
    // careful: nothing is taken of the next symbol: one the tables leave out, an error, or one that meets the end.
    // compressed() decodes it, so an error is found and named in one place.
    enum Next { input_low, block_end, careful } next;
};
#if defined(__ADSPBLACKFIN__) // the Blackfin compiler (host builds may define __bfin__)
}
extern "C" void xyf_inflate_run(Run* r); // inflate_blackfin.s
namespace {
inline void run(Run& r) { xyf_inflate_run(&r); }
#else
void refill16(Run& r) {
    if (r.count >= 16) return;
    r.value |= (static_cast<U32>(r.in[0]) | static_cast<U32>(r.in[1]) << 8) << r.count;
    r.in += 2;
    r.count += 16;
}
U32 take(Run& r, U32 n) {
    const U32 result = r.value & ((1u << n) - 1u);
    r.value >>= n;
    r.count -= n;
    return result;
}
U32 entry(const Run& r, const unsigned short* table, U32 root) {
    const U32 found = table[r.value & ((1u << root) - 1u)];
    if (found < table_link || found == table_none) return found;
    return table[(found >> 3 & 0xfffu) + (r.value >> root & ((1u << (found & 7u)) - 1u))];
}
// one symbol; false: r.next says why not
bool step(Run& r) {
    r.next = Run::careful;
    refill16(r);
    U32 found = entry(r, r.literals, literal_root);
    if (found == table_none || (found >> 4 < 256 && r.out == r.end)) return false;
    take(r, found & 15u);
    const U32 symbol = found >> 4;
    if (symbol < 256) {
        *r.out++ = static_cast<Byte>(symbol);
        return true;
    }
    if (symbol == 256) {
        r.next = Run::block_end;
        return false;
    }
    if (symbol > 285) return false;
    refill16(r);
    const U32 length = length_base[symbol - 257] + take(r, length_extra[symbol - 257]);
    refill16(r);
    found = entry(r, r.distances, distance_root);
    if (found == table_none || found >> 4 > 29) return false;
    take(r, found & 15u);
    refill16(r);
    const U32 shift = distance_extra[found >> 4], distance = distance_base(found >> 4, shift) + take(r, shift);
    const U32 at = static_cast<U32>(r.out - r.window);
    if (length > static_cast<U32>(r.end - r.out) || distance > r.history + at) return false;
    if (distance > at && length > distance - at) return false; // it wraps around the window's end
    const Byte* const from = r.window + ((at - distance) & 32767u);
    for (U32 i = 0; i != length; ++i) *r.out++ = from[i];
    return true;
}
void run(Run& r) {
    while (r.in <= r.in_last) {
        const Run before = r;
        if (step(r)) continue;
        if (r.next == Run::careful) {
            r = before;
            r.next = Run::careful;
        }
        return;
    }
    r.next = Run::input_low;
}
#endif

// 1: the block's end; -1: an error (bits.status set); 0: compressed() takes the next symbol.
int fast(Bits& bits, Output& output, InflateWorkspace& workspace) {
    Run r;
    r.window = workspace.window;
    r.literals = workspace.literal.table;
    r.distances = workspace.distance.table;
    for (;;) {
        if (bits.buffered - bits.cursor <= fast_input) { // <=: one byte may go to the alignment
            if (bits.consumed + (bits.buffered - bits.cursor) == bits.size) return 0; // the input's end
            if (!bits.refill()) return -1;
            if (bits.buffered - bits.cursor <= fast_input) return 0;
        }
        if ((bits.cursor & 1u) && !bits.even()) return -1;
        // Leave the last byte of each piece to Output::byte so a match crossing it flushes exactly once.
        const U32 at = output.produced & 32767u, room = output.expected - output.produced;
        r.value = bits.value;
        r.count = bits.count;
        r.history = output.produced - at;
        r.in = workspace.input + bits.cursor;
        r.in_last = workspace.input + (bits.buffered - fast_input);
        r.out = workspace.window + at;
        const U32 last = at | (output_piece - 1);
        r.end = workspace.window + (room < last - at ? at + room : last);
        run(r);
        const U32 taken = static_cast<U32>(r.in - (workspace.input + bits.cursor));
        bits.value = r.value;
        bits.count = r.count;
        bits.cursor += taken;
        bits.consumed += taken;
        output.produced += static_cast<U32>(r.out - (workspace.window + at));
        if (r.next != Run::input_low) return r.next == Run::block_end;
    }
}

bool compressed(Bits& bits, Output& output, InflateWorkspace& workspace) {
    for (;;) {
        const int quick = fast(bits, output, workspace);
        if (quick) return quick > 0;
        U32 code;
        if (!symbol(bits, workspace.literal, code)) return false;
        if (code < 256) {
            if (!output.byte(static_cast<Byte>(code))) return false;
            continue;
        }
        if (code == 256) return true;
        if (code > 285) {
            bits.status = Status::deflate;
            return false;
        }
        U32 extra, length_index = code - 257;
        if (!bits.take(length_extra[length_index], extra)) return false;
        if (!match(bits, output, workspace, length_base[length_index] + extra)) return false;
    }
}
}

// Running (pre-inverted) CRC-32 state, over target/platform/crc32's table (the one copy in the image).
U32 crc32_update(U32 running, const Byte* data, U32 count) { return ~xyf::crc::update(~running, data, count); }

Status inflate_raw(const Reader& reader, U32 offset, U32 compressed_size, U32 expected_size,
                   InflateWorkspace& workspace, const Sink& sink, Extraction& result, Work* work) {
    result = Extraction{0, 0, 0};
    if (!reader.read) return Status::argument;
    if (offset > reader.size || compressed_size > reader.size - offset) return Status::bounds;
    if (!checkpoint(work)) return Status::cancelled;
    Bits bits(reader, workspace, offset, compressed_size, work);
    Output output(workspace, sink, expected_size, work);
    U32 final = 0;
    while (!final) {
        if (!checkpoint(work)) return Status::cancelled;
        U32 kind;
        if (!bits.take(1, final) || !bits.take(2, kind)) return bits.status;
        if (!kind) {
            bits.align();
            U32 length, complement;
            if (!bits.take(16, length) || !bits.take(16, complement)) return bits.status;
            if ((length ^ complement) != 65535u) return Status::deflate;
            if (length > expected_size - output.produced) return Status::bounds;
            for (U32 i = 0; i != length; ++i) {
                U32 byte;
                if (!bits.take(8, byte)) return bits.status;
                if (!output.byte(static_cast<Byte>(byte))) return output.status;
            }
        } else if (kind == 3) return Status::deflate;
        else {
            if (kind == 1) {
                if (!fixed(workspace)) return Status::deflate;
            } else if (!dynamic(bits, workspace)) return bits.status;
            if (!compressed(bits, output, workspace)) return bits.status != Status::ok ? bits.status : output.status;
        }
    }
    if (bits.used() != compressed_size) return Status::deflate;
    if (!output.finish()) return output.status;
    if (!checkpoint(work)) return Status::cancelled;
    result = Extraction{output.produced, output.crc ^ 0xffffffffu, bits.used()};
    return Status::ok;
}

const char* status_name(Status status) {
    switch (status) {
    case Status::ok: return "ok";
    case Status::argument: return "argument";
    case Status::io: return "io";
    case Status::truncated: return "truncated";
    case Status::unsupported: return "unsupported";
    case Status::layout: return "layout";
    case Status::name: return "name";
    case Status::duplicate: return "duplicate";
    case Status::bounds: return "bounds";
    case Status::capacity: return "capacity";
    case Status::deflate: return "deflate";
    case Status::checksum: return "checksum";
    case Status::sink: return "sink";
    case Status::cancelled: return "cancelled";
    }
    return "unknown";
}
}}
