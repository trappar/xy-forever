#ifndef XYF_TUTORIAL_HPP
#define XYF_TUTORIAL_HPP
#include <stdint.h>
#include "boot/changes.hpp"
#include "ui/frame.hpp"
#include "ui/menu.hpp"
// The interactive tutorial (docs/guide/menu.md "The tutorial"): offered once, after the first start's setup, and started from
// Settings. Ten steps on practice copies of Home, Sound packs and Review, which are drawn and answer keys with the pages'
// own code (menu.hpp) on a State of their own. Its rule: nothing done in it reaches the real setup. key() hands a key
// to that State only when the step asks for it, and what the State answers is carried out on the practice tables here; the
// caller gets nothing back but whether to draw. Pure: no storage, no stock call.
namespace xyf { namespace tutorial {
enum Page : uint32_t { off = 0, offer, steps, starting, play, end };
// How far it is, as menu.tutorial says it (protocol/v1.json).
enum Stage : uint32_t { none = 0, offered, runs, ended };
static const uint32_t step_count = 10, packs = 3;
static const uint32_t play_ms = 900, blink_ms = 140, starting_ms = 1600;
static const uint32_t follow_ms = 10000; // the install page asks about once a second
// The practice pages' tables: too large for the module (key_ui: XYF_TUTORIAL_BEGIN). begin() fills them.
struct Practice {
    menu::State menu;
    catalog::Catalog firmware; // My Custom Firmware, OP-XY 1.2.1
    changes::List changes;
    changes::Row change_rows[1 + packs]; // the startup firmware and the packs
    const char* pack_names[packs];
    uint32_t pack_kib[packs];
    uint8_t pack_flags[packs], pack_was; // pack_was: a bit for each that is on now
    ui::Band band;
};
struct State {
    Practice* practice; // the caller's, set once
    uint32_t page, step; // step: 0 to step_count - 1
    uint32_t since;      // starting: when it began; play: PLAY held since
    uint32_t blink;      // the band is white since
    bool holds, blinks;
    bool followed;       // the install page follows it: the last page sends back to the computer
    uint32_t asked;      // when that page last asked (0: never)
};
static inline bool shown(const State& t) { return t.page != off; }
void show_offer(State& t);
void begin(State& t);
static inline void leave(State& t) { t.page = off; }
static inline uint32_t stage(const State& t) {
    return t.page == off ? none : t.page == offer ? offered : t.page == end ? ended : runs;
}
// Whether the install page follows it, at now (ms).
static inline bool asks(const State& t, uint32_t now) { return t.asked && now - t.asked < follow_ms; }
// That page asked how far it is, at now (ms). Whether to draw again.
bool follow(State& t, uint32_t now);
// A key while it shows, at now (ms): whether to draw again. STOP ends it (page off).
bool key(State& t, uint32_t key, bool pressed, uint32_t now);
// Each pass: what goes on by itself. Whether to draw again.
bool pass(State& t, uint32_t now);
// Something else has the keys: PLAY's release would be missed. Whether to draw again.
bool end_hold(State& t);
// When pass() has something to do next (0: nothing waits), for the simulator's clock.
uint32_t due(const State& t);
// Something moves: PLAY's bar.
static inline bool moves(const State& t) { return t.page == play && t.holds; }
void set_band(State& t); // the band as the step has it (draw)
// The page, whole; chrome: the menu's own (its marks show on the offer only).
void draw(uint16_t* fb, State& t, const ui::Chrome& chrome);
// PLAY's bar over the page as fb holds it.
gfx::Span draw_play(uint16_t* fb, const State& t, uint32_t now, ui::Hold& h);
}}
#endif
