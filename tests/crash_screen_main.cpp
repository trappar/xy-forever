// target/ui/crash_screen.hpp's texts for tests/test_crash_screen.py, sanitized (hosttest/CMakeLists.txt).
#include "ui/crash_screen.hpp"
#include <stdio.h>
int main() {
    const xyf::crash::Record records[] = {{1, 0x26, 0x8ab03d14, 0x8ab05a20},
                                          {1, 0x2021, 0x889eed60, 0x8ab02f00},
                                          {1, 0x03, 0x8ab00010, 0},
                                          {1, 0x3f, 0xffffffff, 0xffffffff}};
    // B's where word (#114): in W1; none now, the last W12; never; in W3 after W12 (the last half stays).
    const uint32_t wheres[] = {0x00010001, 0x000c0000, 0, 0x000c0003};
    for (unsigned i = 0; i != 4; ++i) {
        const xyf::crash::Record& r = records[i];
        xyf::crash::Text t;
        xyf::crash::describe(r, wheres[i], t);
        printf("%s\n%s\n%s\n%s\n%s\n%s\n--\n", t.cause, t.name, t.at, t.from, t.seqstat, t.where);
    }
    return 0;
}
