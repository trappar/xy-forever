#ifndef XYF_DECIMAL_HPP
#define XYF_DECIMAL_HPP
#include <stdint.h>
namespace xyf {
// Unsigned decimal without division. Both return the digit count.
// Up to 10 bytes, no NUL (a field inside a longer string).
uint32_t decimal_digits(char* out, uint32_t v);
// Up to 11 bytes including the NUL.
uint32_t decimal_text(char* out, uint32_t v);
// Step and total as "2/12", each capped at 9999 as in the menu log. Up to 10 bytes including the NUL.
void decimal_steps(char* out, uint32_t step, uint32_t total);
// Menu sizes in KiB below 1 MiB, MiB below 1 GiB, then GiB. One decimal below 100 MiB or 100 GiB.
// Both take KiB and a 16-byte buffer. Round down for sizes, up for space to free.
void size_text(char* out, uint32_t kib_value);
void size_text_up(char* out, uint32_t kib_value);
}
#endif
