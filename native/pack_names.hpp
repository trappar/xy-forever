#ifndef XYF_PACK_NAMES_HPP
#define XYF_PACK_NAMES_HPP
#include <stdint.h>
// The saved pack lists (config.json desired.packs, deleted, off): a row per name, a bit for each list it is in.
// target/content/pack_plan.hpp keeps them; json.hpp writes them.
namespace xyf_core { namespace names {
enum Lists : uint8_t { in_packs = 1, in_deleted = 2, in_off = 4 };
struct Row {
    uint8_t lists; // 0: a free row
    char name[64];
};
struct List {
    const Row* rows;
    uint32_t count;
    bool saved; // desired.packs is written, also when it names none
};
}}
#endif
