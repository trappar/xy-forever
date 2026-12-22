#ifndef XYF_MANAGED_ASSET_HPP
#define XYF_MANAGED_ASSET_HPP
#include "link/managed_blob_link.hpp"
#include "content/blob.hpp"

// Prepare an alias of the manifest's blob. A previously verified, sealed blob and its kept name
// identify the same filesystem object. If that association is missing (legacy entry or replacement),
// verify the bytes before admitting a new association. One scratch alias and one copy at most.
// A blob that is not there (or not sealed) is made in one pass: B reads the source, hashes it and writes the sealed
// file itself; its stored bytes are read back and hashed before it takes the blob's name. A blob that reads with
// the wrong size or bytes is made again so from the kept file: only a verified copy ever replaces one.
namespace xyf { namespace managed_asset {
namespace ml = xy_forever::managed_blob_link;
struct File {
    uint32_t device, inode, size;
    bool sealed; // no write bits: a blob, or a name linked to one
    bool blob;   // mode exactly 0444, as a blob is stored
};
static inline bool same_file(const File& a, const File& b) {
    return a.inode && a.inode == b.inode && a.device == b.device && a.size == b.size;
}
// The one rule for "this blob is held" (path: blob_path of its SHA-256): a regular file of mode 0444 and its size. Every
// writer hashes a blob's bytes before it gets that name, and seals it; the bytes are not read again here (the stock
// recovery check does that). 1 held, 0 not, -1 unknown (the request failed).
template<class Io> static int held(Io& io, const char* path, uint32_t size) {
    File file;
    const int absent = io.stat_asset(path, file);
    return absent < 0 ? -1 : !absent && file.blob && file.size == size;
}
// source: what was to be copied cannot be read or has other bytes; nothing but scratch was written.
enum Result : int { more = 0, ready = 1, storage = -1, damaged = -2, source = -3 };
enum Stage : uint32_t {
    stat_kept,
    clear_alias,
    stage_alias,
    stat_alias,
    clear_seal,
    open_source,
    create_seal,
    copy_read,
    copy_write,
    close_seal,
    close_source,
    open_check,
    read_check,
    close_check,
    publish_seal
};
struct Asset {
    blob::Copy copy;
    char alias[240], seal[240];
    const uint8_t* hex;
    File kept, staged;
    Stage stage;
    bool verified, sealing, bound;
    bool replace;   // make the blob from the source even if its name is taken: a bad or unsealed one
    bool from_blob; // the source is the unsealed blob itself
    bool bad;       // a blob with wrong bytes has the name: it goes just before the new one takes it
    bool writing;   // the sealed file is open on A
};

static inline bool begin(Asset& a, const char* kept, const uint8_t* hex, bool replace = false, bool bad = false) {
    a.hex = hex;
    a.replace = replace;
    a.bad = bad;
    a.writing = a.from_blob = false;
    a.stage = stat_kept;
    a.verified = a.sealing = a.bound = false;
    a.copy.input = a.copy.output = -1;
    a.alias[0] = a.seal[0] = a.copy.temporary[0] = 0;
    return blob::path(a.copy.source, kept, "");
}

// The blob found has the wrong size or bytes: made again from the kept file, unless that is the same file.
static inline Result remake(Asset& a) {
    if (a.replace || a.verified || a.bound) return damaged;
    a.replace = a.bad = true;
    a.from_blob = false;
    a.stage = clear_alias; // the alias is a link to the bad one
    return more;
}

template<class Io> static Result step(Asset& a, Io& io) {
    auto& c = a.copy;
    switch (a.stage) {
    case stat_kept: {
        if (io.stat_asset(c.source, a.kept) != 0) return storage;
        uint8_t digest[32];
        for (uint32_t i = 0; i != 32; ++i) {
            const uint8_t hi = a.hex[2 * i], lo = a.hex[2 * i + 1];
            digest[i] = uint8_t((hi <= '9' ? hi - '0' : hi - 'a' + 10) << 4 | (lo <= '9' ? lo - '0' : lo - 'a' + 10));
        }
        if (!blob::begin(c, c.source, "", digest)) return storage;
        ml::temporary(a.alias, a.kept.size);
        ml::temporary(a.seal, a.kept.size, true);
        a.stage = clear_alias;
        return more;
    }
    case clear_alias:
        if (io.unlink(a.alias) < 0) return storage;
        if (a.replace && io.mkdir(blob::root) < 0) return storage;
        a.stage = a.replace ? clear_seal : stage_alias;
        return more;
    case stage_alias: {
        const int r = io.stage_blob_link(a.alias, a.hex);
        if (r < 0 || (r && a.verified)) return storage;
        if (r == 1 && io.mkdir(blob::root) < 0) return storage;
        a.from_blob = r == 2;
        a.stage = r == 0 ? stat_alias : clear_seal;
        return more;
    }
    case stat_alias:
        if (io.stat_asset(a.alias, a.staged) != 0) return storage;
        if (a.staged.size != a.kept.size) return remake(a);
        a.bound = same_file(a.kept, a.staged);
        if (a.bound || a.verified) return ready;
        a.stage = open_check;
        return more;
    case clear_seal:
        if (io.unlink(a.seal) < 0) return storage;
        a.stage = open_source;
        return more;
    case open_source: // before the sealed file: A takes only its reads while that is open
        c.input = io.open(a.from_blob ? c.target : c.source, false);
        if (c.input < 0) return io.lost() ? storage : source;
        c.hash.reset();
        a.stage = create_seal;
        return more;
    case create_seal:
        if (io.create_blob(a.seal)) return storage;
        a.writing = true;
        a.stage = copy_read;
        return more;
    case copy_read: {
        const int n = io.read_hash(c.input, c.hash, c.buffer, sizeof(c.buffer));
        if (n < 0 || n > int(sizeof(c.buffer))) return io.lost() ? storage : source;
        c.count = uint32_t(n);
        c.written = 0;
        a.stage = n ? copy_write : close_seal;
        return more;
    }
    case copy_write: {
        const uint32_t left = c.count - c.written, want = left < blob::write_piece ? left : blob::write_piece;
        if (io.put_blob(c.buffer + c.written, want)) return storage;
        c.written += want;
        if (c.written == c.count) a.stage = copy_read;
        return more;
    }
    case close_seal:
        a.writing = false;
        if (io.close_blob()) return storage;
        a.stage = close_source;
        return more;
    case close_source: {
        const int r = io.close(c.input);
        c.input = -1;
        if (r) return storage;
        if (!blob::matches(c)) return a.from_blob ? remake(a) : source;
        a.sealing = true;
        a.stage = open_check;
        return more;
    }
    case open_check:
        c.input = io.open(a.sealing ? a.seal : a.alias, false);
        if (c.input < 0) return storage;
        c.hash.reset();
        a.stage = read_check;
        return more;
    case read_check: {
        const int n = io.read_hash(c.input, c.hash);
        if (n) return n < 0 ? storage : more;
        a.stage = close_check;
        return more;
    }
    case close_check: {
        const int r = io.close(c.input);
        c.input = -1;
        if (r) return storage;
        if (!blob::matches(c)) return a.sealing ? damaged : remake(a);
        if (!a.sealing) return ready;
        a.stage = publish_seal;
        return more;
    }
    case publish_seal:
        // Unlinked first, a bad blob's other live names keep their file. In a rename over it, yaffs loses them if the
        // power is cut before its own unlink. A blob that was the source may be the only copy: renamed over.
        if (a.bad && io.unlink(c.target) < 0) return storage;
        if (io.publish_blob_link(a.seal, c.target) < 0) return storage;
        a.verified = true;
        a.stage = stage_alias;
        return more;
    }
    return storage;
}

template<class Io> static void abandon(Asset& a, Io& io) {
    if (a.writing && !io.lost()) io.close_blob(); // first: A refuses other files' changes while it is open
    a.writing = false;
    blob::abandon(a.copy, io);
    if (io.lost()) return;
    if (a.alias[0]) io.unlink(a.alias);
    if (a.seal[0]) io.unlink(a.seal);
}
}}
#endif
