#ifndef XYF_SAVER_HPP
#define XYF_SAVER_HPP
#include <stdint.h>
#include "ui/frame.hpp"
#include "ui/gfx.hpp"
#include "ui/menu.hpp"
// the menu's screen saver (processor b: key_ui; the simulator drives the same). Header only, pure: times are
// the caller's millisecond clock (wrap-safe differences), no stock calls, no division.
// After timeout_ms (settings.json saver=, settings.hpp saver_ms; 0: off) with no key, knob or USB activity, the
// screen gives way to the infinity mark on black, moving diagonally step px every frame_ms (about 30 frames a second)
// and bouncing off the edges, its colour changing at each bounce. Any key press or knob turn ends it and does nothing
// else: that press, and its key's release, go nowhere (PLAY never boots from it); the menu then shows its current
// state. It runs only while nothing happens: a question or an error on screen (holds) and any work (USB work:
// key_ui's host_activity, a job, MTP traffic, and any serial request, HELLO and status included; a build or a
// content change on the device) count as activity: they end it and it starts again only after the idle time with
// none. So its frames (each blocks the menu loop ~15 ms in the stock transfer) never take time from a host's
// requests; battery.get alone is no activity, so a host that asks for the battery does not keep it off. Under the
// saver the menu's other redraws wait for the wake (key_ui: one full redraw then). A frame after the first redraws only
// the mark's old and new boxes (draw: the columns it touched, for the cache flush).
// While the OP-XY powers the computer (battery.hpp) nobody may look at the menu for hours, so the saver says it too: two
// lines under the mark, in the menu's accent colour, which move with it as one box, so no pixel stays lit.
namespace xyf { namespace saver {
static const uint32_t frame_ms = 33, none = 0xffffffffu;
static const int step = 1;
#include "mark_large.ipp"
static const int mark_w = 96, mark_h = 53;   // the logo's mark, 1.5x (scripts/gen/mark_mask.py large)
static_assert(sizeof(mark_large_alpha) == mark_w * mark_h, "saver mask size");
static const gfx::Mask mark = {mark_w, mark_h, mark_large_alpha};
// What moves: the mark, or the mark with the warning's lines (wide enough for both, tests/native/saver_test.cpp).
static const int warning_w = 208, warning_h = mark_h + 49;
static const char* const warning_lines[2] = {"powering your computer", "replug USB"};
static const int max_x = gfx::width - mark_w, max_y = gfx::height - mark_h;
static const uint32_t color_count = 5;
static const gfx::Color colors[color_count] = {gfx::accent, gfx::white, 0x867d, 0x9fd3, 0xfb56};
struct State {
    uint32_t on;      // the mark has the screen
    uint32_t since;   // the last activity
    uint32_t moved;   // the last frame
    uint32_t woke;    // the key whose press ended it: its release goes nowhere too (none: no such key)
    int32_t x, y, dx, dy;
    uint32_t color;   // colors[color]
    // What the framebuffer holds of it (draw): drawn 0: nothing yet (the next frame is full); the mark's box there.
    uint32_t drawn;
    int32_t drawn_x, drawn_y;
    const uint16_t* drawn_fb;
    uint32_t warns; // the warning's lines are under the mark
};
static inline int box_w(const State& s) { return s.warns ? warning_w : mark_w; }
static inline int box_h(const State& s) { return s.warns ? warning_h : mark_h; }
// The columns a frame touched, from..to (inclusive).
struct Span {
    int from, to;
};
// The menu opened: off, idle from now, the mark in the middle (it continues from where it was at each start).
inline void start(State& s, uint32_t now) {
    s.on = 0;
    s.since = s.moved = now;
    s.woke = none;
    s.x = max_x / 2;
    s.y = max_y / 2;
    s.dx = s.dy = step;
    s.color = 0;
    s.drawn = 0;
    s.drawn_x = s.drawn_y = 0;
    s.drawn_fb = 0;
    s.warns = 0;
}
// The warning came or went: the box changes its size around the mark's place, kept on the screen, and the next frame is
// full.
inline void warn(State& s, bool on) {
    if (on == (s.warns != 0)) return;
    const int by = (warning_w - mark_w) >> 1;
    s.x += on ? -by : by;
    s.warns = on ? 1u : 0u;
    const int right = gfx::width - box_w(s), bottom = gfx::height - box_h(s);
    s.x = s.x < 0 ? 0 : s.x > right ? right : s.x;
    s.y = s.y > bottom ? bottom : s.y;
    s.drawn = 0;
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
// One frame's move: a bounce turns at the edge and changes the colour.
inline void move(State& s) {
    bool bounced = false;
    const int right = gfx::width - box_w(s), bottom = gfx::height - box_h(s);
    if (s.x + s.dx < 0 || s.x + s.dx > right) {
        s.dx = -s.dx;
        bounced = true;
    }
    if (s.y + s.dy < 0 || s.y + s.dy > bottom) {
        s.dy = -s.dy;
        bounced = true;
    }
    s.x += s.dx;
    s.y += s.dy;
    if (bounced) s.color = s.color + 1 == color_count ? 0 : s.color + 1;
}
// Each menu pass. busy: a screen that stays (holds) or work runs: it ends the saver, idle starts again. True: the
// screen changes (it started, the mark moved, or busy or off ended it). Frames keep their average rate (a late one
// does not delay the next) unless more than one is missed.
inline bool pass(State& s, uint32_t now, uint32_t timeout_ms, bool busy) {
    if (busy || !timeout_ms) {
        s.since = now;
        if (!s.on) return false;
        s.on = 0;
        return true;
    }
    if (!s.on) {
        if (now - s.since < timeout_ms) return false;
        s.on = 1;
        s.moved = now;
        s.drawn = 0; // the menu was on screen: the first frame is full
        return true;
    }
    if (now - s.moved < frame_ms) return false;
    s.moved = now - s.moved < 2 * frame_ms ? s.moved + frame_ms : now;
    move(s);
    return true;
}
// The screens that stay (an error or a question): the trust question (asked), m4 held on Changes or Uninstall (the hold band), storage
// unavailable (the main menu says how out).
inline bool holds(const menu::State& m, bool asked) {
    if (m.hold) return true;
    return asked || m.storage == menu::storage_unavailable;
}
// The frame: black but the mark (and the warning under it). full (or the first frame, or another framebuffer): the whole
// screen; else only the old box is cleared before the new one is drawn. Returns the columns touched.
inline Span draw(uint16_t* fb, State& s, bool full) {
    full = full || !s.drawn || s.drawn_fb != fb;
    const int w = box_w(s);
    Span span = {0, gfx::width - 1};
    if (full) gfx::clear(fb, gfx::black);
    else {
        gfx::fill(fb, s.drawn_x, s.drawn_y, w, box_h(s), gfx::black);
        span.from = s.drawn_x < s.x ? s.drawn_x : s.x;
        span.to = (s.drawn_x > s.x ? s.drawn_x : s.x) + w - 1;
    }
    gfx::draw_mask(fb, s.x + ((w - mark_w) >> 1), s.y, mark, colors[s.color < color_count ? s.color : 0]);
    for (int i = 0; s.warns && i != 2; ++i) {
        namespace font = ui::font;
        font::draw(fb, s.x + ((w - font::width(warning_lines[i], font::body)) >> 1), s.y + mark_h + 22 + i * 21,
                   warning_lines[i], font::body, ui::tone::accent, gfx::black);
    }
    s.drawn = 1;
    s.drawn_x = s.x;
    s.drawn_y = s.y;
    s.drawn_fb = fb;
    return span;
}
}}
#endif
