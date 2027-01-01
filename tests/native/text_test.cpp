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

TEST_CASE("a directory name must match the complete string using only its recorded bytes") {
    using xyf_core::text::same;
    const char name[] = {'a', 'b', 'c'};
    CHECK(same(name, 3, "abc"));
    CHECK_FALSE(same(name, 3, "ABC"));
    CHECK_FALSE(same(name, 3, "ab"));
    CHECK_FALSE(same(name, 3, "abcd"));
    CHECK(same(name, 2, "ab"));
    CHECK(same(name, 0, ""));
}
