// What the menu reads of Open-XY's core before it starts it (target/content/open_xy_core.hpp), on a package made here.
#include "content/open_xy_core.hpp"
#include "doctest.h"
#include <vector>
using namespace xyf::open_xy_core;
namespace {
void put(std::vector<uint8_t>& d, uint32_t at, uint32_t v) {
    for (uint32_t i = 0; i != 4; ++i) d[at + i] = uint8_t(v >> 8 * i);
}
// Two sections, SUMS then EDIT, whose first word is number.
std::vector<uint8_t> core(uint32_t number) {
    std::vector<uint8_t> d(96);
    put(d, 0, magic);
    put(d, 4, format);
    put(d, 8, 96);
    put(d, 12, 0x11223344);
    put(d, 16, 2);
    put(d, 28, kind_core);
    put(d, 32, 0x534d5553); // SUMS
    put(d, 36, 64);
    put(d, 40, 16);
    put(d, 48, edit_tag);
    put(d, 52, 80);
    put(d, 56, 16);
    put(d, 80, number);
    return d;
}
}
TEST_CASE("a core's firmware number; none for a file that is no whole core") {
    std::vector<uint8_t> d = core(7);
    const uint32_t n = uint32_t(d.size());
    CHECK(firmware(d.data(), n) == 7);
    CHECK(firmware(d.data(), n - 1) == 0); // cut short
    CHECK(firmware(d.data(), 31) == 0);
    const uint32_t bad[][2] = {
        {0, 0},          // not a package
        {4, 5},          // another format
        {28, 5},         // an extension
        {16, 5},         // more sections than the file holds
        {48, 0},         // no EDIT
        {52, 93},        // EDIT past the end
        {52, 0xfffffff0}, {56, 17}, {56, 3},
    };
    for (const auto& b : bad) {
        d = core(7);
        put(d, b[0], b[1]);
        CHECK(firmware(d.data(), n) == 0);
    }
}
TEST_CASE("the header's checksum, its word zeroed for the check") {
    std::vector<uint8_t> d = core(1);
    CHECK(take_crc(d.data()) == 0x11223344);
    CHECK(word(d.data() + 12) == 0);
}
