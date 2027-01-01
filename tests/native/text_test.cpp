#include "doctest.h"
#include "text.hpp"
#include <string.h>

TEST_CASE("text copy keeps the terminator within the array or the given room") {
    using xyf_core::text::copy;
    char s[4] = {'a', 'b', 'c', 'd'};
    copy(s, "x", 0);
    CHECK(memcmp(s, "abcd", 4) == 0);
    copy(s, "");
    CHECK(memcmp(s, "\0bcd", 4) == 0);
    copy(s, "abc");
    CHECK(memcmp(s, "abc\0", 4) == 0);
    copy(s, "long");
    CHECK(memcmp(s, "lon\0", 4) == 0);
    copy(s, "other", 2);
    CHECK(memcmp(s, "o\0n\0", 4) == 0);
    copy(s, "x", 1);
    CHECK(s[0] == 0);
}
