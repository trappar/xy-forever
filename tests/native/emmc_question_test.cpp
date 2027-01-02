#include "doctest.h"
#include "ui/emmc_question.hpp"

namespace {
namespace es = xyf::emmc_status;
TEST_CASE("eMMC status: discard queued input and require a new physical press after the question") {
    es::Question q = {es::clearing, false};
    q.key(7, 1, false);
    q.phase = es::asking;
    q.key(7, 0, false);
    CHECK(q.phase == es::asking);
    q.key(7, 1, false);
    CHECK(q.phase == es::down);
    q.key(7, 0, false);
    CHECK(q.phase == es::confirmed);
}
TEST_CASE("eMMC status: injected input cannot start, complete or revive a decision") {
    for (unsigned i = 0; i != 3; ++i) {
        es::Question q = {es::asking, false};
        q.key(7, 1, i == 0);
        q.key(7, 0, i == 1);
        q.key(7, 1, i == 2);
        q.key(7, 0, false);
        CHECK(q.phase == es::cancelled);
    }
}
}
