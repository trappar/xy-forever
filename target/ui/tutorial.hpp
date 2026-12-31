#ifndef XYF_TUTORIAL_HPP
#define XYF_TUTORIAL_HPP
#include <stdint.h>
#include "boot/changes.hpp"
#include "ui/frame.hpp"
#include "ui/menu.hpp"
#include "ui/mods_view.hpp"
#include "ui/motion.hpp"
// The interactive tutorial (docs/guide/menu.md "The tutorial"): offered once, after the first start's setup, and started from
// Settings. Eleven steps on practice copies of Home, Sound packs, Review and Mods, which are drawn and answer keys with the
// pages' own code (menu.hpp) on a State of their own. Its rule: nothing done in it reaches the real setup. key() hands a key
// to that State only when the step asks for it, and what the State answers is carried out on the practice tables here; the
// caller gets nothing back but whether to draw. Pure: no storage, no stock call.
namespace xyf { namespace tutorial {
static const char open_xy_version[] = "0.0.8"; // the current Open-XY, which the practice pages change to
enum Page : uint32_t { off = 0, offer, steps, making, starting, play, end }; // making: the changes
static const uint32_t step_count = 11, packs = 3;
static const uint32_t play_ms = 900, blink_ms = 140, making_ms = 700, starting_ms = 1600;
// The practice pages' tables: too large for the module (key_ui: XYF_TUTORIAL_BEGIN). begin() fills them.
struct Practice {
    menu::State menu;
    catalog::Catalog firmware; // OP-XY 1.2.1, Open-XY
    open_xy::Table mods;
    changes::List changes;
    const char* pack_names[packs];
    uint32_t pack_kib[packs];
    uint8_t pack_flags[packs], pack_was; // pack_was: a bit for each that is on now
    mods::Progress run;
    motion::Glide way;
    ui::Band band;
};
struct State {
    Practice* practice; // the caller's, set once
    uint32_t page, step; // step: 0 to step_count - 1
    uint32_t since;      // making, starting: when it began; play: PLAY held since
    uint32_t blink;      // the band is white since
    bool holds, blinks;
};
static inline bool shown(const State& t) { return t.page != off; }
void show_offer(State& t);
void begin(State& t);
static inline void leave(State& t) { t.page = off; }
// A key while it shows, at now (ms): whether to draw again. STOP ends it (page off).
bool key(State& t, uint32_t key, bool pressed, uint32_t now);
// Each pass: what goes on by itself. Whether to draw again.
bool pass(State& t, uint32_t now);
// Something else has the keys: PLAY's release would be missed. Whether to draw again.
bool end_hold(State& t);
// When pass() has something to do next (0: nothing waits), for the simulator's clock.
uint32_t due(const State& t);
// Something moves: PLAY's bar, or the changes being made.
static inline bool moves(const State& t) { return t.page == making || (t.page == play && t.holds); }
void set_band(State& t); // the band as the step has it (draw)
// The page, whole; chrome: the menu's own (its marks show on the offer only). progress: what fb holds of the progress
// screen (making: only what changed is drawn). The columns drawn.
gfx::Span draw(uint16_t* fb, State& t, const ui::Chrome& chrome, uint32_t now, mods::Frame& progress);
// PLAY's bar over the page as fb holds it.
gfx::Span draw_play(uint16_t* fb, const State& t, uint32_t now, ui::Hold& h);
}}
#endif
