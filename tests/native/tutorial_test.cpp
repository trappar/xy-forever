// target/ui/tutorial.hpp: the steps end with what the page asks for, nothing else does anything, and what the page is told.
#include "doctest.h"
#include "ui/tutorial.hpp"
#include <cstring>
#include <stdint.h>
#include <vector>
using namespace xyf;
using namespace xyf::tutorial;

namespace {
Practice practice;
State lesson;
const uint32_t m1 = menu::key_track1, m2 = m1 + 1, m3 = m1 + 2, m4 = m1 + 3, knob1 = menu::key_knob1, knob2 = knob1 + 1,
               down = menu::turn_key(1, true), up = menu::turn_key(1, false), down2 = menu::turn_key(2, true);
void at(uint32_t step) {
    lesson = State();
    lesson.practice = &practice;
    follow(lesson, 1000);
    tutorial::begin(lesson, step);
}
bool press(uint32_t k) {
    const bool draws = key(lesson, k, true);
    CHECK_FALSE(key(lesson, k, false));
    return draws;
}
void press(const std::vector<uint32_t>& keys) {
    for (uint32_t k : keys) press(k);
}
Report told() {
    Report r;
    report(lesson, r);
    return r;
}
struct Place { // what the page sees, but the last control
    uint32_t stage, step, page, line, chosen;
    bool operator==(const Place& o) const { return !std::memcmp(this, &o, sizeof(*this)); }
};
Place place() {
    const Report r = told();
    return {r.stage, r.step, r.page, r.line, r.chosen};
}
// What ends each step, from its beginning.
const std::vector<uint32_t> solution[steps] = {
    {}, {}, {knob1}, {down, knob1}, {m1, down, down, knob1}, {down2, knob2}, {m1, m1}, {m4}, {}};
} // namespace

TEST_CASE("tutorial: each step ends with its own control, and the next is then as the page would begin it") {
    at(look_around);
    CHECK(place() == Place{runs, look_around, page_home, 0, 0});
    tutorial::begin(lesson, open_firmware);
    for (uint32_t step = open_firmware; step != power; ++step) {
        CAPTURE(step);
        for (uint32_t k : solution[step]) {
            REQUIRE(lesson.step == step);
            CHECK(press(k));
            CHECK((told().worked == 1 && told().uses != 0));
        }
        const Place after = place();
        CHECK(after.step == step + 1);
        const State kept = lesson;
        at(step + 1);
        CHECK(place() == after);
        lesson = kept;
    }
    CHECK(place() == Place{runs, power, page_wait, 0, chose_open_xy | chose_mod});
}

TEST_CASE("tutorial: a control that the step has no use for changes nothing, but the page hears of it") {
    std::vector<uint32_t> keys = {m1, m2, m3, m4, menu::key_play, 20, menu::key_plus};
    for (uint32_t k = 0; k != 4; ++k) {
        keys.push_back(knob1 + k);
        keys.push_back(menu::turn_key(k + 1, true));
    }
    // Every place on the way through the steps, and each key there: it works, or nothing moves.
    static const uint32_t use[][2] = {// (step's place on the way, keys that work there)
                                      {look_around * 10, down},
                                      {open_firmware * 10, down},
                                      {open_firmware * 10, knob1},
                                      {choose * 10, down},
                                      {choose * 10 + 1, down},
                                      {choose * 10 + 1, knob1},
                                      {choose * 10 + 1, m3},
                                      {open_mods * 10, down},
                                      {open_mods * 10, m1},
                                      {open_mods * 10 + 1, down},
                                      {open_mods * 10 + 2, down},
                                      {open_mods * 10 + 3, down},
                                      {open_mods * 10 + 3, knob1},
                                      {turn_mod * 10, down2},
                                      {turn_mod * 10 + 1, down2},
                                      {turn_mod * 10 + 1, knob2},
                                      {turn_mod * 10 + 1, m3},
                                      {open_review * 10, down2},
                                      {open_review * 10, m1},
                                      {open_review * 10 + 1, down},
                                      {open_review * 10 + 1, m1},
                                      {boot * 10, down},
                                      {boot * 10, m2},
                                      {boot * 10, m3},
                                      {boot * 10, m4}};
    for (uint32_t step = look_around; step != steps; ++step)
        for (uint32_t n = 0; n == 0 || n < solution[step].size(); ++n)
            for (uint32_t k : keys) {
                at(step);
                for (uint32_t i = 0; i != n; ++i) press(solution[step][i]);
                const Place before = place();
                const uint32_t uses = told().uses;
                const bool draws = press(k);
                bool works = false;
                for (const auto& u : use) works |= u[0] == step * 10 + n && u[1] == k;
                CAPTURE(step);
                CAPTURE(n);
                CAPTURE(k);
                CHECK(told().uses == uses + (k != 20 && k != menu::key_plus));
                if (k != 20 && k != menu::key_plus) CHECK(told().worked == (works ? 1u : 0u));
                if (!works) CHECK((place() == before && !draws));
            }
}

