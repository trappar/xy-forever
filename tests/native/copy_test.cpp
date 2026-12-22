// platform/copy.hpp: every alignment and length moves exactly its bytes.
#include "doctest.h"
#include "platform/copy.hpp"

TEST_CASE("a copy moves exactly its bytes whatever the alignment") {
    alignas(8) uint8_t from[96], to[96];
    for (uint32_t i = 0; i != 96; ++i) from[i] = uint8_t(i + 1);
    for (uint32_t a = 0; a != 4; ++a)
        for (uint32_t b = 0; b != 4; ++b)
            for (uint32_t n = 0; n != 72; ++n) {
                for (uint8_t& x : to) x = 0xee;
                xyf::bytes::copy(to + 8 + a, from + b, n);
                uint32_t wrong = 0;
                for (uint32_t i = 0; i != 96; ++i)
                    wrong += to[i] != (i >= 8 + a && i < 8 + a + n ? from[b + i - 8 - a] : 0xee);
                CHECK(wrong == 0);
            }
}
