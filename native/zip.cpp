// ZIP32 subset from PKWARE APPNOTE 6.3.10. Original implementation.
#include "zip.hpp"
#include "text.hpp"

namespace xyf_core { namespace zip {
namespace {
U32 word(const Byte* p) { return static_cast<U32>(p[0]) | (static_cast<U32>(p[1]) << 8); }
U32 dword(const Byte* p) { return word(p) | (word(p + 2) << 16); }
bool read(const Reader& reader, U32 offset, Byte* output, U32 count) {
    return offset <= reader.size && count <= reader.size - offset && reader.read(reader.context, offset, output, count);
}
using text::lower;
// A name's character at i as the order of names has it: its end first, then '/', so that a name is followed by itself
// again or by what lies below it. A folder's last '/' is not part of its name.
U32 rank(const Entry& entry, U32 i) {
    const char c = entry.name[i];
    return i >= entry.name_size - (entry.directory ? 1 : 0) ? 0 : c == '/' ? 1 : static_cast<U32>(lower(c));
}
// Below 0, 0 or above 0 as a's name sorts before, equals or sorts after b's; at: their common part.
int compare(const Entry& a, const Entry& b, U32& at) {
    at = 0;
    U32 x = rank(a, 0), y = rank(b, 0);
    while (x && x == y) {
        ++at;
        x = rank(a, at);
        y = rank(b, at);
    }
    return static_cast<int>(x) - static_cast<int>(y);
}
// No name twice, none a file where another has a folder: sorted, such two are neighbours. A Shell sort of the entries'
// numbers, entries[i].data_offset the one at place i (nothing else is in it before locate()).
Status names_apart(Entry* entries, U32 count, Work* work) {
    U32 at = 0, steps = 0;
    for (U32 i = 0; i != count; ++i) entries[i].data_offset = i;
    for (U32 gap = 2047; gap; gap >>= 1) // 2047, 1023 ... 3, 1: never more than count^1.5 steps
        for (U32 i = gap; i < count; ++i) {
            const U32 moved = entries[i].data_offset;
            U32 place = i;
            for (; place >= gap; place -= gap) {
                if (!(++steps & 31u) && !checkpoint(work)) return Status::cancelled;
                const U32 before = entries[place - gap].data_offset;
                if (compare(entries[moved], entries[before], at) >= 0) break;
                entries[place].data_offset = before;
            }
            entries[place].data_offset = moved;
        }
    Status status = Status::ok;
    for (U32 i = 1; i < count && status == Status::ok; ++i) {
        const Entry &before = entries[entries[i - 1].data_offset], &after = entries[entries[i].data_offset];
        if (!compare(before, after, at)) status = Status::duplicate;
        else if (!rank(before, at) && rank(after, at) == 1 && !before.directory) status = Status::layout;
    }
    for (U32 i = 0; i != count; ++i) entries[i].data_offset = 0;
    return status;
}
bool ratio_exceeded(U32 expanded, U32 compressed, U32 ratio) {
    // Saturate at expanded using only word arithmetic. Variable division or
    // 64-bit multiplication could introduce runtime helpers on Blackfin.
    U32 product = 0;
    while (ratio) {
        if (ratio & 1u) {
            if (compressed > expanded - product) return false;
            product += compressed;
        }
        ratio >>= 1;
        if (!ratio) break;
        if (compressed > expanded / 2u) return false;
        compressed <<= 1;
    }
    return product < expanded;
}
bool safe(const char* name, U32 size, bool directory) {
    if (!size || size > 255) return false;
    U32 end = directory ? size - 1 : size, component = 0;
    if (!end) return false;
    for (U32 i = 0; i <= end; ++i) {
        if (i == end || name[i] == '/') {
            U32 length = i - component;
            if (!length || (length == 1 && name[component] == '.') ||
                (length == 2 && name[component] == '.' && name[component + 1] == '.') || name[i - 1] == '.' ||
                name[i - 1] == ' ')
                return false;
            component = i + 1;
        } else {
            unsigned char c = static_cast<unsigned char>(name[i]);
            if (c < 32 || c >= 127 || c == '\\' || c == ':') return false;
        }
    }
    return true;
}
Status extras(const Reader& reader, U32 offset, U32 count, Work* work) {
    Byte header[4];
    while (count) {
        if (!checkpoint(work)) return Status::cancelled;
        if (count < 4 || !read(reader, offset, header, 4)) return Status::layout;
        U32 tag = word(header), size = word(header + 2);
        if (size > count - 4) return Status::layout;
        if (tag == 1 || tag == 0x7075 || tag == 0x6375) return Status::unsupported;
        count -= size + 4;
        offset += size + 4;
    }
    return Status::ok;
}
Status local(const Reader& reader, Entry& entry, U32 directory_offset, Work* work) {
    Byte header[30], name[256];
    if (!read(reader, entry.local_offset, header, 30)) return Status::truncated;
    // Compare the two fields separately so the cold module has no literal
    // with the same value as a boot-ROM address.
    if (word(header) != 0x4b50u || word(header + 2) != 0x0403u) return Status::layout;
    if (word(header + 4) > 20 || word(header + 6) != entry.flags || word(header + 8) != entry.method ||
        word(header + 26) != entry.name_size)
        return Status::layout;
    U32 crc = dword(header + 14), compressed = dword(header + 18), size = dword(header + 22);
    if (entry.flags & 8u) {
        if ((crc && crc != entry.crc32) || (compressed && compressed != entry.compressed_size) ||
            (size && size != entry.size))
            return Status::layout;
    } else if (crc != entry.crc32 || compressed != entry.compressed_size || size != entry.size) return Status::layout;
    U32 name_offset = entry.local_offset + 30, extra_size = word(header + 28);
    if (name_offset > directory_offset || entry.name_size > directory_offset - name_offset) return Status::layout;
    if (!read(reader, name_offset, name, entry.name_size)) return Status::io;
    for (U32 i = 0; i != entry.name_size; ++i)
        if (name[i] != static_cast<Byte>(entry.name[i])) return Status::layout;
    U32 extra_offset = name_offset + entry.name_size;
    if (extra_size > directory_offset - extra_offset) return Status::layout;
    Status status = extras(reader, extra_offset, extra_size, work);
    if (status != Status::ok) return status;
    entry.data_offset = extra_offset + extra_size;
    if (entry.compressed_size > directory_offset - entry.data_offset) return Status::layout;
    entry.local_end = entry.data_offset + entry.compressed_size;
    if (entry.flags & 8u) {
        Byte descriptor[16];
        if (directory_offset - entry.local_end < 12 || !read(reader, entry.local_end, descriptor, 12))
            return Status::truncated;
        U32 shift = 0, length = 12;
        if (dword(descriptor) == 0x08074b50u) {
            if (directory_offset - entry.local_end < 16 || !read(reader, entry.local_end, descriptor, 16))
                return Status::truncated;
            shift = 4;
            length = 16;
        }
        if (dword(descriptor + shift) != entry.crc32 || dword(descriptor + shift + 4) != entry.compressed_size ||
            dword(descriptor + shift + 8) != entry.size)
            return Status::layout;
        entry.local_end += length;
    }
    return Status::ok;
}
void keep(Limits& to, const Limits& from) {
    // Individual stores avoid the target compiler lowering a Limits aggregate
    // copy to an external memcpy call.
    to.entries = from.entries;
    to.member_bytes = from.member_bytes;
    to.total_bytes = from.total_bytes;
    to.archive_bytes = from.archive_bytes;
    to.expansion_ratio = from.expansion_ratio;
}
}

Status list(const Reader& reader, const Limits& limits, Entry* entries, U32 capacity, Listing& listing, Check check,
            Work* work) {
    listing.index = listing.count = 0;
    if (!reader.read || !entries || !limits.entries || !limits.member_bytes || !limits.total_bytes ||
        !limits.archive_bytes || !limits.expansion_ratio)
        return Status::argument;
    if (reader.size < 22) return Status::truncated;
    if (reader.size > limits.archive_bytes) return Status::bounds;
    Byte end[22];
    U32 offset = reader.size - 22, minimum = reader.size > 65557 ? reader.size - 65557 : 0;
    bool found = false;
    for (;;) {
        if (!checkpoint(work)) return Status::cancelled;
        if (!read(reader, offset, end, 22)) return Status::io;
        if (dword(end) == 0x06054b50u && word(end + 20) == reader.size - offset - 22) {
            found = true;
            break;
        }
        if (offset == minimum) break;
        --offset;
    }
    if (!found) return Status::layout;
    if (word(end + 4) || word(end + 6) || word(end + 8) != word(end + 10)) return Status::unsupported;
    U32 count = word(end + 10), directory_size = dword(end + 12), directory_offset = dword(end + 16);
    if (count == 65535 || directory_size == 0xffffffffu || directory_offset == 0xffffffffu) return Status::unsupported;
    if (!count || count > limits.entries) return Status::bounds;
    if (count > capacity) return Status::capacity;
    if (directory_offset > offset || directory_size != offset - directory_offset) return Status::layout;
    listing.reader = reader;
    keep(listing.limits, limits);
    listing.entries = entries;
    listing.offset = offset;
    listing.cursor = listing.directory_offset = directory_offset;
    listing.count = count;
    listing.total = 0;
    listing.check = check;
    return Status::ok;
}
Status list_next(Listing& listing, Work* work) {
    const Reader& reader = listing.reader;
    const Limits& limits = listing.limits;
    Entry* const entries = listing.entries;
    const U32 index = listing.index, offset = listing.offset;
    if (index == listing.count) return Status::argument;
    U32 cursor = listing.cursor, total = listing.total;
    if (!checkpoint(work)) return Status::cancelled;
    Byte header[46];
    if (cursor > offset || offset - cursor < 46 || !read(reader, cursor, header, 46)) return Status::truncated;
    if (dword(header) != 0x02014b50u) return Status::layout;
    Entry& entry = entries[index];
    entry.flags = word(header + 8);
    entry.method = word(header + 10);
    if (word(header + 6) > 20 || (entry.flags & ~0x080eu) || (entry.method != 0 && entry.method != 8) ||
        (!entry.method && (entry.flags & 6u)) || word(header + 34))
        return Status::unsupported;
    entry.crc32 = dword(header + 16);
    entry.compressed_size = dword(header + 20);
    entry.size = dword(header + 24);
    entry.name_size = word(header + 28);
    entry.local_offset = dword(header + 42);
    U32 extra_size = word(header + 30), comment_size = word(header + 32);
    if (entry.size == 0xffffffffu || entry.compressed_size == 0xffffffffu || entry.local_offset == 0xffffffffu)
        return Status::unsupported;
    if (!entry.name_size || entry.name_size > 255) return Status::name;
    U32 variable = entry.name_size + extra_size + comment_size;
    if (variable > offset - cursor - 46) return Status::truncated;
    if (!read(reader, cursor + 46, reinterpret_cast<Byte*>(entry.name), entry.name_size)) return Status::io;
    entry.name[entry.name_size] = 0;
    entry.directory = entry.name[entry.name_size - 1] == '/';
    if (!safe(entry.name, entry.name_size, entry.directory)) return Status::name;
    U32 mode = dword(header + 38) >> 16, kind = mode & 0170000u;
    if ((kind && kind != 0100000u && kind != 0040000u) || (kind == 0040000u && !entry.directory) ||
        (kind == 0100000u && entry.directory))
        return Status::unsupported;
    if (entry.size > limits.member_bytes || entry.size > limits.total_bytes - total) return Status::bounds;
    if (!entry.compressed_size && entry.size) return Status::layout;
    if (entry.compressed_size && ratio_exceeded(entry.size, entry.compressed_size, limits.expansion_ratio))
        return Status::bounds;
    if (!entry.method && entry.compressed_size != entry.size) return Status::layout;
    if (entry.directory && (entry.size || entry.crc32)) return Status::layout;
    total += entry.size;
    const Status status = extras(reader, cursor + 46 + entry.name_size, extra_size, work);
    if (status != Status::ok) return status;
    entry.data_offset = entry.local_end = 0; // (locate's)
    cursor += 46 + variable;
    listing.cursor = cursor;
    listing.total = total;
    ++listing.index;
    return Status::ok;
}
Status list_end(const Listing& listing, Archive& archive, Work* work) {
    const Reader& reader = listing.reader;
    Entry* const entries = listing.entries;
    const bool whole = listing.check == Check::whole;
    archive.entries = 0;
    archive.count = 0;
    archive.total_bytes = 0;
    archive.directory_offset = 0;
    if (listing.index != listing.count) return Status::argument;
    const U32 count = listing.count, offset = listing.offset, directory_offset = listing.directory_offset;
    const U32 cursor = listing.cursor, total = listing.total;
    U32 local_bytes = 0;
    if (listing.check != Check::directory) {
        const Status status = names_apart(entries, count, work);
        if (status != Status::ok) return status;
    }
    if (cursor != offset) return Status::layout;
    bool ascending = true; // every entry so far after the one before it: then none overlap, unchecked pairwise
    for (U32 index = 0; whole && index != count; ++index) {
        if (!checkpoint(work)) return Status::cancelled;
        Entry& entry = entries[index];
        const Status status = local(reader, entry, directory_offset, work);
        if (status != Status::ok) return status;
        if (entry.local_offset >= entry.local_end) return Status::layout;
        U32 span = entry.local_end - entry.local_offset;
        if (span > directory_offset - local_bytes) return Status::layout;
        local_bytes += span;
        ascending = ascending && (!index || entry.local_offset >= entries[index - 1].local_end);
        for (U32 previous = 0; !ascending && previous != index; ++previous) {
            if ((previous & 31u) == 31u && !checkpoint(work)) return Status::cancelled;
            const Entry& other = entries[previous];
            if (entry.local_offset < other.local_end && other.local_offset < entry.local_end) return Status::layout;
        }
    }
    if (whole && local_bytes != directory_offset) return Status::layout;
    if (!checkpoint(work)) return Status::cancelled;
    archive.reader = reader;
    keep(archive.limits, listing.limits);
    archive.entries = entries;
    archive.count = count;
    archive.total_bytes = total;
    archive.directory_offset = directory_offset;
    return Status::ok;
}

static Status open_checked(const Reader& reader, const Limits& limits, Entry* entries, U32 capacity, Archive& archive,
                           Check check, Work* work) {
    archive.entries = 0;
    archive.count = 0;
    Listing listing;
    // The directory first, then (list_end) the local headers: a reader with a read-ahead cache (the pack import's)
    // reads each part in order instead of jumping between them for every entry.
    Status status = list(reader, limits, entries, capacity, listing, check, work);
    while (status == Status::ok && listing.index != listing.count) status = list_next(listing, work);
    if (status == Status::ok) status = list_end(listing, archive, work);
    return cancelled(work) ? Status::cancelled : status;
}
Status open(const Reader& reader, const Limits& limits, Entry* entries, U32 capacity, Archive& archive, Work* work) {
    return open_checked(reader, limits, entries, capacity, archive, Check::whole, work);
}
Status open_index(const Reader& reader, const Limits& limits, Entry* entries, U32 capacity, Archive& archive,
                  Work* work) {
    return open_checked(reader, limits, entries, capacity, archive, Check::names, work);
}
Status locate(const Archive& archive, Entry& entry, Work* work) {
    if (entry.local_end) return Status::ok;
    const Status status = local(archive.reader, entry, archive.directory_offset, work);
    return cancelled(work) ? Status::cancelled : status;
}

Status extract(const Archive& archive, U32 index, InflateWorkspace& workspace, const Sink& sink, Extraction& result,
               Work* work) {
    result = Extraction{0, 0, 0};
    if (!archive.entries || index >= archive.count) return Status::argument;
    const Entry& entry = archive.entries[index];
    if (entry.directory) return Status::argument;
    if (entry.size > archive.limits.member_bytes || entry.data_offset > archive.directory_offset ||
        entry.compressed_size > archive.directory_offset - entry.data_offset)
        return Status::bounds;
    Extraction extracted = {0, 0, 0};
    if (entry.method == 8) {
        Status status = inflate_raw(archive.reader, entry.data_offset, entry.compressed_size, entry.size, workspace,
                                    sink, extracted, work);
        if (status != Status::ok) return status;
    } else if (entry.method == 0) {
        if (entry.compressed_size != entry.size) return Status::layout;
        U32 offset = 0, running = 0xffffffffu;
        while (offset < entry.size) {
            U32 chunk = entry.size - offset;
            if (chunk > output_piece) chunk = output_piece;
            // As with DEFLATE, leave the previous piece intact while filling this one.
            Byte* const piece = workspace.window + offset % sizeof(workspace.window);
            for (U32 copied = 0; copied < chunk;) {
                if (!checkpoint(work)) return Status::cancelled;
                U32 count = chunk - copied;
                if (work && count > sizeof(workspace.input)) count = sizeof(workspace.input);
                Byte* out = piece + copied;
                if (!read(archive.reader, entry.data_offset + offset + copied, out, count))
                    return cancelled(work) ? Status::cancelled : Status::io;
                running = crc32_update(running, out, count);
                copied += count;
            }
            if (!checkpoint(work)) return Status::cancelled;
            if (sink.write && !write_to_sink(sink, piece, chunk)) return Status::sink;
            offset += chunk;
        }
        if (!checkpoint(work)) return Status::cancelled;
        extracted = Extraction{entry.size, running ^ 0xffffffffu, entry.compressed_size};
    } else return Status::unsupported;
    if (extracted.crc32 != entry.crc32) return Status::checksum;
    result = extracted;
    return Status::ok;
}
}}
