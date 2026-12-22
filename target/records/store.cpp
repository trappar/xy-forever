#include "records/store.hpp"
namespace xyf { namespace store {
namespace {
bool id_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }
}

bool valid_id(const char* id) {
    uint32_t n = 0;
    for (; id[n]; ++n)
        if (n == max_id || !id_char(id[n])) return false;
    return n != 0;
}
}}
