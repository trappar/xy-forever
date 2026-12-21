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

bool read_update_key(const OtpIO& io, U32 index, Byte key32[32]) {
    if (!key32) return false;
    volatile Byte* key = key32;
    for (U32 i = 0; i != 32; ++i) key[i] = 0;
    if (index > 1 || !io.prepare || !io.read_selector || !io.prepare(io.user)) return false;
    // The retained BF707 compiler only promises4-byte stack alignment. Align
    // inside a larger automatic object instead of requesting unsupported8-byte
    // stack alignment from that compiler.
    Byte storage[520];
    Byte* scratch = reinterpret_cast<Byte*>((reinterpret_cast<uintptr_t>(storage) + 7u) & ~static_cast<uintptr_t>(7u));
    volatile Byte* clear = scratch;
    bool success = true;
    for (U32 part = 0; part != 2; ++part) {
        for (U32 i = 0; i != 512; ++i) clear[i] = 0;
        const U32 status = io.read_selector(io.user, 3 + index * 2 + part, scratch, 512);
        if (status != 1) {
            success = false;
            break;
        }
        for (U32 i = 0; i != 16; ++i) key[part * 16 + i] = scratch[i];
    }
    for (U32 i = 0; i != 512; ++i) clear[i] = 0;
    if (!success)
        for (U32 i = 0; i != 32; ++i) key[i] = 0;
    return success;
}
}}
