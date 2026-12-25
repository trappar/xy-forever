#ifndef XYF_STORE_HPP
#define XYF_STORE_HPP
#include <stdint.h>
// Entry ids and the records of the state and manifest files (docs/storage/native-json.md). External Open-XY formats never enter the firmware.
// Freestanding: no libc, no allocation, every loop bounded by its input.
namespace xyf { namespace store {
static const uint32_t max_text = 4096;
static const uint32_t max_id = 31;

// Library entry identifiers: [a-z0-9_-]{1,31}.
bool valid_id(const char* id);

struct State {
    char default_id[max_id + 1], once[max_id + 1];
    char stage2[64], stage2_previous[64];
    uint32_t stage2_tries;
};

// kind_custom: a firmware added that is not Open-XY (the web app's custom firmware, any other image xyf dev sends): booted
// as it is, no content switch or mod steps (the content packs are global: their steps run whatever the base)
enum Kind : uint32_t { kind_unknown = 0, kind_official = 1, kind_open_xy = 2, kind_unverified = 3, kind_custom = 4 };
// Whether a firmware loads mods from files, as its record says (unknown: none says it).
enum Loader : uint8_t { loader_unknown = 0, loader_no = 1, loader_yes = 2 };
struct Info {
    char name[48], version[32];
    Kind kind;
    uint32_t bytes, crc32, machines;
    uint32_t core;             // the firmware number open-xy/core.xymod has to be for; 0: it needs none
    bool has_bytes, has_crc32, has_machines;
    bool has_generation;       // a generation key (an assembled mod set: library content_installed)
    bool has_content;          // a content key: the entry carries its own content (what a first start found)
    Loader loader;
};

// An official version that is OS 1.2.1: "1.2.1", or with its build ("1.2.1+...").
static inline bool is_121(const char* v) {
    return v[0] == '1' && v[1] == '.' && v[2] == '2' && v[3] == '.' && v[4] == '1' && (!v[5] || v[5] == '+');
}

// An adopted upgrade without a content set boots on the files already there, like a bare loader.
// The previous OS can also be unverified, but carries the content found during setup.
inline bool unmanaged(const Info& info) {
    return (info.kind == kind_custom || info.kind == kind_unverified) && !info.has_content && !info.has_generation;
}
}}
#endif
