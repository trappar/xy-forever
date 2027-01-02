#ifndef XYF_WORKSPACE_HPP
#define XYF_WORKSPACE_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "../../native/json.hpp"
// Per-firmware workspace swapping: cut-safe workspace-state.json record, parked/live path builders, and narrow
// workspace path allowlist. Freestanding, header-only, pure.
//
// Live workspace files (owned by the booted OS, on /fat32):
//   /fat32/projects/workspace.xy
//   /fat32/projects/workspace.oxy (Open-XY's companion)
//   /fat32/projects/workspace@players.oxy (the players' part, when it does not fit in the companion, which names it by
//   size and CRC-32: a part of another workspace is never read)
// Parked workspace files (same /fat32 volume for instant zero-copy rename, outside /fat32/projects/):
//   /fat32/xy-forever/workspaces/<id>/, the same names
// Each may be missing.
//
// State record stays on /yaffs2 so A's plain power-on check never mounts /fat32:
//   /yaffs2/xy-forever/workspace-state.json (replaced in one rename;
//   readers fall back to the .old a cut in 0.5.0 left). Schema "xy-forever.workspace-state", schema_version 1.
// A higher schema_version reads as st_newer: never overwritten and never blocks booting.
namespace xyf { namespace workspace {
XYF_SHARED_CONST const char* state_path = "/yaffs2/xy-forever/workspace-state.json";
XYF_SHARED_CONST const char* state_old = "/yaffs2/xy-forever/workspace-state.json.old";
XYF_SHARED_CONST const char* fat_root = "/fat32/xy-forever";
XYF_SHARED_CONST const char* parked_root = "/fat32/xy-forever/workspaces";
XYF_SHARED_CONST const char* live_root = "/fat32/projects";
static const uint32_t file_count = 3;
XYF_SHARED_CONST const char* live_files[file_count] = {"/fat32/projects/workspace.xy", "/fat32/projects/workspace.oxy",
                                                       "/fat32/projects/workspace@players.oxy"};
XYF_SHARED_CONST const char* file_names[file_count] = {"workspace.xy", "workspace.oxy", "workspace@players.oxy"};
static const uint32_t max_text = 256;
static const uint32_t id_bytes = 32;

enum State : uint32_t { st_invalid = 0, st_active = 1, st_parking = 2, st_restoring = 3, st_newer = 4 };

struct Record {
    uint32_t state;
    char entry[id_bytes];
    char from[id_bytes];
    char to[id_bytes];
};

static inline void clear(Record& r) {
    r.state = st_invalid;
    for (uint32_t i = 0; i != id_bytes; ++i) r.entry[i] = r.from[i] = r.to[i] = 0;
}

static inline bool has_bootloader_word(const char* s) {
    static const char word[] = "bootloader";
    for (uint32_t i = 0; s[i]; ++i) {
        uint32_t k = 0;
        while (word[k] && (s[i + k] | 0x20) == word[k]) ++k;
        if (!word[k]) return true;
    }
    return false;
}

static inline bool valid_id(const char* id) {
    if (!id || !id[0]) return false;
    if (id[0] == '.' && (!id[1] || (id[1] == '.' && !id[2]))) return false;
    uint32_t n = 0;
    for (; id[n]; ++n) {
        if (n + 1 >= id_bytes) return false;
        const char c = id[n];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '_' || c == '.';
        if (!ok) return false;
    }
    return !has_bootloader_word(id);
}

static inline void copy_id(char* out, const char* id) {
    uint32_t i = 0;
    for (; i + 1 < id_bytes && id[i]; ++i) out[i] = id[i];
    out[i] = 0;
}

// Parse workspace-state.json in place. text must have length + 1 writable bytes.
static inline void parse(char* text, uint32_t length, Record& r) {
    namespace json = xyf_core::json;
    clear(r);
    json_t pool[json::small_count];
    const json::Document d = json::parse_in_place(text, length, pool, json::small_count, json::workspace_state_schema);
    if (d.status != json::ok) {
        if (json::schema_version(d) > 1) r.state = st_newer;
        return;
    }
    const char* st = json::text_field(d.root, "state", 16);
    if (!st) return;
    if (json::same(st, "active")) {
        const char* entry = json::text_field(d.root, "entry", id_bytes - 1);
        if (!valid_id(entry)) return;
        copy_id(r.entry, entry);
        r.state = st_active;
        return;
    }
    const bool parking = json::same(st, "parking");
    const bool restoring = json::same(st, "restoring");
    if (!parking && !restoring) return;
    const char* from = json::text_field(d.root, "from", id_bytes - 1);
    const char* to = json::text_field(d.root, "to", id_bytes - 1);
    if (!valid_id(from) || !valid_id(to)) return;
    copy_id(r.from, from);
    copy_id(r.to, to);
    r.state = parking ? st_parking : st_restoring;
}

static inline uint32_t format_active(char* out, uint32_t capacity, const char* entry) {
    if (!valid_id(entry)) return 0;
    xyf_core::json::Writer w;
    w.begin(out, capacity, xyf_core::json::workspace_state_schema);
    w.text("state", "active");
    w.text("entry", entry);
    return w.end();
}

static inline uint32_t format_phase(char* out, uint32_t capacity, bool restoring, const char* from, const char* to) {
    if (!valid_id(from) || !valid_id(to)) return 0;
    xyf_core::json::Writer w;
    w.begin(out, capacity, xyf_core::json::workspace_state_schema);
    w.text("state", restoring ? "restoring" : "parking");
    w.text("from", from);
    w.text("to", to);
    return w.end();
}

static inline bool append_text(char* out, uint32_t capacity, uint32_t& at, const char* s) {
    for (; *s; ++s) {
        if (at + 1 >= capacity) return false;
        out[at++] = *s;
    }
    out[at] = 0;
    return true;
}

static inline bool parked_dir(char* out, uint32_t capacity, const char* id) {
    if (!valid_id(id) || !capacity) return false;
    uint32_t at = 0;
    return append_text(out, capacity, at, parked_root) && append_text(out, capacity, at, "/") &&
           append_text(out, capacity, at, id);
}

static inline bool parked_file(char* out, uint32_t capacity, const char* id, uint32_t which) {
    if (which >= file_count || !parked_dir(out, capacity, id)) return false;
    uint32_t at = 0;
    while (out[at]) ++at;
    return append_text(out, capacity, at, "/") && append_text(out, capacity, at, file_names[which]);
}

// Narrow allowlist for workspace rmdir: /fat32/xy-forever, /fat32/xy-forever/workspaces,
// or /fat32/xy-forever/workspaces/<valid_id>. Never /fat32/projects.
static inline bool rmdir_allowed(const char* path) {
    namespace json = xyf_core::json;
    if (!path) return false;
    if (json::same(path, fat_root) || json::same(path, parked_root)) return true;
    static const char prefix[] = "/fat32/xy-forever/workspaces/";
    for (uint32_t i = 0; i != sizeof(prefix) - 1; ++i)
        if (path[i] != prefix[i]) return false;
    return valid_id(path + sizeof(prefix) - 1);
}

// Narrow allowlist for workspace mkdir: /fat32/projects, /fat32/xy-forever,
// /fat32/xy-forever/workspaces, or /fat32/xy-forever/workspaces/<valid_id>.
static inline bool mkdir_allowed(const char* path) {
    if (!path) return false;
    return xyf_core::json::same(path, live_root) || rmdir_allowed(path);
}

// Narrow allowlist for workspace unlink / rename endpoints: file_names in /fat32/projects
// or /fat32/xy-forever/workspaces/<valid_id>.
static inline bool file_allowed(const char* path) {
    namespace json = xyf_core::json;
    if (!path) return false;
    for (uint32_t i = 0; i != file_count; ++i)
        if (json::same(path, live_files[i])) return true;
    static const char prefix[] = "/fat32/xy-forever/workspaces/";
    for (uint32_t i = 0; i != sizeof(prefix) - 1; ++i)
        if (path[i] != prefix[i]) return false;
    const char* rest = path + sizeof(prefix) - 1;
    uint32_t slash = 0;
    while (rest[slash] && rest[slash] != '/') ++slash;
    if (!slash || slash >= id_bytes || rest[slash] != '/') return false;
    char id[id_bytes];
    for (uint32_t i = 0; i != slash; ++i) id[i] = rest[i];
    id[slash] = 0;
    if (!valid_id(id)) return false;
    const char* name = rest + slash + 1;
    for (uint32_t i = 0; i != file_count; ++i)
        if (json::same(name, file_names[i])) return true;
    return false;
}

// Whether A's plain power-on check (file_boot.cpp a_converge) should set doubt_workspace.
static inline bool needs_converge(bool enabled, bool live_present, const Record& rec, const char* default_id) {
    if (!enabled || !default_id || !default_id[0]) return false;
    if (rec.state == st_newer) return false;
    return !(live_present && rec.state == st_active && xyf_core::json::same(rec.entry, default_id));
}
}}
#endif
