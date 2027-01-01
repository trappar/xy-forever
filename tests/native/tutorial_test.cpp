// target/ui/tutorial.hpp: the tutorial's steps, and that only what a step asks for does anything.
#include "doctest.h"
#include "ui/tutorial.hpp"
#include <stdint.h>
using namespace xyf;

namespace {
tutorial::Practice practice;
tutorial::State lesson = {&practice, 0, 0, 0, 0, false, false, false, false, false, 0};
uint32_t now_ms;
const uint32_t m1 = menu::key_track1, m2 = m1 + 1, m4 = m1 + 3, knob1 = menu::key_knob1;
void press(uint32_t k) {
    tutorial::key(lesson, k, true, now_ms);
    tutorial::key(lesson, k, false, now_ms);
}
void turn(uint32_t knob, int rows) {
    for (int i = rows < 0 ? -rows : rows; i; --i) tutorial::key(lesson, menu::turn_key(knob, rows > 0), true, now_ms);
}
void later(uint32_t by) {
    now_ms += by;
    tutorial::pass(lesson, now_ms);
}
// The asked keys, up to stop'th.
const uint32_t moves = 13;
void go(uint32_t stop) {
    now_ms = 1000;
    tutorial::begin(lesson);
    for (uint32_t i = 0; i != stop; ++i) {
        switch (i) {
        case 0:
            tutorial::key(lesson, menu::key_play, true, now_ms);
            later(tutorial::play_ms);
            tutorial::key(lesson, menu::key_play, false, now_ms);
            break;
        case 1: later(tutorial::opened_ms); break;
        case 2: turn(1, 2); break;
        case 3: turn(1, -2); break;
        case 4: turn(2, 1); break;
        case 5: turn(1, 1); break;
        case 6: press(knob1); break;
        case 7: press(knob1); break;
        case 8: press(m1); break;
        case 9: press(m1); break;
        case 10: turn(1, 1); break;
        case 11: press(m2); break;
        case 12: press(m4); break;
        }
    }
}
}  // namespace

TEST_CASE("the tutorial: each step ends with what it asks for, on the practice copies") {
    static const uint8_t step[moves + 1] = {0, 0, 1, 2, 3, 4, 4, 5, 6, 7, 8, 8, 9, 9};
    for (uint32_t i = 0; i <= moves; ++i) {
        CAPTURE(i);
        go(i);
        CHECK(lesson.step == step[i]);
        CHECK(lesson.page == (i == 0     ? tutorial::play :
                              i == 1     ? tutorial::opened :
                              i == moves ? tutorial::end :
                                           tutorial::steps));
        CHECK_FALSE(lesson.blinks);
    }
    REQUIRE(practice.changes.count == 1); // the firmware; the sound pack is undone
    CHECK(practice.changes.rows[0].kind == changes::k_startup);
    press(m1); // again
    CHECK((lesson.page == tutorial::play && lesson.step == 0 && !practice.changes.count));
}

TEST_CASE("the tutorial: PLAY counts once it was held long enough") {
    go(0);
    tutorial::key(lesson, menu::key_play, true, now_ms);
    later(tutorial::play_ms - 1);
    CHECK((lesson.page == tutorial::play && tutorial::moves(lesson)));
    tutorial::key(lesson, menu::key_play, false, now_ms); // let go: from the start again
    later(5000);
    CHECK((lesson.page == tutorial::play && !tutorial::moves(lesson)));
    tutorial::key(lesson, menu::key_play, true, now_ms);
    CHECK(tutorial::end_hold(lesson)); // covered by another screen meanwhile
    later(5000);
    CHECK(lesson.page == tutorial::play);
    tutorial::key(lesson, menu::key_play, true, now_ms);
    later(tutorial::play_ms);
    CHECK(lesson.page == tutorial::opened);
    go(0); // held to the end, but the release is read before any pass: not let go too early
    tutorial::key(lesson, menu::key_play, true, now_ms);
    CHECK(tutorial::key(lesson, menu::key_play, false, now_ms + tutorial::play_ms));
    CHECK((lesson.page == tutorial::opened && !lesson.holds));
}

