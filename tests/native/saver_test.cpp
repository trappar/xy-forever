// target/ui/saver.hpp: the screen saver's start, wake, hold, setting and frames, on a driven clock.
#include "doctest.h"
#include <cstdio>
#include <cstring>
#include "ui/saver.hpp"
#include "records/settings.hpp"
using namespace xyf;
static const uint32_t minute = 60000, play = menu::key_play, plus = menu::key_plus;

TEST_CASE("saver: starts after the idle time, the waking press and its release go nowhere") {
    saver::State s;
    saver::start(s, 1000);
    CHECK((!s.on && s.x == saver::max_x / 2 && s.y == saver::max_y / 2));
    CHECK(!saver::pass(s, 1000 + minute - 1, minute, false));
    CHECK(!s.on);
    CHECK(saver::pass(s, 1000 + minute, minute, false));   // started: draw it
    CHECK(s.on);
    CHECK(!saver::pass(s, 1000 + minute + saver::frame_ms - 1, minute, false));   // no frame yet
    CHECK(saver::pass(s, 1000 + minute + saver::frame_ms, minute, false));        // one frame: it moved
    CHECK((s.x == saver::max_x / 2 + saver::step && s.y == saver::max_y / 2 + saver::step));
    const uint32_t woke = 1000 + 2 * minute;
    CHECK(saver::input(s, play, true, woke));          // PLAY wakes it: nothing else (never a boot)
    CHECK((!s.on && s.woke == play));
    CHECK(!saver::input(s, plus, true, woke + 1));     // another key meanwhile: the menu's
    CHECK(!saver::input(s, plus, false, woke + 2));
    CHECK(saver::input(s, play, false, woke + 3));     // the waking key's release: nowhere either
    CHECK(!saver::input(s, play, true, woke + 4));     // then the menu accepts input as normal
    CHECK(!saver::input(s, play, false, woke + 5));
    CHECK(!saver::pass(s, woke + 5 + minute - 1, minute, false));   // idle counts from the last key
    CHECK(saver::pass(s, woke + 5 + minute, minute, false));
}

TEST_CASE("saver: a knob turn wakes it and is activity; a key held across it") {
    saver::State s;
    saver::start(s, 0);
    CHECK(!saver::input(s, saver::none, true, 30000));   // a turn: activity
    CHECK(!saver::pass(s, minute, minute, false));
    CHECK(saver::pass(s, 30000 + minute, minute, false));
    CHECK(saver::input(s, saver::none, true, 30000 + minute + 5));   // a turn wakes it: moves nothing
    CHECK((!s.on && s.woke == saver::none));
    CHECK(!saver::input(s, saver::none, true, 30000 + minute + 6));  // the next turn moves the menu
    // A key held from before the start: its release reaches the menu (only a press wakes).
    CHECK(!saver::input(s, menu::key_shift, true, 200000));
    CHECK(saver::pass(s, 200000 + minute, minute, false));
    CHECK(!saver::input(s, menu::key_shift, false, 200000 + minute + 1));
    CHECK(s.on);
}

TEST_CASE("saver: a screen that stays or any work holds it off and ends it; off never starts it") {
    saver::State s;
    saver::start(s, 0);
    CHECK(!saver::pass(s, 10 * minute, minute, true));   // busy (a question, USB work, a build): never times out
    CHECK(!s.on);
    CHECK(!saver::pass(s, 10 * minute + minute - 1, minute, false));   // a full idle time after it
    CHECK(saver::pass(s, 11 * minute, minute, false));
    CHECK(saver::pass(s, 11 * minute + 1, minute, true));   // work or a question: it ends (redraw)
    CHECK(!s.on);
    CHECK(!saver::pass(s, 11 * minute + 1 + minute - 1, minute, false));   // idle again from the work's end
    CHECK(saver::pass(s, 11 * minute + 1 + minute, minute, false));
    CHECK(saver::pass(s, 100 * minute, 0, false));   // off (settings.txt saver=off): it ends, never starts
    CHECK(!saver::pass(s, 200 * minute, 0, false));
    CHECK(!s.on);
    menu::State m;
    menu::start(m, nullptr);
    CHECK((!saver::holds(m, false) && saver::holds(m, true))); // the trust question
    m.storage = menu::storage_unavailable;
    CHECK(saver::holds(m, false));
    m.storage = menu::storage_ready;
    m.screen = menu::Screen::content;
    m.hold = true;
    CHECK(saver::holds(m, false)); // m4 held on Content
}

