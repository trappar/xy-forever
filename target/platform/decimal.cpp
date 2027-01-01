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
}
