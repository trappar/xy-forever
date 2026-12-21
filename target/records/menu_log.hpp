#ifndef XYF_MENU_LOG_HPP
#define XYF_MENU_LOG_HPP
#include <stdint.h>
// #356: the menu's log, /yaffs2/xy-forever/log/menu.txt. B keeps a Log in RAM (usb_service_menu_log.ipp: a slot of
// its job region): the lines of this boot, and the file's earlier lines once it read them (load: the boot number is
// the last line's plus one). The file is the last whole lines of both, at most file_max bytes, written whole as
// menu.txt.part, then renamed over menu.txt (a cut leaves the old file, or only the .part, which load takes), only at
// safe points (usb_service_menu_log_io.ipp). File line: `b<boot> <seconds>.<ms> <text>`; this boot's lines in RAM
// lack the `b<boot> ` (diag.menu_log sends the boot apart). The time is B's millisecond clock since the boot.
// Freestanding, header only, no division (no libgcc on B); host-tested (tests/native/menu_log_test.cpp).
namespace xyf { namespace menu_log {
static const char folder[] = "/yaffs2/xy-forever/log";
static const char path[] = "/yaffs2/xy-forever/log/menu.txt";
static const char part_path[] = "/yaffs2/xy-forever/log/menu.txt.part";
static const uint32_t magic = 0x474c4d58u;                     // "XMLG"
static const uint32_t file_max = 0x4000u, lines_max = 0x4000u; // the file; this boot's lines in RAM
static const uint32_t text_max = 160;                          // a line's text, cut there
static const uint32_t keys = 8, repeat_ms = 30000;             // shown(): one line per text and 30 s
struct Log {
    uint32_t magic, boot, loaded;  // boot: 0 until load()
    uint32_t restarting;           // a restart into the menu is under way: the next boot carries these lines on
    uint32_t base, n;              // lines[0] is byte `base` of this boot's lines; n bytes held
    uint32_t durable;              // this boot's bytes in the file (an offset as base + n)
    uint32_t dropped, flushes, failures;
    uint32_t key[keys], key_ms[keys], key_next;
    uint32_t old_n;
    char old[file_max];     // the file's lines from earlier boots (whole lines), once loaded
    char lines[lines_max];  // this boot's lines: "<seconds>.<ms> <text>\n"
    char out[file_max];     // the file as written, or as read for load()
};
static inline void begin(Log& l) {
    l.boot = l.loaded = l.restarting = l.base = l.n = l.durable = l.dropped = l.flushes = l.failures = l.key_next =
        l.old_n = 0;
    for (uint32_t i = 0; i != keys; ++i) l.key[i] = l.key_ms[i] = 0;
    l.magic = magic;
}
static inline uint32_t end(const Log& l) { return l.base + l.n; }
// v in decimal (no division), at out; its length.
static inline uint32_t decimal(char* out, uint32_t v) {
    static const uint32_t powers[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
                                        10000u,      1000u,      100u,      10u,      1u};
    uint32_t n = 0;
    for (uint32_t i = 0; i != 10; ++i) {
        char d = '0';
        while (v >= powers[i]) {
            v -= powers[i];
            ++d;
        }
        if (n || d != '0' || i == 9) out[n++] = d;
    }
    return n;
}
// ms as seconds with three decimals ("0.042", "12.345").
static inline uint32_t seconds(char* out, uint32_t ms) {
    char d[10];
    uint32_t k = decimal(d, ms), n = 0;
    for (; k < 4; ++k) {   // at least "0.00x"
        for (uint32_t i = k; i != 0; --i) d[i] = d[i - 1];
        d[0] = '0';
    }
    for (uint32_t i = 0; i != k; ++i) {
        if (i == k - 3) out[n++] = '.';
        out[n++] = d[i];
    }
    return n;
}
// A text's key for shown(): its bytes without digits (a progress count does not make it new).
static inline uint32_t key_of(const char* s) {
    uint32_t h = 2166136261u;
    for (; s && *s; ++s)
        if (*s < '0' || *s > '9') h = (h ^ uint8_t(*s)) * 16777619u;
    return h | 1u;
}
// shown(): true when the text with this key was added less than repeat_ms ago (skip it); else it counts as added now.
static inline bool repeated(Log& l, uint32_t key, uint32_t now) {
    for (uint32_t i = 0; i != keys; ++i)
        if (l.key[i] == key) {
            if (now - l.key_ms[i] < repeat_ms) return true;
            l.key_ms[i] = now;
            return false;
        }
    l.key[l.key_next] = key;
    l.key_ms[l.key_next] = now;
    l.key_next = l.key_next + 1 == keys ? 0 : l.key_next + 1;
    return false;
}
// The oldest whole lines of this boot's out of RAM until room bytes fit.
static inline void make_room(Log& l, uint32_t room) {
    uint32_t from = 0;
    while (l.n - from + room > lines_max && from != l.n) {
        while (from != l.n && l.lines[from] != '\n') ++from;
        if (from != l.n) ++from;
        ++l.dropped;
    }
    for (uint32_t i = from; i != l.n; ++i) l.lines[i - from] = l.lines[i];
    l.n -= from;
    l.base += from;
    if (l.durable < l.base) l.durable = l.base;
}
// One line: the time, then the non-empty parts joined by " | " (printable ASCII; anything else '?'), at most text_max.
static inline void add(Log& l, uint32_t now, const char* const* parts, uint32_t count) {
    char line[16 + text_max + 1];
    uint32_t n = seconds(line, now);
    line[n++] = ' ';
    const uint32_t start = n;
    for (uint32_t p = 0; p != count; ++p) {
        const char* s = parts[p];
        if (!s || !*s || (s[0] == ' ' && !s[1])) continue;
        if (n != start)
            for (const char* j = " | "; *j && n - start < text_max; ++j) line[n++] = *j;
        for (; *s && n - start < text_max; ++s) line[n++] = *s >= ' ' && *s <= '~' ? *s : '?';
    }
    if (n == start) return;   // nothing to say
    line[n++] = '\n';
    make_room(l, n);
    for (uint32_t i = 0; i != n; ++i) l.lines[l.n + i] = line[i];
    l.n += n;
}
// The boot number a file line starts with ("b<digits> "), else 0.
static inline uint32_t line_boot(const char* s, uint32_t n) {
    if (n < 3 || s[0] != 'b') return 0;
    uint32_t v = 0, i = 1;
    for (; i != n && s[i] >= '0' && s[i] <= '9' && i < 10; ++i) v = v * 10 + uint32_t(s[i] - '0');
    return i > 1 && i != n && s[i] == ' ' ? v : 0;
}
// The file's text (data, n bytes; a cut last line dropped): its last whole lines kept as old, this boot numbered
// after its last line's. The boot number.
static inline uint32_t load(Log& l, const char* data, uint32_t n) {
    while (n && data[n - 1] != '\n') --n;
    uint32_t last = 0;
    for (uint32_t at = 0; at != n;) {
        uint32_t e = at;
        while (data[e] != '\n') ++e;
        if (const uint32_t b = line_boot(data + at, e - at)) last = b;
        at = e + 1;
    }
    uint32_t from = n > file_max ? n - file_max : 0;
    if (from && data[from - 1] != '\n') {
        while (from != n && data[from] != '\n') ++from;
        if (from != n) ++from;
    }
    l.old_n = n - from;
    for (uint32_t i = 0; i != l.old_n; ++i) l.old[i] = data[from + i];
    l.boot = last + 1 ? last + 1 : 1;
    l.loaded = 1;
    return l.boot;
}
// The file to write into out: the last whole lines of old and this boot's (each with "b<boot> "), at most file_max
// bytes. Its length.
static inline uint32_t assemble(Log& l) {
    char prefix[12];
    uint32_t p = 0;
    prefix[p++] = 'b';
    p += decimal(prefix + p, l.boot);
    prefix[p++] = ' ';
    uint32_t lines = 0;
    for (uint32_t i = 0; i != l.n; ++i) lines += l.lines[i] == '\n';
    uint32_t from = 0, size = l.n + lines * p;   // this boot's, from its oldest lines kept
    while (size > file_max) {
        uint32_t e = from;
        while (l.lines[e] != '\n') ++e;
        size -= e + 1 - from + p;
        from = e + 1;
    }
    uint32_t old = 0;                            // old's lines kept: from byte `old`
    if (size < file_max) {
        old = l.old_n > file_max - size ? l.old_n - (file_max - size) : 0;
        if (old && l.old[old - 1] != '\n') {
            while (old != l.old_n && l.old[old] != '\n') ++old;
            if (old != l.old_n) ++old;
        }
    } else old = l.old_n;
    uint32_t n = 0;
    for (uint32_t i = old; i != l.old_n; ++i) l.out[n++] = l.old[i];
    bool start = true;
    for (uint32_t i = from; i != l.n; ++i) {
        if (start)
            for (uint32_t k = 0; k != p; ++k) l.out[n++] = prefix[k];
        l.out[n++] = l.lines[i];
        start = l.lines[i] == '\n';
    }
    return n;
}
// begin(), after a restart into the menu (B's RAM kept): the previous boot's Log, when it is one (whole, loaded,
// restarting), carried on as the file it would have written: this boot then numbers after it, and its first write
// keeps those lines. Else a fresh begin().
static inline void carry(Log& l) {
    const bool whole = l.magic == magic && l.loaded == 1 && l.restarting == 1 && l.boot && l.n <= lines_max &&
                       l.old_n <= file_max && l.durable >= l.base && l.durable <= end(l);
    const uint32_t n = whole ? assemble(l) : 0;
    begin(l);
    if (whole) load(l, l.out, n);
}
// diag.menu_log: this boot's bytes from offset `from` (an offset as end(); before base: from base), at most room.
// at: the offset of the first byte copied. The count.
static inline uint32_t read(const Log& l, uint32_t from, char* out, uint32_t room, uint32_t& at) {
    at = from < l.base ? l.base : from;
    if (at > end(l)) at = end(l);
    uint32_t n = end(l) - at < room ? end(l) - at : room;
    for (uint32_t i = 0; i != n; ++i) out[i] = l.lines[at - l.base + i];
    return n;
}
}}
#endif