TEST_CASE("saver: the mark bounces inside the screen, changing colour at each bounce") {
    saver::State s;
    saver::start(s, 0);
    saver::pass(s, minute, minute, false);
    uint32_t bounces = 0, color = s.color;
    bool left = false, right = false, top = false, bottom = false;
    for (uint32_t t = minute + saver::frame_ms; t < minute + 2000 * saver::frame_ms; t += saver::frame_ms) {
        REQUIRE(saver::pass(s, t, minute, false));
        REQUIRE((s.x >= 0 && s.x <= saver::max_x && s.y >= 0 && s.y <= saver::max_y));
        left |= s.x < saver::step;
        right |= s.x > saver::max_x - saver::step;
        top |= s.y < saver::step;
        bottom |= s.y > saver::max_y - saver::step;
        if (s.color != color) ++bounces;
        color = s.color;
        REQUIRE(color < saver::color_count);
    }
    CHECK((left && right && top && bottom && bounces > 10));
    CHECK((saver::mark.w == saver::mark_w && saver::max_x > 0 && saver::max_y > 0));
}

TEST_CASE("saver: the power warning moves with the mark, whole on the screen, and its lines fit the box") {
    for (const char* line : saver::warning_lines) CHECK(ui::font::width(line, ui::font::body) <= saver::warning_w);
    saver::State s;
    saver::start(s, 0);
    saver::pass(s, minute, minute, false);
    s.x = saver::max_x; // the mark in the corner: the wider box is pushed back onto the screen
    s.y = saver::max_y;
    saver::warn(s, true);
    CHECK(!s.drawn); // the next frame is full
    for (uint32_t t = minute + saver::frame_ms; t < minute + 2000 * saver::frame_ms; t += saver::frame_ms) {
        REQUIRE(saver::pass(s, t, minute, false));
        REQUIRE(
            (s.x >= 0 && s.x + saver::warning_w <= gfx::width && s.y >= 0 && s.y + saver::warning_h <= gfx::height));
    }
    s.x = 0;
    saver::warn(s, false);
    CHECK((s.x == (saver::warning_w - saver::mark_w) / 2 && saver::box_w(s) == saver::mark_w));
}

TEST_CASE("saver: the setting (settings.json saver)") {
    using namespace settings;
    Record r;
    char none[1] = {0};
    parse(none, 0, r);
    CHECK((r.saver == saver_1 && saver_ms(r.saver) == minute)); // default: 1 minute
    const char* const words[] = {"1", "2", "5", "10", "off"};
    const uint32_t ms[] = {minute, 2 * minute, 5 * minute, 10 * minute, 0};
    auto with = [&](const char* word) {
        char t[max_text];
        const int n = std::snprintf(t, sizeof(t),
                                    "{\"schema\":\"xy-forever.settings\",\"schema_version\":1,\"saver\":\"%s\"}", word);
        parse(t, uint32_t(n), r);
    };
    for (uint32_t i = 0; i != saver_modes; ++i) {
        with(words[i]);
        CHECK((r.saver == i && saver_ms(i) == ms[i]));
        char out[max_text];
        Record back;
        parse(out, format(out, sizeof(out), r), back);
        CHECK(back.saver == i); // round trip
    }
    with("3");
    CHECK(r.saver == saver_1); // only exact values count
    with("OFF");
    CHECK(r.saver == saver_1);
    CHECK((option_counts[row_saver] == 5 && !std::strcmp(option_text(row_saver, saver_off), "off") &&
           !std::strcmp(option_text(row_saver, saver_1), "1 min") &&
           !std::strcmp(row_names[row_saver], "screen saver")));
}
