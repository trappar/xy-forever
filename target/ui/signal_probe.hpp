#ifndef XYF_SIGNAL_PROBE_HPP
#define XYF_SIGNAL_PROBE_HPP
#include <stdint.h>
// The panel's refresh signal, watched (the signal test build only, XYF_SIGNAL_PROBE; docs/operating/paces.md, "The
// refresh signal"): when the pin changes within watch_units, and what the changes say. Pin: display_sync.hpp's.
// Pure, static functions.
namespace xyf { namespace signal_probe {
static const uint32_t watch_units = 19531, max_changes = 12; // 50 ms: three refreshes, two changes each
struct Watch {
    uint32_t high, changes, at[max_changes]; // the level at first; how often it changed (more than kept), and when
};
template<class Pin> static inline void watch(Pin& pin, Watch& w) {
    const uint32_t start = pin.now();
    bool high = pin.high();
    w.high = high ? 1u : 0u;
    w.changes = 0;
    for (;;) {
        const bool now = pin.high();
        const uint32_t t = pin.now() - start;
        if (t >= watch_units) return;
        if (now == high) continue;
        high = now;
        if (w.changes < max_changes) w.at[w.changes] = t;
        ++w.changes;
    }
}
// All the watches so far: from one rise to the next, and how long it stays high; each the least and the most (0: none).
struct Sum {
    uint32_t rises, period_min, period_max, high_min, high_max, wild; // wild: watches with more changes than are kept
};
static inline void between(uint32_t v, uint32_t& low, uint32_t& high) {
    if (!low || v < low) low = v;
    if (v > high) high = v;
}
static inline void add(Sum& s, const Watch& w) {
    if (w.changes > max_changes) ++s.wild;
    const uint32_t n = w.changes < max_changes ? w.changes : max_changes, first = w.high ? 1u : 0u; // at[first]: a rise
    for (uint32_t i = first; i < n; i += 2) {
        ++s.rises;
        if (i + 1 < n) between(w.at[i + 1] - w.at[i], s.high_min, s.high_max);
        if (i + 2 < n) between(w.at[i + 2] - w.at[i], s.period_min, s.period_max);
    }
}
// DISPLAY's table: what the sum means.
enum Verdict : uint32_t { silent = 0, irregular, sync, fast };
static const char* const verdicts[] = {"never changes: leave the sync out", "irregular: leave the sync out",
                                       "every 16 to 17.5 ms: use the sync",
                                       "15 ms or less: a transfer must start after the pause"};
static inline Verdict verdict(const Sum& s) {
    if (!s.rises) return silent;
    if (s.wild || !s.period_min) return irregular;
    if (s.period_min >= 6250 && s.period_max <= 6836) return sync;
    return s.period_max <= 5859 && s.period_max - s.period_min < 400 ? fast : irregular;
}
}}
#endif
