#ifndef XYF_MOTION_HPP
#define XYF_MOTION_HPP
#include <stdint.h>
// How a screen that moves by itself moves (key_ui_pace.ipp and key_ui_keys.ipp say when; the hold on Uninstall, the progress, the light of
// "almost there" and "checking storage", the screen saver). Each picture shows where things are at its own time, never a
// step more than the last one. Times are in units of 1024 cycles (390625 a second) for the pace, in ms for what is drawn.
// Pure and header-only: static functions (an inline, weak function is a register call on Blackfin).
namespace xyf { namespace motion {
// A picture of the display, 1/60 s: it refreshes about 60 times a second, and a transfer takes 15.1 ms of that.
static const uint32_t tick = 6510;
// Sending in step with the display (display_sync.hpp) only: how long before the tick ends a picture is drawn.
static const uint32_t lead = 1560; // 4 ms
// The paces: units from one picture to the next. full: every picture the display can take. work: while B does the work
// the screen shows. rest: the same with only the lamp's pulse to show. dots, transfer: a computer sends or reads files, whose
// speed comes first: a picture of dots, which costs little, and the rest. While something runs they are the most there can be (key_ui_pace.ipp).
enum Pace : uint32_t { still = 0, full = tick, work = 7812, rest = 15625, dots = 19531, transfer = 39062 };
// The ticks since the last picture, at least one: what a screen that moves by the picture (the saver) goes on by. One a
// picture while they come regularly, whatever the display's own exact rate, more after a gap (at most 8).
static inline uint32_t ticks(uint32_t units) {
    uint32_t n = 1;
    while (n != 8 && units >= tick + tick / 2) units -= tick, ++n;
    return n;
}
// The way to a new place takes glide_ms, quick at first: from (0) to 256 at ms since it began.
static const uint32_t glide_ms = 256;
static inline uint32_t eased(uint32_t ms) {
    if (ms >= glide_ms) return 256;
    const uint32_t rest = glide_ms - ms;
    return 256u - (rest * rest >> 8);
}
// 0 to 256, slow at both ends (u 0..256).
static inline uint32_t smooth(uint32_t u) { return u * u * (768u - 2u * u) >> 16; }
// A slow pulse's level at ms: 0 at the start, 256 half a period on, softly between.
static const uint32_t pulse_ms = 1024;
static inline uint32_t pulse(uint32_t ms) {
    const uint32_t at = ms & (pulse_ms - 1);
    return smooth((at < pulse_ms / 2 ? at : pulse_ms - at) >> 1);
}
// A value that glides to its goal: never past it, never back while the goal only grows.
struct Glide {
    uint32_t from, to, since, on; // on 0: nothing shown yet, so the first goal is where it is at once
};
static inline uint32_t place(const Glide& g, uint32_t now) {
    return g.from + ((g.to - g.from) * eased(now - g.since) >> 8);
}
// The goal at now; at_once (or a goal that went back): no way there. True when it changed.
static inline bool head_for(Glide& g, uint32_t to, uint32_t now, bool at_once) {
    if (g.on && to == g.to && !at_once) return false;
    const bool changed = !g.on || to != g.to;
    const uint32_t at = g.on ? place(g, now) : to;
    g.from = at_once || !g.on || at > to ? to : at;
    g.to = to;
    g.since = now;
    g.on = 1;
    return changed;
}
}}
#endif
