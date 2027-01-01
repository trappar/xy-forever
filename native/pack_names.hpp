#ifndef XYF_PACK_NAMES_HPP
#define XYF_PACK_NAMES_HPP
#include <stdint.h>
// The saved pack lists (config.json desired.packs, deleted, off): a row per name, a bit for each list it is in.
// target/content/pack_plan.hpp keeps them; json.hpp writes them.
namespace xyf_core { namespace names {
static const uint32_t name_bytes = 64;
// A saved folder or inbox file name has 1..63 printable ASCII bytes, no / \ : , " and no trailing dot or space.
// Archive members have their own checks in manifest::pack_name.
bool name_ok(const char* s, uint32_t n); // defined with the config reader and writer in json.cpp
enum Lists : uint8_t { in_packs = 1, in_deleted = 2, in_off = 4 };
struct Row {
    uint8_t lists; // 0: a free row
    char name[name_bytes];
};
struct List {
    const Row* rows;
    uint32_t count;
    bool saved; // desired.packs is written, also when it names none
};
}}
#endif
