#include "content/pack_plan.hpp"
namespace xyf { namespace packs {
uint32_t hash(const char* name) {
    uint32_t h = 5381;
    while (*name) h = (h << 5) + h + uint8_t(*name++);
    return h ^ h >> 10;
}
void put(Index& x, const char* name, uint32_t tag) {
    uint32_t h = hash(name) & (index_slots - 1);
    while (x.at[h]) h = (h + 1) & (index_slots - 1);
    x.at[h] = uint16_t(tag + 1);
}
void add_pack(Index& x, const Actual& a, uint32_t i) {
    put(x, a.packs[i].id, 4 * i);
    if (a.packs[i].source[0]) put(x, a.packs[i].source, 4 * i + 1);
}
void index_packs(Index& x, const Actual& a) {
    clear(x);
    for (uint32_t i = 0; i != a.count; ++i) add_pack(x, a, i);
}
void add(Plan& p, uint8_t op, uint32_t pack, uint8_t link) {
    if (p.count == max_steps) return;
    p.steps[p.count].op = op;
    p.steps[p.count].pack = uint16_t(pack);
    p.steps[p.count].link = link;
    ++p.count;
}
}}
