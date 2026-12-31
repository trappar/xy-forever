// target/ui/tutorial.hpp: the tutorial's steps, and that only what a step asks for does anything.
#include "doctest.h"
#include "ui/tutorial.hpp"
#include <stdint.h>
using namespace xyf;

namespace {
tutorial::Practice practice;
tutorial::State lesson = {&practice, 0, 0, 0, 0, false, false, false, 0};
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
const uint32_t moves = 12;
void go(uint32_t stop) {
    now_ms = 1000;
    tutorial::begin(lesson);
    for (uint32_t i = 0; i != stop; ++i) {
        switch (i) {
        case 0: turn(1, 2); break;
        case 1: turn(1, -2); break;
        case 2: turn(2, 1); break;
        case 3: turn(1, 1); break;
        case 4: press(knob1); break;
        case 5: press(knob1); break;
        case 6: press(m1); break;
        case 7: press(m1); break;
        case 8: turn(1, 1); break;
        case 9: press(m2); break;
        case 10: press(m4); break;
        case 11: later(tutorial::starting_ms); break;
        }
    }
}
}  // namespace

TEST_CASE("the tutorial: each step ends with what it asks for, on the practice copies") {
    static const uint8_t step[moves + 1] = {0, 1, 2, 3, 3, 4, 5, 6, 7, 7, 8, 8, 9};
    for (uint32_t i = 0; i <= moves; ++i) {
        CAPTURE(i);
        go(i);
        CHECK(lesson.step == step[i]);
        CHECK(lesson.page == (i == 11 ? tutorial::starting : i == 12 ? tutorial::play : tutorial::steps));
        CHECK_FALSE(lesson.blinks);
    }
    REQUIRE(practice.changes.count == 1); // the firmware; the sound pack is undone
    CHECK(practice.changes.rows[0].kind == changes::k_startup);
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
    CHECK(lesson.page == tutorial::end);
    go(moves); // held to the end, but the release is read before any pass: not let go too early
    tutorial::key(lesson, menu::key_play, true, now_ms);
    CHECK(tutorial::key(lesson, menu::key_play, false, now_ms + tutorial::play_ms));
    CHECK((lesson.page == tutorial::end && !lesson.holds));
    press(m1);
    CHECK((lesson.page == tutorial::steps && lesson.step == 0 && !practice.changes.count));
}

namespace {
bool asks(uint32_t step, uint8_t control, uint8_t number) {
    tutorial::set_band(lesson);
    return lesson.step == step && practice.band.control == control && practice.band.number == number;
}
}
TEST_CASE("the tutorial: whoever turns past a row can turn back") {
    go(0);
    turn(1, 9); // past settings
    CHECK(asks(1, ui::control_turn, 1));
    turn(1, -9);
    CHECK(asks(2, ui::control_turn, 2));
    turn(1, 1); // off the firmware's row: back to it first
    CHECK(asks(2, ui::control_turn, 1));
    turn(2, 1);
    CHECK((asks(2, ui::control_turn, 1) && lesson.blinks));
    turn(1, -1);
    turn(2, 9);
    CHECK(asks(3, ui::control_turn, 1));
    turn(1, 2);
    CHECK(asks(3, ui::control_turn, 1));
    turn(1, -1);
    CHECK(asks(3, ui::control_push, 1));
    press(knob1);
    turn(1, 2); // another pack: not the one the steps are about
    CHECK(asks(4, ui::control_turn, 1));
    press(knob1);
    CHECK((asks(4, ui::control_turn, 1) && practice.changes.count == 1));
    turn(1, -2);
    CHECK(asks(4, ui::control_push, 1));
    press(knob1);
    press(m1);
    press(m1);
    CHECK((asks(7, ui::control_turn, 1) && practice.changes.count == 2)); // the firmware is selected
    press(m2);
    CHECK((asks(7, ui::control_turn, 1) && practice.changes.count == 2));
    turn(1, 9);
    CHECK(asks(7, ui::control_button, 2));
}

TEST_CASE("the tutorial: every other key only makes the band blink, STOP leaves from everywhere") {
    static uint32_t keys[80], count = 0;
    for (uint32_t k = 0; k != 64; ++k) keys[count++] = k;
    for (uint32_t knob = 1; knob != 5; ++knob)
        for (int on = 0; on != 2; ++on) keys[count++] = menu::turn_key(knob, on != 0);
    // what works besides the step's own key: knob 1, which moves through the rows
    static const uint32_t asked[moves + 1] = {0, 0, 0, 0, knob1, knob1, m1, m1, 0, m2, m4, 99, menu::key_play};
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
                              k == m4                        ? tutorial::steps :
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
        go(11);
        CHECK(tutorial::stage(lesson) == tutorial::runs);
        later(tutorial::starting_ms);
        tutorial::key(lesson, menu::key_play, true, now_ms);
        const uint32_t ends = now_ms + tutorial::play_ms;
        now_ms = ends - ago;
        if (ago) CHECK_FALSE(tutorial::follow(lesson, now_ms)); // nothing on those pages says it
        later(ago);
        CHECK(tutorial::stage(lesson) == tutorial::ended);
        CHECK(lesson.followed == (ago == 1));
        CHECK(tutorial::follow(lesson, now_ms + 60000) == (ago != 1)); // a page that connects late: said now
        CHECK((lesson.followed && !tutorial::follow(lesson, now_ms + 61000)));
    }
}