namespace {
bool asks(uint32_t step, uint8_t control, uint8_t number) {
    tutorial::set_band(lesson);
    return lesson.step == step && practice.band.control == control && practice.band.number == number;
}
}
TEST_CASE("the tutorial: whoever turns past a row can turn back") {
    go(2);
    CHECK(asks(1, ui::control_turn, 1));
    CHECK(practice.band.about == ui::about_page);
    turn(1, 1);
    CHECK((asks(1, ui::control_turn, 1) && practice.band.about == ui::about_row));
    turn(1, 9); // past settings
    CHECK(asks(2, ui::control_none, 1));
    turn(1, -9);
    CHECK(asks(3, ui::control_turn, 2));
    turn(1, 1); // off the firmware's row: back to it first
    CHECK(asks(3, ui::control_none, 1));
    turn(2, 1);
    CHECK((asks(3, ui::control_turn, 1) && lesson.blinks && !practice.changes.count)); // stuck: the control is named
    turn(1, -1);
    CHECK_FALSE(lesson.helps);
    turn(2, 1);
    CHECK(asks(4, ui::control_none, 1));
    turn(1, 2);
    CHECK(asks(4, ui::control_none, 1));
    turn(1, -1);
    CHECK(asks(4, ui::control_push, 1));
    press(knob1);
    turn(1, 2); // another pack: not the one the steps are about
    CHECK(asks(5, ui::control_none, 1));
    press(knob1);
    CHECK((asks(5, ui::control_turn, 1) && practice.changes.count == 1));
    turn(1, -1);
    CHECK(asks(5, ui::control_turn, 1)); // not there yet: the help stays
    turn(1, -1);
    CHECK(asks(5, ui::control_push, 1));
    press(m1 + 2); // button 3 turns it on too
    press(m1);
    press(m1);
    CHECK((asks(8, ui::control_none, 1) && practice.changes.count == 2)); // the firmware is selected
    press(m2);
    CHECK((asks(8, ui::control_turn, 1) && practice.changes.count == 2));
    turn(1, 9);
    CHECK(asks(8, ui::control_none, 2));
}

TEST_CASE("the tutorial: the control is named after a while without a move") {
    go(3);
    const uint32_t from = now_ms;
    CHECK(tutorial::due(lesson) == from + tutorial::help_ms);
    later(tutorial::help_ms - 1);
    CHECK(asks(2, ui::control_none, 1));
    turn(1, 1); // at the last row: no move
    CHECK(tutorial::due(lesson) == from + tutorial::help_ms);
    turn(1, -1); // one: from the start again
    CHECK(tutorial::due(lesson) == now_ms + tutorial::help_ms);
    now_ms += tutorial::help_ms;
    CHECK(tutorial::pass(lesson, now_ms));
    CHECK((asks(2, ui::control_turn, 1) && !tutorial::due(lesson) && !lesson.blinks));
    CHECK_FALSE(tutorial::pass(lesson, now_ms + tutorial::help_ms));
    turn(1, -1);
    CHECK((asks(3, ui::control_turn, 2) && !tutorial::due(lesson))); // it names its control at once
}

TEST_CASE("the tutorial: random keys never get it stuck, and what the band asks leads to its end") {
    uint32_t seed = 7919;
    const auto random = [&seed](uint32_t n) { return (seed = uint32_t(uint64_t(seed) * 48271u % 2147483647u)) % n; };
    for (uint32_t run = 0; run != 150; ++run) {
        CAPTURE(run);
        go(0);
        uint32_t asked = 0;
        for (; lesson.page != tutorial::end && asked != 200; ++asked) {
            for (uint32_t k = random(5); k && lesson.page != tutorial::end; --k) {
                const uint32_t what = random(10);
                if (what < 4) turn(1 + random(2), random(2) ? 1 : -1);
                else if (what < 6) press(knob1 + random(2));
                else if (what < 9) press(m1 + random(4));
                else later(tutorial::help_ms);
            }
            if (lesson.page == tutorial::end) break;
            if (lesson.page == tutorial::opened) {
                later(tutorial::opened_ms);
                continue;
            }
            tutorial::key(lesson, menu::key_shift, true, now_ms); // (does nothing)
            lesson.helps = true; // its control, whatever it says
            tutorial::set_band(lesson);
            const ui::Band& b = practice.band;
            const menu::State& m = practice.menu;
            if (b.control == ui::control_play) {
                tutorial::key(lesson, menu::key_play, true, now_ms);
                later(tutorial::play_ms);
                tutorial::key(lesson, menu::key_play, false, now_ms);
            } else if (b.control == ui::control_push) press(knob1 + b.number - 1);
            else if (b.control == ui::control_button) press(m1 + b.number - 1);
            else if (b.number == 2) turn(2, 1);
            else { // down to settings, up to the firmware or the pack; the one below on Review; to the packs from either side
                uint32_t rows[menu::main_items];
                const uint32_t at = menu::home_index(m, rows, menu::home_rows(m, rows));
                turn(1, lesson.step == 1 || lesson.step == 8 || (lesson.step == 4 && !at) ? 1 : -1);
            }
        }
        CHECK(lesson.page == tutorial::end);
    }
}

