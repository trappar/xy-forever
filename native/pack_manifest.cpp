// A content pack's vendor manifest check (pack_manifest.hpp).
#include "pack_manifest.hpp"
namespace xyf_core { namespace pack_manifest {
namespace {
const U32 none = 0xffffffffu, max_depth = 32;
#if defined(__bfin__)
// Keep the parser compact in the stage-2 image.
#pragma GCC push_options
#pragma GCC optimize("Os")
#endif
bool ws(Byte c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool digit(Byte c) { return c >= '0' && c <= '9'; }
bool hexdigit(Byte c) { return digit(c) || ((c | 0x20) >= 'a' && (c | 0x20) <= 'f'); }
U32 string_end(const Byte* p, U32 n, U32 i) {   // the closing quote of the string at i, or none
    for (U32 j = i + 1; j < n;) {
        const Byte c = p[j];
        if (c == '"') return j;
        if (c < 0x20) return none;
        if (c == '\\') {
            if (j + 1 >= n) return none;
            const Byte e = p[j + 1];
            if (e == 'u') {
                if (n - j < 6) return none;
                for (U32 k = 2; k != 6; ++k)
                    if (!hexdigit(p[j + k])) return none;
                j += 6;
            } else {
                const char* valid = "\"\\/bfnrt";
                while (*valid && Byte(*valid) != e) ++valid;
                if (!*valid) return none;
                j += 2;
            }
            continue;
        }
        if (c < 0x80) {
            ++j;
            continue;
        }
        if (c < 0xc2 || c > 0xf4) return none;
        const U32 more = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (n - j <= more) return none;
        // The first continuation excludes overlongs, surrogates and values above U+10FFFF.
        const Byte low = c == 0xe0 ? 0xa0 : c == 0xf0 ? 0x90 : 0x80;
        const Byte high = c == 0xed ? 0x9f : c == 0xf4 ? 0x8f : 0xbf;
        if (p[j + 1] < low || p[j + 1] > high) return none;
        for (U32 k = 2; k <= more; ++k)
            if ((p[j + k] & 0xc0) != 0x80) return none;
        j += more + 1;
    }
    return none;
}
__attribute__((noinline)) U32 digits_end(const Byte* p, U32 n, U32 start) {
    U32 end = start;
    while (end < n && digit(p[end])) ++end;
    return end != start ? end : none;
}
U32 number_end(const Byte* p, U32 n, U32 i) {   // the last byte of the number at i, or none
    if (p[i] == '-' && ++i == n) return none;
    U32 j = p[i] == '0' ? i + 1 : digits_end(p, n, i);
    if (j == none) return none;
    if (j < n && p[j] == '.') {
        j = digits_end(p, n, j + 1);
        if (j == none) return none;
    }
    if (j < n && (p[j] == 'e' || p[j] == 'E')) {
        if (++j < n && (p[j] == '+' || p[j] == '-')) ++j;
        j = digits_end(p, n, j);
        if (j == none) return none;
    }
    return j - 1;
}
U32 literal_end(const Byte* p, U32 n, U32 i) {
    const char* tail = p[i] == 't' ? "rue" : p[i] == 'f' ? "alse" : "ull";
    for (++i; *tail; ++i, ++tail)
        if (i == n || p[i] != Byte(*tail)) return none;
    return i - 1;
}
// A pack folder ID is printable ASCII. Compare decoded JSON strings so the same
// ID/key spelled as a Unicode escape still resolves to the same folder.
bool ascii_string(const Byte* text, U32 begin, U32 end, const char* wanted) {
    for (U32 i = begin + 1; i < end;) {
        U32 c = text[i++];
        if (c == '\\') {
            c = text[i++];
            if (c == 'u') {
                c = 0;
                for (U32 j = 0; j < 4; ++j) {
                    const Byte d = text[i++];
                    c = c * 16 + (digit(d) ? d - '0' : (d | 32) - 'a' + 10);
                }
            } else if (c != '"' && c != '/' && c != '\\') return false;
        }
        if (!*wanted || U32(Byte(*wanted++)) != c) return false;
    }
    return !*wanted;
}
// p[0..n) holds exactly one JSON value, at most max_depth deep (folder: see pack_manifest.hpp).
bool json(const Byte* p, U32 n, const char* folder) {
    enum Want { value, value_or_close, key_or_close, key, colon, comma_or_close };
    Byte stack[max_depth];
    U32 depth = 0;
    Want want = value;
    bool complete = false, folder_value = false, saw_folder = false, schema_value = false;
    for (U32 i = 0; i < n;) {
        const Byte c = p[i];
        if (ws(c)) {
            ++i;
            continue;
        }
        if (complete) return false;
        bool closing = false;
        U32 end = i;
        if (want == key_or_close && c == '}') closing = true;
        else if (want == value_or_close && c == ']') closing = true;
        else if (want == comma_or_close) {
            if (c == ',') {
                want = stack[depth - 1] == '{' ? key : value;
                ++i;
                continue;
            }
            if (c != (stack[depth - 1] == '{' ? '}' : ']')) return false;
            closing = true;
        } else if (want == key || want == key_or_close) {
            if (c != '"' || (end = string_end(p, n, i)) == none) return false;
            if (depth == 1) {
                schema_value = ascii_string(p, i, end, "schema");
                if (ascii_string(p, i, end, "folder")) {
                    if (saw_folder) return false;
                    folder_value = saw_folder = true;
                }
            }
            want = colon;
            i = end + 1;
            continue;
        } else if (want == colon) {
            if (c != ':') return false;
            want = value;
            ++i;
            continue;
        } else if (c == '"') {
            end = string_end(p, n, i);
            if (end == none || (folder_value && !ascii_string(p, i, end, folder)) ||
                (schema_value && ascii_string(p, i, end, "xy-forever.package")))
                return false;
            folder_value = false;
        } else if (folder_value) return false;
        else if (c == '{' || c == '[') {
            if (depth == max_depth) return false;
            schema_value = false;
            stack[depth++] = c;
            want = c == '{' ? key_or_close : value_or_close;
            ++i;
            continue;
        } else if (c == '-' || digit(c)) end = number_end(p, n, i);
        else if (c == 't' || c == 'f' || c == 'n') end = literal_end(p, n, i);
        else return false;
        if (closing) --depth;
        else if (end == none) return false;
        i = end + 1;
        if (depth == 0) complete = true;
        else want = comma_or_close;
    }
    return complete;
}
#if defined(__bfin__)
#pragma GCC pop_options
#endif
}
bool valid(const Byte* data, U32 bytes, const char* folder) {
    U32 i = 0;
    while (i != bytes && ws(data[i])) ++i;
    return i < bytes && data[i] == '{' && json(data, bytes, folder);
}
}}
