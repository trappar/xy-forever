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
template<class Pin> static inline bool wait(State& s, Pin& pin) {
    if (s.misses >= give_up) return false;
    const uint32_t start = pin.now();
    while (!pin.high())
        if (pin.now() - start > limit) {
            ++s.misses;
            return false;
        }
    s.misses = 0;
    return true;
}
}}
#endif
