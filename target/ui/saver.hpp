#ifndef XYF_SAVER_HPP
#define XYF_SAVER_HPP
#include <stdint.h>
#include "ui/frame.hpp"
#include "ui/gfx.hpp"
#include "ui/menu.hpp"
// the menu's screen saver (processor b: key_ui; the simulator drives the same). Header only, pure: times are
// the caller's millisecond clock (wrap-safe differences), no stock calls, no division.
// After timeout_ms (settings.json saver=, settings.hpp saver_ms; 0: off) with no key, knob or USB activity, the
// screen gives way to the infinity mark on black, moving diagonally half a pixel a picture (motion.hpp ticks, about 60 a
// second) and bouncing off the edges, its colour changing at each bounce. Any key press or knob turn ends it and does nothing
// else: that press, and its key's release, go nowhere (PLAY never boots from it); the menu then shows its current
// state. It runs only while nothing happens: a question or an error on screen (holds) and any work (USB work:
// key_ui's host_activity, a job, MTP traffic, and any serial request, HELLO and status included; a build or a
// content change on the device) count as activity: they end it and it starts again only after the idle time with
// none. So its frames never take time from a host's
// requests; battery.get alone is no activity, so a host that asks for the battery does not keep it off. Under the
// saver the menu's other redraws wait for the wake (key_ui: one full redraw then). A frame redraws only the mark's
// old and new boxes, by what its framebuffer holds (Drawn; draw: the columns it touched, for the cache flush).
// While the OP-XY powers the computer (battery.hpp) nobody may look at the menu for hours, so the saver says it too: two
// lines under the mark, in the menu's red (something is wrong), which move with it as one box, so no pixel stays lit.
namespace xyf { namespace saver {
static const uint32_t none = 0xffffffffu;
// A place is in half pixels, drawn a quarter pixel on: every picture is then a quarter and three quarters between
// pixels, as soft as the last (on whole and half pixels in turn the mark would flicker).
static const int step = 1;
#include "mark_large.ipp"
static const int mark_w = 96, mark_h = 53;   // the logo's mark, 1.5x (scripts/gen/mark_mask.py large)
static_assert(sizeof(mark_large_alpha) == ((mark_w + 1) >> 1) * ((mark_h + 1) >> 1), "saver mask size");
static const gfx::Mask mark = {mark_w, mark_h, mark_large_alpha};
// What moves: the mark, or the mark with the warning's lines (wide enough for both, tests/native/saver_test.cpp).
static const int warning_w = 208, warning_h = mark_h + 49;
static const char* const warning_lines[2] = {"powering your computer", "replug USB"};
static const uint32_t color_count = 5;
static const gfx::Color colors[color_count] = {gfx::accent, gfx::white, 0x867d, 0x9fd3, 0xfb56};
struct State {
    uint32_t on;      // the mark has the screen
    uint32_t since;   // the last activity
    uint32_t woke;    // the key whose press ended it: its release goes nowhere too (none: no such key)
    int32_t x, y, dx, dy;
    uint32_t color;   // colors[color]
    uint32_t warns;       // the warning's lines are under the mark
};
// What one framebuffer holds of it: on 0, nothing (the next frame there is full); the box there, in pixels.
struct Drawn {
    uint32_t on, warns;
    int32_t x, y;
};
static inline int box_w(const State& s) { return s.warns ? warning_w : mark_w; }
static inline int box_h(const State& s) { return s.warns ? warning_h : mark_h; }
// The last place of a box in it: a pixel is left for the part of it between pixels.
static inline int right(const State& s) { return 2 * (gfx::width - 1 - box_w(s)) + 1; }
static inline int bottom(const State& s) { return 2 * (gfx::height - 1 - box_h(s)) + 1; }
// The menu opened: off, idle from now, the mark in the middle (it continues from where it was at each start).
inline void start(State& s, uint32_t now) {
    s.on = 0;
    s.since = now;
    s.woke = none;
    s.warns = 0;
    s.x = right(s) >> 1;
    s.y = bottom(s) >> 1;
    s.dx = s.dy = step;
    s.color = 0;
}
// The warning came or went: the box changes its size around the mark's place, kept on the screen, and each
// framebuffer's next frame is full.
inline void warn(State& s, bool on) {
    if (on == (s.warns != 0)) return;
    const int by = warning_w - mark_w; // (half of it, in half pixels)
    s.x += on ? -by : by;
    s.warns = on ? 1u : 0u;
    s.x = s.x < 0 ? 0 : s.x > right(s) ? right(s) : s.x;
    s.y = s.y > bottom(s) ? bottom(s) : s.y;
}
// A key event, or a knob turn (key none, pressed). True: it goes nowhere else (it ended the saver, or it is the
// release of the key that did).
inline bool input(State& s, uint32_t key, bool pressed, uint32_t now) {
    s.since = now;
    if (s.on && pressed) {
        s.on = 0;
        s.woke = key;
        return true;
    }
    if (pressed || key == none || key != s.woke) return false;
    s.woke = none;
    return true;
}
// One step's move: a bounce turns at the edge and changes the colour.
inline void move(State& s) {
    bool bounced = false;
    if (s.x + s.dx < 0 || s.x + s.dx > right(s)) {
        s.dx = -s.dx;
        bounced = true;
    }
    if (s.y + s.dy < 0 || s.y + s.dy > bottom(s)) {
        s.dy = -s.dy;
        bounced = true;
    }
    s.x += s.dx;
    s.y += s.dy;
    if (bounced) s.color = s.color + 1 == color_count ? 0 : s.color + 1;
}
// Each menu pass. busy: a screen that stays (holds) or work runs: it ends the saver, idle starts again. True: the
// screen changes (it started, the mark moved, or busy or off ended it). steps: how far it moves, 0 while no picture is
// due.
inline bool pass(State& s, uint32_t now, uint32_t timeout_ms, bool busy, uint32_t steps) {
    if (busy || !timeout_ms) {
        s.since = now;
        if (!s.on) return false;
        s.on = 0;
        return true;
    }
    if (!s.on) {
        if (now - s.since < timeout_ms) return false;
        s.on = 1;
        return true;
    }
    for (uint32_t i = 0; i != steps; ++i) move(s);
    return steps != 0;
}
// The screens that stay (an error or a question): the trust question (asked), m2 held on Uninstall, storage
// unavailable (the main menu says how out).
inline bool holds(const menu::State& m, bool asked) {
    if (m.hold) return true;
    return asked || m.storage == menu::storage_unavailable;
}
// Moves the box w x h at (x, y) on by fx, fy quarter pixels in place, one pixel wider and higher for it. Its new column
// and row must be black, the pixels left of and above it too.
inline void nudge(uint16_t* fb, int x, int y, int w, int h, uint32_t fx, uint32_t fy) {
    for (int i = w; i >= 0; --i) { // from the right, so the column before is still as it was
        uint16_t* const col = fb + (gfx::width - 1 - x - i) * gfx::column_stride + y;
        const uint16_t* const before = col + gfx::column_stride;
        for (int j = 0; j != h; ++j)
            if (col[j] | (i ? before[j] : 0)) col[j] = ui::mixed(col[j], i ? before[j] : gfx::black, fx << 6);
        for (int j = h; j; --j)
            if (col[j] | col[j - 1]) col[j] = ui::mixed(col[j], col[j - 1], fy << 6);
        col[0] = ui::mixed(col[0], gfx::black, fy << 6);
    }
}
// The frame: black but the mark (and the warning under it). d: what the framebuffer holds, and then this frame: only the
// old box is cleared before the new one is drawn, or the whole screen the first time. Returns the columns touched.
inline gfx::Span draw(uint16_t* fb, const State& s, Drawn& d) {
    const int w = box_w(s), h = box_h(s), x = s.x >> 1, y = s.y >> 1;
    gfx::Span span = gfx::whole;
    if (!d.on || d.warns != s.warns) gfx::clear(fb, gfx::black);
    else {
        gfx::fill(fb, d.x, d.y, w + 1, h + 1, gfx::black);
        span.from = d.x < x ? d.x : x;
        span.to = (d.x > x ? d.x : x) + w;
    }
    gfx::draw_mask(fb, x + ((w - mark_w) >> 1), y, mark, colors[s.color < color_count ? s.color : 0]);
    for (int i = 0; s.warns && i != 2; ++i) {
        namespace font = ui::font;
        font::draw(fb, x + ((w - font::width(warning_lines[i], font::body)) >> 1), y + mark_h + 22 + i * 21,
                   warning_lines[i], font::body, ui::tone::red, gfx::black);
    }
    nudge(fb, x, y, w, h, 1 + 2 * (uint32_t(s.x) & 1u), 1 + 2 * (uint32_t(s.y) & 1u));
    d.on = 1;
    d.warns = s.warns;
    d.x = x;
    d.y = y;
    return span;
}
}}
#endif
