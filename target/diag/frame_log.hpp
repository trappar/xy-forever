#ifndef XYF_FRAME_LOG_HPP
#define XYF_FRAME_LOG_HPP
#include <stdint.h>
// #415: the menu loop's timing for the host, in milliseconds on the menu log's clock (key_ui.hpp Frames, diag.status
// block FRM1 version 3; `xyf-host frames`, scripts/device/paces.py). Measuring builds only (XYF_FRAME_LOG: xyf-build
// --xyf-frames; the product leaves it out and its verifier refuses it). Pure: times in, counters out
// (tests/native/frame_log_test.cpp). Two series: frame, from one frame sent to the next (a still screen sends none,
// so an idle wait is one long interval); input, from one key poll to the next (the menu loop's pass: the longest a
// key waits to be read). A hitch is an input gap over hitch_ms. Every interval over hitch_ms, either series, goes into
// a ring of the recent ones with the time it ended, so a host lines it up with the menu log. #416: an input gap's entry
// also names the part of that pass that took longest (its lap tag, key_ui.hpp Lap), in the kind's upper 12 bits.
namespace xyf { namespace frame_log {
static const uint32_t buckets = 8, ring = 32, hitch_ms = 50;
// Histogram buckets: under 20, 33, 50, 100, 200, 500, 1000 ms, then 1000 ms and over.
static const uint32_t bound_ms[buckets - 1] = {20, 33, 50, 100, 200, 500, 1000};
inline uint32_t bucket(uint32_t ms) {
    uint32_t b = 0;
    while (b != buckets - 1 && ms >= bound_ms[b]) ++b;
    return b;
}
enum Kind : uint16_t { kind_frame = 1, kind_input = 2 };
struct Entry {
    uint32_t at_ms;            // when the interval ended
    uint16_t gap_ms, kind;     // its length (65535: that or more), Kind | lap tag << 4
};
struct Series {
    uint32_t count, at_ms;     // samples taken (intervals: count - 1), the last one's time
    uint32_t last_ms, max_ms;  // the last interval, the longest
    uint32_t histogram[buckets];
};
struct Log {
    Series frame, input;
    uint32_t hitches;                             // input gaps over hitch_ms
    uint32_t key_ms; // the first press since the last frame that changed something (0: none)
    uint32_t key_latency_last, key_latency_max; // from that press to the frame that showed it
    uint32_t entries; // ring entries written: the newest is recent[(entries - 1) % ring]
    Entry recent[ring];
};
static_assert(sizeof(Log) == 2 * 48 + 5 * 4 + ring * 8, "Log layout");
inline void note(Log& l, Series& s, uint32_t kind, uint32_t now, uint32_t tag = 0) {
    if (s.count++) {
        const uint32_t gap = now - s.at_ms;
        s.last_ms = gap;
        if (gap > s.max_ms) s.max_ms = gap;
        ++s.histogram[bucket(gap)];
        if (gap > hitch_ms) {
            if (kind == kind_input) ++l.hitches;
            Entry& e = l.recent[l.entries++ % ring];
            e.at_ms = now;
            e.gap_ms = uint16_t(gap > 0xffffu ? 0xffffu : gap);
            e.kind = uint16_t(kind | (tag & 0xfffu) << 4);
        }
    }
    s.at_ms = now;
}
// A frame sent at now: it answers the press waiting since key_ms.
inline void frame(Log& l, uint32_t now) {
    note(l, l.frame, kind_frame, now);
    if (!l.key_ms) return;
    l.key_latency_last = now - l.key_ms;
    if (l.key_latency_last > l.key_latency_max) l.key_latency_max = l.key_latency_last;
    l.key_ms = 0;
}
// A key poll at now (once per menu loop pass); tag: the pass's longest part (#416).
inline void input(Log& l, uint32_t now, uint32_t tag = 0) { note(l, l.input, kind_input, now, tag); }
// A press (or a knob turn) that changed what the menu shows, read at now; the first one before the next frame counts.
inline void key(Log& l, uint32_t now) {
    if (!l.key_ms) l.key_ms = now ? now : 1u;
}
}}
#endif
