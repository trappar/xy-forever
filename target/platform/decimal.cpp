#include "platform/decimal.hpp"
namespace xyf {
// No libgcc on the device. At most nine subtractions per digit.
uint32_t decimal_digits(char* out, uint32_t v) {
    static const uint32_t tens[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
                                      10000u,      1000u,      100u,      10u,      1u};
    uint32_t n = 0;
    for (uint32_t k = 0; k != 10; ++k) {
        char d = '0';
        while (v >= tens[k]) {
            v -= tens[k];
            ++d;
        }
        if (d != '0' || n || k == 9) out[n++] = d;
    }
    return n;
}

uint32_t decimal_text(char* out, uint32_t v) {
    const uint32_t n = decimal_digits(out, v);
    out[n] = 0;
    return n;
}

void decimal_steps(char* out, uint32_t step, uint32_t total) {
    const uint32_t n = decimal_digits(out, step > 9999 ? 9999 : step);
    out[n] = '/';
    decimal_text(out + n + 1, total > 9999 ? 9999 : total);
}

void size_text(char* out, uint32_t kib_value) {
    uint32_t whole = kib_value >> 10, tenth = ((kib_value & 1023u) * 10u) >> 10, n = 0;
    const bool mib = whole != 0, gib = whole >= 1024;
    if (gib) {
        tenth = ((whole & 1023u) * 10u) >> 10;
        whole >>= 10;
    } else if (!mib) whole = kib_value;
    char digits[10];
    const uint32_t d = decimal_digits(digits, whole);
    for (uint32_t i = 0; i != d; ++i) {
        if (i && (d - i == 3 || d - i == 6)) out[n++] = ',';
        out[n++] = digits[i];
    }
    if (mib && d < 3) {
        out[n++] = '.';
        out[n++] = char('0' + tenth);
    }
    const char* unit = gib ? " GiB" : mib ? " MiB" : " KiB";
    while (*unit) out[n++] = *unit++;
    out[n] = 0;
}
// The same, never less than it is: what is missing, or to be freed.
void size_text_up(char* out, uint32_t kib_value) {
    size_text(out, kib_value + (kib_value < 1024u               ? 0u :
                                kib_value < (100u << 10) - 102u ? 102u :
                                kib_value < (1023u << 10)       ? 1023u :
                                                                  104857u));
}
}
