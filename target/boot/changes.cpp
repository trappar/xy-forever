#include "boot/changes.hpp"
namespace xyf { namespace changes {
void add(List& l, uint8_t kind, bool on, uint32_t ref, const char* name) {
    if (l.count == l.room) {
        ++l.more;
        return;
    }
    Row& r = l.rows[l.count++];
    r.kind = kind;
    r.on = on ? 1 : 0;
    r.ref = uint16_t(ref);
    uint32_t n = 0;
    for (; name && name[n] && n + 1 < name_bytes; ++n) r.name[n] = name[n];
    r.name[n] = 0;
}
}}
