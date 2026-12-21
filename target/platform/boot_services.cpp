#include "platform/boot_services.hpp"

namespace xy_forever { namespace services {
namespace {
bool length(const char* text, U32 capacity, U32& count) {
    if (!text) return false;
    for (count = 0; count != capacity; ++count)
        if (!text[count]) return true;
    return false;
}
}

bool loader_path(const char* path) {
    U32 size;
    if (!length(path, path_capacity, size)) return false;
    // The loader-owned root: XY Forever's own folder.
    static const char root[] = "/yaffs2/xy-forever/";
    const U32 prefix_size = sizeof(root) - 1;
    U32 matched = 0;
    while (matched != prefix_size && path[matched] == root[matched]) ++matched;
    if (matched != prefix_size || size <= prefix_size) return false;
    U32 component = prefix_size;
    for (U32 i = prefix_size; i <= size; ++i) {
        const unsigned char c = static_cast<unsigned char>(path[i]);
        if (c == '/' || !c) {
            const U32 n = i - component;
            if (!n || (n == 1 && path[component] == '.') ||
                (n == 2 && path[component] == '.' && path[component + 1] == '.'))
                return false;
            component = i + 1;
        } else if (c < 0x20 || c > 0x7e || c == '\\' || c == ':') return false;
    }
    return true;
}

bool read_path(const char* path) {
    if (loader_path(path)) return true;
    static const char catalog[] = "/yaffs2/content/op1_factory.json";
    if (!path) return false;
    for (U32 i = 0; i != sizeof(catalog); ++i)
        if (path[i] != catalog[i]) return false;
    return true;
}
}}
