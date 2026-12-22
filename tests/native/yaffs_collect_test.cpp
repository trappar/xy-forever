// When the idle menu collects /yaffs2's garbage blocks (target/link/yaffs_collect.hpp).
#include "doctest.h"
#include "link/yaffs_collect.hpp"
namespace yc = xy_forever::yaffs_collect;

TEST_CASE("the idle collection starts near yaffs's line, stops well above it, and takes only nearly empty blocks") {
    yc::Space s = {905, 464570, 128, 2218, 0, 900, 1000}; // a device after an evening of imports and deletes
    CHECK(yc::line(s) == 907);
    CHECK(yc::worth(s, false));
    s.erased = 907 + yc::start_above;
    CHECK_FALSE(yc::worth(s, false)); // stopped: a few writes do not start it again
    CHECK(yc::worth(s, true));
    s.erased = 907 + yc::stop_above;
    CHECK_FALSE(yc::worth(s, true));
    s.erased = 100;
    CHECK(yc::worth(s, true));
    const yc::Space full = s;
    s.garbage = 0;
    CHECK_FALSE(yc::worth(s, true));
    s = full;
    s.misses = yc::misses_max; // yaffs would take fuller blocks next
    CHECK_FALSE(yc::worth(s, true));
    s = full;
    s.refresh = 0; // yaffs would rewrite its oldest block next, live data and all
    CHECK_FALSE(yc::worth(s, true));
    s.refresh_period = 0; // it never does
    CHECK(yc::worth(s, true));
    s.block_chunks = 0;
    CHECK_FALSE(yc::worth(s, false));
}
TEST_CASE("a garbage block: full, at most 4 chunks in use that are not deleted") {
    CHECK(yc::garbage_block(5u << 20 | 128u << 10 | 124u));
    CHECK_FALSE(yc::garbage_block(5u << 20 | 128u << 10 | 123u));
    CHECK_FALSE(yc::garbage_block(4u << 20 | 1u << 10)); // still being written
    CHECK_FALSE(yc::garbage_block(0));
}
