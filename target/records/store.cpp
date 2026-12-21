#include "records/store.hpp"
namespace xyf { namespace store {
namespace {
bool id_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }
bool key_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }
bool space(char c) { return c == ' ' || c == '\t'; }
}

bool valid_id(const char* id) {
    uint32_t n = 0;
    for (; id[n]; ++n)
        if (n == max_id || !id_char(id[n])) return false;
    return n != 0;
}

int parse_key_values(const char* text, uint32_t length, Visit visit, void* context) {
    if (length > max_text) return -1;
    int pairs = 0;
    uint32_t i = 0;
    while (i < length) {
        uint32_t end = i;
        while (end < length && text[end] != '\n') ++end;
        uint32_t a = i, b = end;
        if (b > a && text[b - 1] == '\r') --b;
        i = end + 1;
        while (a < b && space(text[a])) ++a;
        if (a == b || text[a] == '#') continue;
        char key[max_key + 1], value[max_value + 1];
        uint32_t k = 0;
        bool ok = true;
        while (a < b && key_char(text[a])) {
            if (k == max_key) {
                ok = false;
                break;
            }
            key[k++] = text[a++];
        }
        key[k] = 0;
        while (ok && a < b && space(text[a])) ++a;
        if (!ok || !k || a == b || text[a] != '=') continue;
        ++a;
        while (a < b && space(text[a])) ++a;
        while (b > a && space(text[b - 1])) --b;
        if (b - a > max_value) continue;
        uint32_t v = 0;
        for (; a < b; ++a) value[v++] = text[a];
        value[v] = 0;
        visit(context, key, value);
        ++pairs;
    }
    return pairs;
}

}}