TEST_CASE("tutorial: the practice mods have no guide") {
    at(turn_mod);
    const menu::State& m = practice.menu;
    for (uint32_t k : {knob1 + 2, down2, knob1 + 2}) { // on each of two mods
        press(k);
        CHECK(told().worked == (k == down2 ? 1u : 0u));
        CHECK((!m.guide_open && !m.guide_pending && !menu::selected_guide(m) && !menu::page_note(m)));
    }
}

TEST_CASE("tutorial: a fast turn misses no line of Home") {
    at(look_around);
    CHECK(told().seen == 0);
    press(up); // at the top already: a turn all the same
    CHECK((told().seen == 1 && told().worked && told().control == turn_1));
    press({down, down, down, up, up, up});
    CHECK((told().seen == (1u << menu::item_firmware | 1u << menu::item_content | 1u << menu::item_settings |
                           1u << menu::item_device)));
    press(down);
    tutorial::begin(lesson, open_firmware); // it goes on where it is
    CHECK(place() == Place{runs, open_firmware, page_home, menu::item_content, 0});
    CHECK(told().seen == 0);
}

TEST_CASE("tutorial: undo and undo all work as on the real review, down to the empty page") {
    at(boot);
    CHECK((practice.changes.count == 2 && practice.changes.rows[1].kind == changes::k_mod));
    press({down, m2});
    CHECK(place() == Place{runs, boot, page_review, 0, chose_open_xy});
    press(m2);
    CHECK((place() == Place{runs, boot, page_review, 0, 0} && !practice.changes.count && told().worked));
    CHECK((!press(m2) && !told().worked));
    at(boot); // Open-XY undone: its mod's change goes with it
    press(m2);
    CHECK((place() == Place{runs, boot, page_review, 0, chose_mod} && !practice.changes.count));
    at(boot);
    press(m3);
    CHECK((place() == Place{runs, boot, page_review, 0, 0} && !practice.changes.count));
    press(m4); // it boots from there too
    CHECK(lesson.step == power);
}

TEST_CASE("tutorial: STOP asks, STOP again ends it, and anything else goes on without doing more") {
    for (uint32_t step : {look_around, choose, boot, power}) {
        CAPTURE(step);
        for (uint32_t k : {m1, m4, knob1, down, uint32_t(menu::key_play), 20u}) {
            at(step);
            const Place before = place();
            press(menu::key_stop);
            CHECK((told().stage == asks && told().control == stop));
            press(k);
            CHECK(place() == before);
        }
        press(menu::key_stop);
        press(menu::key_stop);
        CHECK((!shown(lesson) && place() == Place{stopped, 0, page_wait, 0, 0}));
    }
}

TEST_CASE("tutorial: a page that only looks does not follow it, and hears of each time it was opened") {
    lesson = State{};
    CHECK_FALSE(page_comes(lesson, 100));
    look(lesson, 5000);
    CHECK((page_comes(lesson, 5000 + look_ms - 1) && !page_comes(lesson, 5000 + look_ms)));
    CHECK((!lesson.linked && told().opened == 0));
    for (uint32_t n = 1; n <= 2; ++n) {
        tutorial::open(lesson, false);
        tutorial::open(lesson, false); // one that is open stays
        CHECK(told().opened == n);
        leave(lesson, none);
    }
}

TEST_CASE("tutorial: without a page the waiting page has the screen, and a page that comes back goes on") {
    at(turn_mod);
    press({down2, menu::key_stop});
    CHECK((!pass(lesson, 1000 + follow_ms - 1) && due(lesson) == 1000 + follow_ms));
    CHECK((pass(lesson, 1000 + follow_ms) && waits(lesson) && lesson.stage == runs)); // its question went with the page
    CHECK((!press(knob2) && !told().worked)); // nothing happens that nobody explains
    CHECK(follow(lesson, 20000));
    tutorial::begin(lesson, turn_mod); // a request that came twice, too
    CHECK(place() == Place{runs, turn_mod, page_mods, 1, chose_open_xy});
    for (uint32_t k : {m1, uint32_t(menu::key_stop)}) {
        at(turn_mod);
        pass(lesson, 1000 + follow_ms);
        press(k);
        CHECK(lesson.stage == stopped); // at once
        at(start);
        press(k);
        CHECK(lesson.stage == stopped);
    }
}
