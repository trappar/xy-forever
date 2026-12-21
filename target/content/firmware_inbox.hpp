#ifndef XYF_FIRMWARE_INBOX_HPP
#define XYF_FIRMWARE_INBOX_HPP
#include <stdint.h>
// A catalog preview is not admission. Only the import may publish the OS or its content.
namespace xyf { namespace firmware_inbox {
struct Preview {
    char id[32], version[32];
};
static inline bool preview(const uint8_t* h, uint32_t size, Preview& p) {
    if (size < 0x45 || h[0] != 0xba || h[1] != 0xbe || h[2] != 0xca || h[3] != 0xfe || h[64] != 0xbe || h[65] != 0xef ||
        h[66] != 0xca || h[67] != 0xfe || h[68] != 1)
        return false;
    uint32_t fields[4];
    for (uint32_t i = 0; i < 4; ++i) fields[i] = uint32_t(h[8 + 2 * i]) | uint32_t(h[9 + 2 * i]) << 8;
    const bool compact = !fields[3] && fields[0] < 10 && fields[1] < 10 && fields[2] < 10;
    char* id = p.id;
    char* version = p.version;
    for (const char* s = "opxy-"; *s; ++s) *id++ = *s;
    for (uint32_t i = 0; i < (fields[3] ? 4u : 3u); ++i) {
        if (i && !compact) *id++ = '-';
        if (i) *version++ = i == 3 ? '+' : '.';
        uint32_t value = fields[i];
        bool started = false;
        const uint16_t places[5] = {10000, 1000, 100, 10, 1};
        for (uint32_t place : places) {
            char digit = '0';
            while (value >= place) {
                ++digit;
                value -= place;
            }
            if (started || digit != '0' || place == 1) {
                started = true;
                *version++ = *id++ = digit;
            }
        }
    }
    *id = *version = 0;
    return true;
}
}}
#endif
