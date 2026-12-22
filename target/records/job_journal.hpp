#ifndef XYF_JOB_JOURNAL_HPP
#define XYF_JOB_JOURNAL_HPP
#include "records/store.hpp"
#include "../../native/shared_const.hpp"
#include "records/package_record.hpp"
#include "../../native/hash.hpp"
#include "../../native/text.hpp"
// Durable intent for a content job: a JSON record (schema xy-forever.job), published by rename only after read-back.
// A .old is authoritative when job.json is absent. .part is never authoritative.
namespace xyf { namespace journal {
XYF_SHARED_CONST char path[] = "/yaffs2/xy-forever/job.json";
XYF_SHARED_CONST char old[] = "/yaffs2/xy-forever/job.json.old";
XYF_SHARED_CONST char part[] = "/yaffs2/xy-forever/job.json.part";
static const uint32_t capacity = 640;
struct Identity {
    uint8_t info[32], list[32];
};
struct Record {
    char target[32], previous[32];
    Identity to, from;
    uint32_t write_default, undo;
};
static inline void copy(char* to, const char* from) {
    while ((*to++ = *from++)) {}
}
using xyf_core::text::same;
static inline void hex(char* out, const uint8_t* data, uint32_t n) {
    static const char digits[] = "0123456789abcdef";
    for (uint32_t i = 0; i != n; ++i) {
        out[2 * i] = digits[data[i] >> 4];
        out[2 * i + 1] = digits[data[i] & 15];
    }
    out[2 * n] = 0;
}
static inline int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static inline bool unhex(const char* t, uint8_t* out, uint32_t n) {
    for (uint32_t i = 0; i != n; ++i) {
        const int a = digit(t[2 * i]), b = digit(t[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = uint8_t(a * 16 + b);
    }
    return true;
}
static inline bool equal(const Identity& a, const Identity& b) {
    uint8_t d = 0;
    for (uint32_t i = 0; i != 32; ++i) d |= (a.info[i] ^ b.info[i]) | (a.list[i] ^ b.list[i]);
    return !d;
}
// The record (schema xy-forever.job): target, previous, default, undo, then the four identities (64 hex each).
// t: capacity bytes; NUL-terminated. Bytes, 0 when it does not fit.
static inline uint32_t format(const Record& r, char* t) {
    xyf_core::json::Writer w;
    w.begin(t, capacity - 1, xyf_core::json::job_schema);
    w.text("target", r.target);
    w.text("previous", r.previous);
    w.boolean("default", r.write_default != 0);
    w.boolean("undo", r.undo != 0);
    const uint8_t* values[4] = {r.to.info, r.to.list, r.from.info, r.from.list};
    static const char* const keys[4] = {"target_info", "target_list", "previous_info", "previous_list"};
    char h[65];
    for (uint32_t i = 0; i != 4; ++i) {
        hex(h, values[i], 32);
        w.text(keys[i], h);
    }
    const uint32_t n = w.end();
    t[n] = 0;
    return n;
}
// 1 valid, -2 newer version, -1 malformed. t: n bytes and one more writable byte; the parse writes into it.
static inline int parse(char* t, uint32_t n, Record& r) {
    namespace json = xyf_core::json;
    for (uint32_t i = 0; i != sizeof(r); ++i) reinterpret_cast<uint8_t*>(&r)[i] = 0;
    if (n >= capacity) return -1;
    json_t pool[json::small_count];
    const json::Document d = json::parse_in_place(t, n, pool, json::small_count, json::job_schema);
    if (d.status != json::ok) return json::schema_version(d) > 1 ? -2 : -1;
    const char* ids[2] = {json::text_field(d.root, "target", 31), json::text_field(d.root, "previous", 31)};
    for (uint32_t k = 0; k != 2; ++k) {
        if (!ids[k] || !store::valid_id(ids[k])) return -1;
        copy(k ? r.previous : r.target, ids[k]);
    }
    bool flags[2];
    if (!json::bool_value(json::get(d.root, "default"), flags[0]) ||
        !json::bool_value(json::get(d.root, "undo"), flags[1]))
        return -1;
    r.write_default = flags[0];
    r.undo = flags[1];
    static const char* const keys[4] = {"target_info", "target_list", "previous_info", "previous_list"};
    uint8_t* values[4] = {r.to.info, r.to.list, r.from.info, r.from.list};
    for (uint32_t k = 0; k != 4; ++k) {
        const char* h = json::text_field(d.root, keys[k], 64);
        uint32_t len = 0;
        while (h && h[len]) ++len;
        if (len != 64 || !unhex(h, values[k], 32)) return -1;
    }
    return 1;
}
// One source identity: manifest.json bytes and exact files.sha256 bytes (absent only for official entries).
// Never trusts a missing/empty manifest as an official target. One bounded IO per step.
struct Source {
    Identity identity;
    xyf_core::hash::Sha256 sha;
    uint32_t stage, which, bytes, mods;
    int fd;
    char folder[240], name[240];
    uint8_t buffer[xyf_core::json::document_bytes];
    package_record::Workspace record; // owned content slot, never the firmware stack
};
static inline bool source_begin(Source& s, const char* id) {
    for (uint32_t i = 0; i != sizeof(s); ++i) reinterpret_cast<uint8_t*>(&s)[i] = 0;
    s.fd = -1;
    if (!store::valid_id(id)) return false;
    copy(s.folder, "/yaffs2/xy-forever/firmware/");
    uint32_t n = 0;
    while (s.folder[n]) ++n;
    copy(s.folder + n, id);
    return true;
}
template<class Io> int source_step(Source& s, Io& io) {
    if (s.stage == 0) {
        copy(s.name, s.folder);
        uint32_t n = 0;
        while (s.name[n]) ++n;
        copy(s.name + n, !s.which ? "/manifest.json" : s.mods == 2 ? "/content.sha256" : "/files.sha256");
        s.fd = io.open(s.name, false);
        if (s.fd == -2 && s.which && !s.mods) return 1;
        if (s.fd < 0) return -1;
        s.sha.reset();
        s.bytes = 0;
        s.stage = 1;
        return 0;
    }
    if (s.stage == 1) {
        const uint32_t limit = s.which ? 0x100000u : xyf_core::json::document_bytes;
        const uint32_t room = limit - s.bytes, want = room < 1024 ? room : 1024;
        uint8_t extra;
        uint8_t* out = s.which ? s.buffer : s.buffer + s.bytes;
        const int n = io.read(s.fd, want ? out : &extra, want ? want : 1);
        if (n < 0 || uint32_t(n) > want) {
            io.close(s.fd);
            s.fd = -1;
            return -1;
        }
        if (n) {
            s.sha.update(out, uint32_t(n));
            s.bytes += uint32_t(n);
            return 0;
        }
        s.stage = 2;
        return 0;
    }
    const int c = io.close(s.fd);
    s.fd = -1;
    if (c) return -1;
    xyf_core::hash::Digest d;
    s.sha.finish(d);
    uint8_t* to = s.which ? s.identity.list : s.identity.info;
    for (uint32_t i = 0; i != 32; ++i) to[i] = d.bytes[i];
    // The stored document is hashed to completion before its semantic view is made.
    if (!s.which) {
        store::Info info = {};
        const bool valid = package_record::info(reinterpret_cast<const char*>(s.buffer), s.bytes, s.record, info);
        if (!s.bytes || !valid) return -1;
        s.mods = info.kind == store::kind_official && info.has_content ? 2u :
                 info.has_generation || info.has_content               ? 1u :
                                                                         0u;
        s.which = 1;
        s.stage = 0;
        return 0;
    }
    return 1;
}
// Small-file reader/writer for intent. A complete read-back precedes every publication rename.
struct File {
    uint32_t stage, n, at, had;
    int fd;
    char text[capacity];
    uint8_t buffer[capacity];
};
static inline void begin(File& f) {
    f.stage = f.n = f.at = f.had = 0;
    f.fd = -1;
}
template<class Io> int read_step(File& f, Io& io) {
    if (f.stage == 0) {
        f.fd = io.open(f.had ? old : path, false);
        if (f.fd == -2) {
            if (!f.had) {
                f.had = 1;
                return 0;
            }
            return 2;
        }
        if (f.fd < 0) return -1;
        f.stage = 1;
        return 0;
    }
    if (f.stage == 1) {
        const int n = io.read(f.fd, f.buffer, capacity);
        if (n < 0 || uint32_t(n) >= capacity - f.n) {
            io.close(f.fd);
            f.fd = -1;
            return -1;
        }
        if (n) {
            for (int i = 0; i != n; ++i) f.text[f.n++] = char(f.buffer[i]);
            return 0;
        }
        f.stage = 2;
        return 0;
    }
    const int c = io.close(f.fd);
    f.fd = -1;
    return c ? -1 : 1;
}
template<class Io> int write_step(File& f, Io& io) {
    switch (f.stage) {
    case 0:
        f.fd = io.open(part, true);
        if (f.fd < 0) return -1;
        f.at = 0;
        f.stage = 1;
        return 0;
    case 1: {
        const int n = io.write(f.fd, reinterpret_cast<const uint8_t*>(f.text + f.at), f.n - f.at);
        if (n <= 0 || uint32_t(n) > f.n - f.at) return -1;
        f.at += uint32_t(n);
        if (f.at == f.n) f.stage = 2;
        return 0;
    }
    case 2:
        if (io.close(f.fd)) return -1;
        f.fd = -1;
        f.stage = 3;
        return 0;
    case 3:
        f.fd = io.open(part, false);
        if (f.fd < 0) return -1;
        f.at = 0;
        f.stage = 4;
        return 0;
    case 4: {
        const int n = io.read(f.fd, f.buffer, capacity);
        if (n < 0 || uint32_t(n) > f.n - f.at) return -1;
        if (!n) {
            if (f.at != f.n) return -1;
            f.stage = 5;
            return 0;
        }
        for (int i = 0; i != n; ++i)
            if (f.buffer[i] != uint8_t(f.text[f.at + i])) return -1;
        f.at += uint32_t(n);
        return 0;
    }
    case 5:
        if (io.close(f.fd)) return -1;
        f.fd = -1;
        f.stage = 6;
        return 0;
    case 6:
        f.fd = io.open(path, false);
        if (f.fd == -2) {
            f.stage = 9;
            return 0;
        }
        if (f.fd < 0) return -1;
        f.stage = 7;
        return 0;
    case 7:
        if (io.close(f.fd)) return -1;
        f.fd = -1;
        f.stage = 8;
        return 0;
    case 8:
        if (io.unlink(old) < 0) return -1;
        f.stage = 11;
        return 0;
    case 11:
        if (io.rename(path, old) < 0) return -1;
        f.stage = 9;
        return 0;
    case 9:
        if (io.rename(part, path) < 0) return -1;
        f.stage = 10;
        return 0;
    default: return io.unlink(old) < 0 ? -1 : 1;
    }
}
}}
#endif
