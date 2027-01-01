#include "doctest.h"
#include "ui/gfx.hpp"
#include <vector>

TEST_CASE("filled rectangles clip to the visible rows and columns") {
    using namespace xyf::gfx;
    std::vector<Color> fb(framebuffer_halfwords, grey), expected = fb;
    fill(fb.data(), -2, -1, 3, 2, white);
    expected[(width - 1) * column_stride] = white;
    fill(fb.data(), width - 1, height - 1, 4, 3, black);
    expected[height - 1] = black;
    CHECK(fb == expected);

    fill(fb.data(), 0, -10, width, 10, white);
    fill(fb.data(), 0, height, width, column_stride - height, white);
    fill(fb.data(), 0, 1, width, 0, white);
    fill(fb.data(), width, 0, 1, height, white);
    CHECK(fb == expected);
}
