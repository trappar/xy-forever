// target/diag/frame_log.hpp (#415): the menu loop's frame and input intervals, hitches, key latency and the ring.
#include "doctest.h"
#include "diag/frame_log.hpp"
using namespace xyf::frame_log;

TEST_CASE("frame log: buckets at their bounds") {
    CHECK(bucket(0) == 0);
    CHECK(bucket(19) == 0);
    CHECK(bucket(20) == 1);
    CHECK(bucket(49) == 2);
    CHECK(bucket(50) == 3);
    CHECK(bucket(999) == 6);
    CHECK(bucket(1000) == 7);
    CHECK(bucket(0xffffffffu) == 7);
}

TEST_CASE("frame log: intervals from the second sample, hitches over 50 ms into the ring") {
    Log l = {};
    input(l, 1000);   // the first poll: no interval yet
    CHECK((l.input.count == 1 && l.input.max_ms == 0 && l.entries == 0));
    input(l, 1022);
    input(l, 1072);   // 50 ms: not over
    input(l, 1153, 0x123);   // 81 ms: a hitch, its pass's longest part (#416)
    CHECK((l.input.count == 4 && l.input.last_ms == 81 && l.input.max_ms == 81));
    CHECK((l.input.histogram[1] == 1 && l.input.histogram[3] == 2));
    CHECK((l.hitches == 1 && l.entries == 1));
    CHECK((l.recent[0].at_ms == 1153 && l.recent[0].gap_ms == 81 && l.recent[0].kind == (kind_input | 0x1230)));
    frame(l, 1000);
    frame(l, 71000);  // a still screen: one long frame interval, no hitch, saturated in the ring
    CHECK((l.frame.histogram[7] == 1 && l.hitches == 1 && l.entries == 2));
    CHECK((l.recent[1].gap_ms == 0xffff && l.recent[1].kind == kind_frame));
}

TEST_CASE("frame log: the ring keeps the last 32, across the clock's wrap") {
    Log l = {};
    uint32_t t = 0xffffff00u;
    input(l, t);
    for (uint32_t i = 0; i != ring + 3; ++i) input(l, t += 60);
    CHECK((l.entries == ring + 3 && l.hitches == ring + 3 && l.input.max_ms == 60));
    CHECK(l.recent[(l.entries - 1) % ring].at_ms == t);
}

TEST_CASE("frame log: the first press before a frame counts, the frame answers it") {
    Log l = {};
    key(l, 500);
    key(l, 510);      // a second press before the frame: the first one's wait counts
    frame(l, 530);
    CHECK((l.key_latency_last == 30 && l.key_latency_max == 30 && l.key_ms == 0));
    frame(l, 600);    // no press waiting: unchanged
    CHECK(l.key_latency_last == 30);
    key(l, 0);        // at time 0 still waits (1)
    frame(l, 9);
    CHECK((l.key_latency_last == 8 && l.key_latency_max == 30));
}
