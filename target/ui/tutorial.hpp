#ifndef XYF_TUTORIAL_HPP
#define XYF_TUTORIAL_HPP
#include <stdint.h>
#include "boot/changes.hpp"
#include "content/open_xy_mods.hpp"
#include "ui/frame.hpp"
#include "ui/menu.hpp"
// The tutorial (docs/guide/menu.md): a page of the website explains (xy-forever.trappar.com/tutorial), the OP-XY shows
// XY Forever's own pages with example data and says over menu.tutorial what was done on them (docs/protocol/cmd-tutorial.md).
// It is offered once, after the first start's setup, and started from Settings or by the website.
//
// The pages are drawn and answer keys with the real pages' own code (menu.hpp) on a State of their own. key() hands a key to
// that State only when the step has a use for it, and what the State answers is carried out on the practice tables here; the
// caller gets nothing back but whether to draw. So nothing done in it reaches the real setup. A step that ends with a
// control ends here, at once: the page may be slow or gone. Only the page starts the first step and goes on from it, as only
// it knows when enough was explained. Pure: no storage, no stock call.
namespace xyf { namespace tutorial {
// The steps, as the page numbers them. start: nothing yet; power: the OP-XY switched off and on, its own page again.
enum Step : uint32_t {
    start = 0,
    look_around,
    open_firmware,
    choose,
    open_mods,
    turn_mod,
    open_review,
    boot,
    power,
    steps
};
// How far it is, as menu.tutorial says it, like the four below (protocol/v1.json).
enum Stage : uint32_t { none = 0, runs, asks, stopped, over };
enum Page : uint32_t { page_wait = 0, page_home, page_firmware, page_mods, page_review };
enum Control : uint32_t { no_control = 0, turn_1 = 1, push_1 = 5, button_1 = 9, play = 13, stop = 14 }; // n: + n - 1
enum Chosen : uint32_t { chose_open_xy = 1, chose_mod = 2 };
static const uint32_t packs = 3, mods = 3;
static const uint32_t follow_ms = 10000; // without a request for this long, no page is there
static const uint32_t look_ms = 2500; // a page that looked within this opens the tutorial's page by itself
// The practice pages' tables: too large for the module (key_ui: XYF_TUTORIAL_BEGIN). begin() fills them.
struct Practice {
    menu::State menu;
    catalog::Catalog firmware; // OP-XY 1.2.1, Open-XY
    changes::List changes;
    changes::Row change_rows[2]; // the startup firmware, the mod
    const char* pack_names[packs];
    uint32_t pack_kib[packs];
    uint8_t pack_flags[packs];
    open_xy::Table mods;
};
struct State {
    Practice* practice; // the caller's, set once
    uint32_t stage, step;
    bool first;      // offered after the first setup: to leave it is to skip it
    bool linked;     // a page follows it
    uint32_t asked;  // when it last did
    uint32_t seen;   // look_around: a bit for each row of Home (menu.hpp MainItem) that was selected
    uint32_t control, uses; // the last control used in it, and how many were so far
    bool worked;     // that one did something in its step
    uint32_t opened; // how often it was opened
    bool looks;      // another page of the website looked whether it is open
    uint32_t looked; // when it last did
};
// What the page is told.
struct Report {
    uint32_t stage, step, page, line, chosen, seen, control, worked, uses, opened;
};
static inline bool shown(const State& t) { return t.stage == runs || t.stage == asks; }
// The waiting page is there, whose picture moves.
static inline bool waits(const State& t) { return shown(t) && (!t.linked || t.step == start || t.step == power); }
// Opens it on the waiting page; one that is open stays as it is.
void open(State& t, bool first);
void leave(State& t, uint32_t stage);
// The page has it begin a step: the practice pages are then as that step begins. From look_around to the next one, and for
// the step that runs already, they stay as they are.
void begin(State& t, uint32_t step);
// A page asked, at now (ms), also while it is not open. Whether to draw again.
bool follow(State& t, uint32_t now);
// A page that does not follow it looked, at now: it opens the tutorial's page once this is opened (opened counts that).
void look(State& t, uint32_t now);
bool page_comes(const State& t, uint32_t now);
void report(const State& t, Report& r);
// A key while it is open: whether to draw again.
bool key(State& t, uint32_t key, bool pressed);
// Each pass: whether to draw again. due: when it has something to do next (0: nothing waits), for the simulator's clock.
bool pass(State& t, uint32_t now);
uint32_t due(const State& t);
// The page, whole; chrome: the menu's own.
void draw(uint16_t* fb, State& t, const ui::Chrome& chrome);
}}
#endif
