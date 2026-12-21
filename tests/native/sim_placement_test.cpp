#include "doctest.h"
#include "../../host/sim/placement.hpp"

#if defined(__linux__)
TEST_CASE("simulator: CPU placement never widens the caller's allowed set") {
    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    CPU_SET(1, &allowed);
    CHECK_FALSE(xyf_sim::worker_cpu(allowed, "gw0"));
    CHECK(CPU_COUNT(&allowed) == 1);
    CPU_SET(6, &allowed);
    CPU_SET(9, &allowed);
    const auto original = allowed;
    CHECK_FALSE(xyf_sim::worker_cpu(allowed, nullptr));
    CHECK_FALSE(xyf_sim::worker_cpu(allowed, "master"));
    CHECK_FALSE(xyf_sim::worker_cpu(allowed, "gw"));
    CHECK_FALSE(xyf_sim::worker_cpu(allowed, "gw2a"));
    CHECK(CPU_EQUAL(&allowed, &original));
    REQUIRE(xyf_sim::worker_cpu(allowed, "gw0"));
    CHECK(CPU_COUNT(&allowed) == 1);
    CHECK(CPU_ISSET(1, &allowed));
    allowed = original;
    REQUIRE(xyf_sim::worker_cpu(allowed, "gw1"));
    CHECK(CPU_COUNT(&allowed) == 1);
    CHECK(CPU_ISSET(6, &allowed));
    allowed = original;
    REQUIRE(xyf_sim::worker_cpu(allowed, "gw14"));
    CHECK(CPU_COUNT(&allowed) == 1);
    CHECK(CPU_ISSET(9, &allowed));
}
#endif
