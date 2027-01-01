#ifndef XYF_DISPLAY_SYNC_HPP
#define XYF_DISPLAY_SYNC_HPP
#include <stdint.h>
// Sending a picture in step with the display (XYF_DISPLAY_SYNC; docs/hardware/display.md, "In step with the display"):
// the panel holds a pin high between two of its refreshes, and a transfer that starts then stays ahead of the refresh, so
// no picture tears. The pin is only read, never an interrupt or a latch. Each wait ends by the clock, and a pin that
// never moves is given up until the next start.
// Pin: high() reads the pin, now() the clock (motion.hpp's units). Static functions, as motion.hpp's.
namespace xyf { namespace display_sync {
static const uint32_t limit = 7812, give_up = 4; // 20 ms; the misses in a row after which nothing waits any more
struct State {
    uint32_t misses;
};
// True: the pin is high, send now. False: it did not come, send anyway.
template<class Pin> static inline bool wait(State& s, Pin& pin, uint32_t budget = limit, bool edge = false) {
    if (s.misses >= give_up) return false;
    const uint32_t start = pin.now();
    // Require a low before the first rise so a pin stuck high cannot set the pace.
    do {
        if (!pin.high()) edge = false;
        else if (!edge) {
            s.misses = 0;
            return true;
        }
    } while (pin.now() - start < budget);
    ++s.misses;
    return false;
}

// Acquire once at the start of PLAY. Then allow 18 ms from the PREVIOUS transfer, including drawing and all
// work in between. A late frame goes straight out instead of waiting a second refresh for the next pulse.
static const uint32_t play_period = 7031;
template<class Pin> static inline bool play(State& s, Pin& pin, bool first, uint32_t previous) {
    if (s.misses >= give_up) return false;
    const uint32_t elapsed = first ? 0u : pin.now() - previous;
    if (elapsed >= play_period) {
        ++s.misses;
        return false;
    }
    return wait(s, pin, play_period - elapsed, first || s.misses != 0);
}
}}
#endif
