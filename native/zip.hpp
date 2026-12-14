#ifndef XYF_ZIP_HPP
#define XYF_ZIP_HPP
#include "inflate.hpp"

namespace xyf_core { namespace zip {
struct Limits {
    U32 entries, member_bytes, total_bytes, archive_bytes, expansion_ratio;
    Limits()
        : entries(4096), member_bytes(64u * 1024u * 1024u), total_bytes(256u * 1024u * 1024u),
          archive_bytes(256u * 1024u * 1024u), expansion_ratio(1024) {}
};
// ZIP32 names use a deliberately narrow portable ASCII subset (max255 bytes).
// Both known official packages fit it; Unicode/ZIP64/encryption are unsupported.
struct Entry {
    char name[256];
    U32 name_size, local_offset, data_offset, compressed_size, size, crc32;
    U32 method, flags, local_end;
    bool directory;
};
struct Archive {
    Reader reader;
    Limits limits;
    const Entry* entries;
    U32 count, total_bytes, directory_offset;
};
// No extraction or writes. The entry table is caller-owned, must remain
// immutable and must outlive Archive. Source bytes must also remain immutable.
// Pass the source's Work, if any, to propagate cancellation from a reader.
Status open(const Reader& reader, const Limits& limits, Entry* entries, U32 capacity, Archive& archive,
            Work* work = nullptr);
// #425: open in steps, one directory entry per list_next (a caller's loop can stop between them): list, then
// list_next until index == count, then list_end. whole: as open; else the directory alone (each entry's checks, none
// between entries, no local headers): what an archive holds (the Content page's peek), never an archive to unpack
// whole: an entry's data is found by locate() (its local header) before extract.
struct Listing {
    Reader reader;
    Limits limits;
    Entry* entries;
    U32 offset, cursor, directory_offset, index, count, total;
    bool whole;
};
Status list(const Reader& reader, const Limits& limits, Entry* entries, U32 capacity, Listing& listing, bool whole,
            Work* work = nullptr);
Status list_next(Listing& listing, Work* work = nullptr);
Status list_end(const Listing& listing, Archive& archive, Work* work = nullptr);
Status locate(const Archive& archive, Entry& entry, Work* work = nullptr);
// Extracts a single indexed member to a caller sink, or validates with null sink.
// On any failure all sink output is provisional and must be discarded.
// Pass the source's Work, if any, as in open().
Status extract(const Archive& archive, U32 index, InflateWorkspace& workspace, const Sink& sink, Extraction& result,
               Work* work = nullptr);
}}
#endif