TEST_CASE("the tutorial: every other key only makes the band blink, STOP leaves from everywhere") {
    static uint32_t keys[80], count = 0;
    for (uint32_t k = 0; k != 64; ++k) keys[count++] = k;
    for (uint32_t knob = 1; knob != 5; ++knob)
        for (int on = 0; on != 2; ++on) keys[count++] = menu::turn_key(knob, on != 0);
    // what works besides the step's own key: knob 1, which moves through the rows
    static const uint32_t asked[moves + 1] = {menu::key_play, 99, 0, 0, 0, 0, knob1, knob1, m1, m1, 0, m2, m4, 99};
    for (uint32_t i = 0; i <= moves; ++i)
        for (uint32_t n = 0; n != count; ++n) {
            const uint32_t k = keys[n];
            CAPTURE(i);
            CAPTURE(k);
            go(i);
            const uint32_t page = lesson.page, step = lesson.step, screen = uint32_t(practice.menu.screen),
                           changes = practice.changes.count;
            const bool redraw = tutorial::key(lesson, k, true, now_ms);
            if (k == menu::key_stop) {
                CHECK((redraw && lesson.page == tutorial::off));
                continue;
            }
            if (k == asked[i] && asked[i]) continue;
            if ((i == 7 && k == m1 + 2) || (i == moves && (k == m1 || k == m4))) continue; // on too; again, done
            if (page != tutorial::steps && page != tutorial::play) { // nothing answers
                CHECK((!redraw && lesson.page == page && !lesson.blinks));
                continue;
            }
            CHECK(lesson.page == page);
            CHECK(uint32_t(practice.menu.screen) == screen);
            if (k & menu::key_turn && !lesson.blinks) continue; // moved in the list, or the step's turn
            CHECK((lesson.step == step && practice.changes.count == changes));
            CHECK(lesson.blinks == (k != menu::key_shift));
            if (!lesson.blinks) continue;
            CHECK_FALSE(tutorial::key(lesson, k, true, now_ms + 100)); // no second blink behind it
            now_ms += tutorial::blink_ms;
            CHECK((tutorial::pass(lesson, now_ms) && !lesson.blinks));
            CHECK((tutorial::key(lesson, k, true, now_ms) && lesson.blinks)); // but one for a new press
        }
}

TEST_CASE("the tutorial: the offer") {
    for (uint32_t k = 0; k != 64; ++k) {
        CAPTURE(k);
        tutorial::show_offer(lesson);
        tutorial::key(lesson, k, true, 5);
        CHECK(lesson.page == (k == m1 || k == menu::key_stop ? tutorial::off :
                              k == m4                        ? tutorial::play :
                                                               tutorial::offer));
    }
}

TEST_CASE("the tutorial: how far it is, and whether the install page follows it to the last page") {
    tutorial::leave(lesson);
    CHECK(tutorial::stage(lesson) == tutorial::none);
    tutorial::show_offer(lesson);
    CHECK(tutorial::stage(lesson) == tutorial::offered);
    const uint32_t asks[] = {0, 1, tutorial::follow_ms + 1}; // how long before the last page (0: never)
    for (const uint32_t ago : asks) {
        CAPTURE(ago);
        lesson.asked = 0;
        go(moves - 1);
        CHECK(tutorial::stage(lesson) == tutorial::runs);
        if (ago) CHECK_FALSE(tutorial::follow(lesson, now_ms)); // nothing on those pages says it
        now_ms += ago;
        press(m4);
        CHECK(tutorial::stage(lesson) == tutorial::ended);
        CHECK(lesson.followed == (ago == 1));
        CHECK(tutorial::follow(lesson, now_ms + 60000) == (ago != 1)); // a page that connects late: said now
        CHECK((lesson.followed && !tutorial::follow(lesson, now_ms + 61000)));
    }
}
