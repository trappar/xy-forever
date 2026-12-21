#ifndef XYF_LIBRARY_HPP
#define XYF_LIBRARY_HPP
#include "platform/boot_services.hpp"
#include "records/store.hpp"
#include "records/state.hpp"
#include "content/content.hpp"
#include "content/firmware_inbox.hpp"
#include "records/package_record.hpp"
// XY Forever firmware library (docs/STORAGE.md): scans
// /yaffs2/xy-forever/{state-a.json, state-b.json, firmware/<id>/{manifest.json,os.ldr}}
// and decides what to boot. Read-only: never creates, writes, renames or
// removes anything.
//
// The scanner is a template over the storage object so every call is a direct
// call (no function pointers): the builder's call audit rejects calls through
// registers it cannot resolve. Fs needs the direct yaffs API of the cold
// read-only mount (cold_storage::Stock121ReadOnlySession):
//   int direct_open(const char*)                 fd, <0 on failure (read-only)
//   int direct_read(int, Byte*, U32)             bytes, 0 at EOF, <0 on error
//   int direct_close(int)                        0 on success
//   int direct_error() const                     raw YAFFS error (-2: missing)
//   U32 direct_opendir(const char*)              0 on failure
//   const Byte* direct_readdir(U32)              dirent or 0 at end
//   int direct_closedir(U32)                     0 on success
// There is no seek/stat: an image counts as present when os.ldr opens; its
// size/CRC are checked against the selected record when the chosen image is loaded.
namespace xyf { namespace library {
using xy_forever::services::Error;
static const uint32_t max_entries = 16;
// Dirent layout as decoded from the stock bootloader: type byte at +10 (8 = regular file),
// NUL-terminated name at +11.
static const uint32_t dirent_type = 10, dirent_name = 11, dirent_regular = 8;
struct Entry {
    char id[store::max_id + 1];
    store::Info info;
    bool has_info, image_present, pending, inbox;
    bool invalid_record;        // selected JSON exists but cannot be used; no legacy fallback
    uint32_t machines;         // optional native manifest.json count; no inference from external layout history
    bool content_missing;      // its content is not installed in /yaffs2/content/ (content_installed)
    bool usable;               // os.ldr present and content installed (size/CRC checked at load)
};
struct Library {
    store::State state;
    bool has_state;
    uint32_t state_source, state_seq;   // xyf::state::Source of the state used, and its seq
    Entry entries[max_entries];
    uint32_t count;            // sorted by id
    uint32_t skipped;          // invalid ids, duplicates, over capacity, missing images
    content::State content;    // what /yaffs2/content/ matches (the content state record's head)
};
// scratch: raw selected metadata and aligned caller-owned package adapter.
static const uint32_t scratch_needed =
    xyf_core::json::document_bytes + alignof(package_record::Workspace) - 1 + sizeof(package_record::Workspace);
enum class Choice { menu, once, by_default };
// once (if usable) > default (if usable) > menu ("XY Forever is home").
Choice boot_choice(const Library& library, uint32_t& index);
int32_t find(const Library& library, const char* id);

// THE rule for whether an entry's content is installed in /yaffs2/content/ (an entry whose
// content is not installed is listed, "content not installed", but never booted or made the default as it
// is: a mod firmware halts at boot without its content files, and a catalog naming mods the firmware lacks
// breaks the OS's menus). The content state record says what content/ matches: an assembled
// mod set (manifest.json with `generation`) or an entry with its own content (`content`) when the record is
// installed for it, every other entry when it is
// official (no record), nothing while a switch is unfinished (content.hpp). A firmware the user added (kind custom)
// runs on whatever content/ holds: XY Forever boots it as it is and never switches content for it.
inline bool content_installed(const content::State& state, const Entry& e) {
    if (e.has_info && e.info.kind == store::kind_custom) return true;
    if (state.kind == content::installed && e.has_info && e.info.kind == store::kind_official)
        return content::same(state.entry, e.id);
    return content::matches(state, e.id, e.has_info && (e.info.has_generation || e.info.has_content));
}

namespace detail {
static const uint32_t path_capacity = xy_forever::services::path_capacity;
void reset(Library& out);
bool path(char* out, const char* a, const char* b = "", const char* c = "", const char* d = "");
void add_entry(Library& out, const char* name);
void sort(Library& out);
void apply_state(Library& out, state::Source source, uint8_t* text, uint32_t length);
void finish(Library& out, Entry& e);
extern const char root[];

template<class Fs>
bool read_text(Fs& fs, const char* file, uint8_t* buffer, uint32_t capacity, uint32_t& length, bool* exists = 0) {
    const int fd = fs.direct_open(file);
    // Only ENOENT is an absent record. An unreadable one must not be mistaken
    // for an absent one (the stock error is negative).
    if (exists) *exists = fd >= 0 || fs.direct_error() != -2;
    if (fd < 0) return false;
    length = 0;
    bool ok = true;
    for (uint32_t guard = 0; guard != 64; ++guard) {
        const uint32_t room = capacity - length;
        if (!room) {                                   // full: must be exactly at EOF
            uint8_t probe;
            ok = fs.direct_read(fd, &probe, 1) == 0;
            break;
        }
        const int got = fs.direct_read(fd, buffer + length, room);
        if (got < 0 || uint32_t(got) > room) {
            ok = false;
            break;
        }
        if (!got) break;
        length += uint32_t(got);
    }
    return fs.direct_close(fd) == 0 && ok;
}
template<class Fs> bool present(Fs& fs, const char* file) {
    const int fd = fs.direct_open(file);
    return fd >= 0 && fs.direct_close(fd) == 0;
}
// Lists subdirectories; false on a close error. missing: no such directory.
template<class Fs> bool list(Fs& fs, const char* directory, Library& out, bool& missing) {
    const uint32_t dir = fs.direct_opendir(directory);
    if (!dir) {
        missing = true;
        return true;
    }
    for (uint32_t guard = 0; guard != 256; ++guard) {
        const uint8_t* entry = fs.direct_readdir(dir);
        if (!entry) break;
        char name[64];
        uint32_t n = 0;
        for (; n != sizeof(name) - 1 && entry[dirent_name + n]; ++n) name[n] = char(entry[dirent_name + n]);
        name[n] = 0;
        if (entry[dirent_type] != dirent_regular) add_entry(out, name);
    }
    return fs.direct_closedir(dir) == 0;
}
}

// Scan only the public envelope. Never treat these selectable placeholders as bootable files.
template<class Fs> void scan_firmware_inbox(Fs& fs, Library& out) {
    using namespace detail;
    const uint32_t dir = fs.direct_opendir("/yaffs2/xy-forever/inbox");
    if (!dir) return;
    for (uint32_t i = 0; i != 256; ++i) {
        const uint8_t* e = fs.direct_readdir(dir);
        if (!e) break;
        if (e[dirent_type] != dirent_regular) continue;
        const char* name = reinterpret_cast<const char*>(e + dirent_name);
        uint32_t n = 0;
        while (n < 64 && name[n]) ++n;
        if (n == 64 || n <= 4 || name[n - 4] != '.' || (name[n - 3] | 32) != 't' || (name[n - 2] | 32) != 'f' ||
            (name[n - 1] | 32) != 'w')
            continue;
        char file[path_capacity];
        if (!path(file, root, "/inbox/", name)) continue;
        const int fd = fs.direct_open(file);
        if (fd < 0) continue;
        uint8_t head[0x48];
        const int got = fs.direct_read(fd, head, sizeof(head));
        firmware_inbox::Preview p;
        if (fs.direct_close(fd) || got < 0 || !firmware_inbox::preview(head, uint32_t(got), p)) continue;
        const int32_t idx = find(out, p.id);
        if (idx >= 0) {
            out.entries[idx].inbox = true;
            continue;
        }
        const uint32_t before = out.count;
        add_entry(out, p.id);
        if (before == out.count) continue;
        Entry& pending = out.entries[before];
        pending.inbox = pending.pending = pending.has_info = pending.content_missing = true;
        pending.info.kind = store::kind_official;
        for (uint32_t k = 0; (pending.info.name[k] = "OP-XY"[k]); ++k) {}
        for (uint32_t k = 0; (pending.info.version[k] = p.version[k]); ++k) {}
    }
    fs.direct_closedir(dir);
    sort(out);
}

template<class Fs> Error scan_direct(Fs& fs, Library& out, uint8_t* scratch, uint32_t scratch_bytes) {
    using namespace detail;
    reset(out);
    if (!scratch || scratch_bytes < scratch_needed) return Error::capacity;
    char p[path_capacity];
    uint32_t length = 0;
    // The power-safe A/B slots (state.hpp).
    for (uint32_t k = 0; k != 2; ++k)
        if (path(p, root, k ? "/state-b.json" : "/state-a.json") && read_text(fs, p, scratch, store::max_text, length))
            apply_state(out, k ? state::source_b : state::source_a, scratch, length);
    content::read_state(fs, out.content);           // before the entries (content_installed)
    if (!path(p, root, "/firmware")) return Error::path;
    bool missing = false;
    if (!list(fs, p, out, missing)) {
        out.count = 0;
        return Error::directory;
    }
    sort(out);
    for (uint32_t i = 0; i != out.count; ++i) {
        Entry& e = out.entries[i];
        bool exists = false;
        const bool loaded = path(p, root, "/firmware/", e.id, "/manifest.json") &&
                            read_text(fs, p, scratch, xyf_core::json::document_bytes, length, &exists);
        if (exists) {   // no manifest.json: no record (the entry lists by its id)
            const uintptr_t align = alignof(package_record::Workspace);
            package_record::Workspace& work = *reinterpret_cast<package_record::Workspace*>(
                (reinterpret_cast<uintptr_t>(scratch + xyf_core::json::document_bytes) + align - 1u) & ~(align - 1u));
            e.has_info = loaded && package_record::info(reinterpret_cast<const char*>(scratch), length, work, e.info);
            e.invalid_record = !e.has_info;
            // 0.4.0 wrote "custom" (today's unverified) for these two; it can go after the next release.
            if (e.has_info && e.info.kind == store::kind_custom &&
                (content::same(e.id, content::previous_entry) || content::same(e.id, "upgrade")))
                e.info.kind = store::kind_unverified;
        }
        e.image_present = path(p, root, "/firmware/", e.id, "/os.ldr") && present(fs, p);
        e.content_missing = !content_installed(out.content, e);
        finish(out, e);
    }
    scan_firmware_inbox(fs, out);
    return Error::ok;
}
}}
#endif
