// target/ui/key_ui_present.ipp on a display of its own: two framebuffers in turn (never drawn into while sent, every line
// drawn flushed), the pace, what an OS finds; target/ui/display_sync.hpp and motion.hpp.
#include "doctest.h"
#include <cstring>
#include <initializer_list>
#include "platform/hw.hpp"
#include "ui/display_sync.hpp"
#include "ui/frame.hpp"
#include "ui/motion.hpp"
#include "ui/mods_view.hpp"
#include "ui/saver.hpp"
#include "ui/screen.hpp"
using namespace xyf;

namespace {
extern bool working, page_waiting, uninstalling, transferring, job, unseen;
extern uint32_t pause_us;
uint32_t clock_ms;
}
namespace xyf { namespace clock {
uint32_t ms() { return clock_ms; }
}}
namespace xy_forever {
namespace mods_io {
bool converging() { return working; }
bool page_waits() { return page_waiting; }
}
namespace usb_menu {
const uint32_t idle_pause_us = 5000;
bool files_moving() { return transferring; }
bool page_busy() { return job; }
uint32_t menu_pause_us() { return pause_us; }
bool question_unseen() { return unseen; }
void question_sent() { unseen = false; }
bool trust_prompt() { return false; }
}
}

namespace {
struct Result {
    uint32_t presents, present_skips;
} result;
struct Frames {
    uint32_t presents, draw_last, draw_min, draw_max, transfer_last, transfer_min, transfer_max, present_last,
        present_min, present_max, wait_last, wait_max;
} frames;
const uint32_t framebuffer_bytes = 0x3c000, dma_units = 5898; // 15.1 ms
struct Drawn;
uint32_t cycles_div1024();

// The display: its DMA reads a buffer for dma_units; what the cache holds back is not in memory yet.
struct Display {
    uint16_t cache[2][framebuffer_bytes / 2], memory[2][framebuffer_bytes / 2], glass[framebuffer_bytes / 2];
    uint32_t now, drawing, ends, sending; // sending: the buffer the DMA reads, or 2
    bool busy, stuck, refuses, wrong; // wrong: a rule broken
    bool blank; // only its time passes, for a long run
    screen::Kind kind;
    bool pictured; // a real page of dots (frame.hpp)
    uint32_t pace, cost, draws, whole, sent_at[4096], sent;
    uint16_t place; // where the moving part is
    int dot;
    uint32_t hollow; // the marks that are hollow now
    uint16_t bar; // a fact of the page (the battery) that can change unnoticed
    void step() {
        if (sending != 2 && !stuck && int32_t(now - ends) >= 0) sending = 2; // (busy stays, as with no interrupt)
    }
} display;
volatile uint32_t presenting, trust_drawn;
bool owed, waited; // a picture was put off; something waited for the display meanwhile
// What runs and shows (key_ui_keys.ipp), as the pace asks for it.
bool working, page_waiting, uninstalling, transferring, job, unseen, installing; // working: a plan runs
bool lesson_over; // the tutorial covers that plan
uint32_t measured, measured_pace, checking_for, pause_us;
motion::Glide progress_way;
struct {
    bool hold;
} app;
struct {
    bool on;
} saver;
bool uninstall_runs() { return uninstalling; }
bool bluetooth_installs() { return installing; }
bool plan_covers() { return working && !lesson_over; }
bool tutorial_visible() { return lesson_over; }
void owe_picture() { owed = true; }
enum Picture { moves, changed, must };

uint32_t cycles_div1024() {
    ++display.now;
    display.step();
    return display.now;
}
uint16_t* buffer(uint32_t i) { return display.cache[i]; }
void flush(uint32_t i, uint32_t from, uint32_t to) {
    if (display.blank) return;
    std::memcpy(reinterpret_cast<char*>(display.memory[i]) + from, reinterpret_cast<char*>(display.cache[i]) + from,
                to - from);
}
bool dma_runs() {
    cycles_div1024();
    return display.sending != 2;
}
#include "ui/key_ui_pace.ipp"
bool dma_idle(uint32_t ms) {
    if (working && display.sending != 2) waited = true;
    for (const uint32_t start = cycles_div1024(); display.sending != 2;)
        if (cycles_div1024() - start > ms * 391) return false;
    return true;
}
void wait_dma() {
    if (display.sending != 2) display.wrong = true;
    display.busy = false;
}
bool dma_busy() { return display.busy; }
void clear_busy() { display.busy = false; }
void transfer(uint32_t i) {
    if (display.refuses || display.busy) return;
    if (!display.blank) {
        if (std::memcmp(display.cache[i], display.memory[i], framebuffer_bytes)) display.wrong = true; // not flushed
        std::memcpy(display.glass, display.memory[i], framebuffer_bytes);
    }
    display.sending = i;
    display.ends = display.now + dma_units;
    display.busy = true;
    display.sent_at[display.sent++ % 4096] = display.now;
}
screen::Kind screen_kind() { return display.kind; }
uint32_t menus; // menu pictures that count as shown
void menu_drawn() { ++menus; }
gfx::Span draw_screen(uint16_t* fb, screen::Kind kind, bool moving, Drawn& d);
#include "ui/key_ui_present.ipp"

// A page (its number in every pixel of a row) with a bar that moves; a crash screen.
gfx::Span draw_screen(uint16_t* fb, screen::Kind kind, bool moving, Drawn& d) {
    if (display.sending != 2 && buffer(display.sending) == fb) display.wrong = true;
    display.now += display.cost;
    display.drawing += display.cost;
    ++display.draws;
    const bool all = !(moving && d.page == page_now);
    if (display.blank) {
        d.page = page_now;
        return gfx::whole;
    }
    if (display.pictured) {
        if (all) ui::empty_page(fb, ui::picture_ask, "", 0, 0, false);
        d.page = page_now;
        const gfx::Span span = ui::light(fb, clock_ms);
        return all ? gfx::whole : span;
    }
    if (all) {
        ++display.whole;
        gfx::clear(fb, kind == screen::crash ? 0xf800 : gfx::Color(page_now));
        d.page = page_now;
    }
    if (all) gfx::fill(fb, 400, 4, 8, 8, display.bar);
    if (kind == screen::crash) return gfx::whole;
    if (all) gfx::fill(fb, 300, 4, 8, 8, gfx::Color(d.hollow = 0));
    if (display.pace == motion::still) { // only a mark that blinks
        if (d.hollow == display.hollow) return all ? gfx::whole : gfx::nothing;
        d.hollow = display.hollow;
        gfx::fill(fb, 300, 4, 8, 8, gfx::Color(d.hollow));
        return all ? gfx::whole : gfx::Span{300, 307, {0, 0}};
    }
    if (display.dot) { // a picture of dots (frame.hpp light): the dot in column `dot` of 59 in a new shade
        gfx::fill(fb, 6 + display.dot * 8, 50, 4, 4, gfx::Color(display.place));
        gfx::Span span = all ? gfx::whole : gfx::nothing;
        if (!all) span.dots[display.dot >> 5] = 1u << (display.dot & 31);
        return span;
    }
    gfx::fill(fb, 100, 50, 60, 10, 0);
    gfx::fill(fb, 100 + display.place, 50, 4, 10, 0xffff);
    return all ? gfx::whole : gfx::Span{100, 159, {0, 0}};
}
void start() {
    std::memset(&display, 0, sizeof(display));
    display.sending = 2;
    display.busy = true; // as the bootloader leaves it
    display.kind = screen::menu;
    display.pace = motion::full;
    display.cost = 300;
    working = owed = waited = page_waiting = uninstalling = transferring = job = unseen = installing = lesson_over =
        false;
    measured = measured_pace = checking_for = wait_pass = 0;
    pause_us = xy_forever::usb_menu::idle_pause_us;
    app.hold = saver.on = false;
    progress_way = {};
    purse = {0, purse_full};
    result = {};
    frames = {};
    drawn_in[0] = drawn_in[1] = Drawn();
    shown = page_now = presented_at = frame_sending = 0;
}
uint16_t glass(int x, int y) { return display.glass[(479 - x) * 256 + y]; }
} // namespace

TEST_CASE("present: two buffers in turn, each picture whole, none drawn while it is sent") {
    start();
    show(0, " ");
    CHECK((shown == 1 && glass(0, 0) == 1 && display.whole == 1));
    for (uint32_t i = 1; i != 40; ++i) {
        display.place = uint16_t(i);
        present(moves);
        REQUIRE((shown == ((i + 1) & 1) && glass(100 + int(i), 52) == 0xffff && glass(99 + int(i), 52) == 0));
        REQUIRE((glass(0, 0) == 1 && glass(479, 215) == 1)); // the page around it, in both buffers
    }
    CHECK(display.whole == 1); // the page once, then only what moves
    present(changed); // something else on the page changed
    present(moves);
    CHECK((glass(0, 0) == 2 && display.whole == 2));
    CHECK((!display.wrong && result.presents == 42 && display.sent == 42));
}

TEST_CASE("present: a page that only moves is the same in every picture, whatever changed since it was drawn") {
    start();
    display.bar = 0x1111;
    present(changed);
    display.bar = 0x2222; // the battery meanwhile: its own redraw comes later
    for (uint16_t i = 1; i != 6; ++i) {
        display.place = i;
        present(moves);
        REQUIRE((glass(402, 6) == 0x1111 && glass(100 + i, 52) == 0xffff && !display.wrong));
    }
    present(changed);
    present(moves);
    CHECK((glass(402, 6) == 0x2222 && !display.wrong));
}

TEST_CASE("present: a menu picture counts as shown only once it was sent") {
    start();
    menus = 0;
    display.refuses = true;
    present(must);
    CHECK(!menus);
    display.refuses = false;
    present(must);
    CHECK(menus == 1);
}

TEST_CASE("present: a question is drawn at once in any work, and counts as seen only once it was sent") {
    start();
    present(must);
    working = true;
    purse.credit = 2 * purse_owed; // far in debt, and the last picture is still on its way
    display.kind = screen::ask;
    unseen = display.refuses = true;
    present(changed);
    CHECK((!owed && unseen)); // the transfer did not start
    display.refuses = false;
    present(changed);
    CHECK((!owed && !unseen && display.sent == 2 && glass(0, 0) == page_now && !display.wrong));
    present(changed); // from then on as any other screen
    CHECK((owed && display.sent == 2));
    // Answered: the page beneath at once too, again until its transfer starts, then as any other.
    owed = false;
    purse.credit = 2 * purse_owed;
    display.kind = screen::progress;
    display.refuses = true;
    present(changed);
    CHECK((!owed && display.sent == 2));
    display.refuses = false;
    present(changed);
    CHECK((!owed && display.sent == 3 && glass(0, 0) == page_now && !display.wrong));
    present(changed);
    CHECK((owed && display.sent == 3));
}

TEST_CASE("present: a buffer that is right already is still sent when the display shows the other one") {
    start();
    ui::empty_page(buffer(0), ui::picture_ask, "", 0, 0, false); // (it moves)
    display.pictured = true;
    present(changed);
    const uint32_t lit = 850, rest = 0; // the knock's light on its way, and before it
    for (uint32_t ms : {rest, rest, lit, rest, rest, lit, lit, rest}) {
        clock_ms = ms;
        present(moves);
        static uint16_t wanted[framebuffer_bytes / 2];
        std::memcpy(wanted, display.glass, framebuffer_bytes);
        ui::light(wanted, ms);
        REQUIRE((!std::memcmp(wanted, display.glass, framebuffer_bytes) && !display.wrong));
    }
    const uint32_t sent = display.sent;
    present(moves); // the other buffer once more, then nothing
    present(moves);
    present(moves);
    CHECK(display.sent <= sent + 1);
    ui::page_start(buffer(0));
}

TEST_CASE("present: a moving screen's pictures come a sixtieth of a second apart") {
    start();
    present(changed);
    for (uint32_t i = 1; i != 60; ++i) {
        while (!frame_due(motion::full, true)) display.now += 150 + i * 7 % 60; // (a pass of the menu loop)
        display.place = uint16_t(i % 50);
        present(moves);
    }
    for (uint32_t i = 1; i != 60; ++i) {
        const uint32_t apart = display.sent_at[i] - display.sent_at[i - 1];
        REQUIRE((apart > motion::tick - 250 && apart < motion::tick + 550));
    }
    const uint32_t all = display.sent_at[59] - display.sent_at[0];
    CHECK((all >= 58 * motion::tick && all < 60 * motion::tick)); // 60 a second, late passes made up for
}

TEST_CASE(
    "present: a page is ready for an install once both buffers hold it, and a display that hangs costs no picture") {
    start();
    present(must);
    CHECK(!page_ready());
    present(moves);
    CHECK(page_ready());
    wait_pass = 1; // as the install page's pictures (key_ui_menu.ipp bluetooth_frame)
    display.stuck = true;
    for (uint32_t i = 0; i != 2000; ++i) {
        display.now += 400;
        REQUIRE(!frame_due(motion::full, true)); // nothing waits for it either
    }
    display.stuck = false;
    display.step();
    CHECK(frame_due(motion::full, true));
    present(moves);
    CHECK((page_ready() && !waited && !display.wrong));
    wait_pass = 0;
    present(changed); // another page: until the other buffer has it too, its next picture costs a whole copy
    CHECK(!page_ready());
}

TEST_CASE("pace: a slow picture of an install puts the next ones off by what it took, and ends nothing") {
    start();
    present(must);
    present(moves);
    wait_pass = 1;
    installing = true;
    const auto next = [] { // the time until the next picture, drawn
        const uint32_t from = display.now;
        while (!frame_due(motion::full, true) && display.now - from < 60u * 390625u) display.now += 100;
        const uint32_t gone = display.now - from;
        display.place = uint16_t((display.place + 1) % 50);
        present(moves);
        return gone;
    };
    display.cost = 219; // what one takes on the OP-XY
    for (int i = 0; i != 200; ++i) next();
    uint32_t last = 0;
    for (uint32_t slow : {1172u, 11720u, 117200u}) { // 3, 30, 300 ms
        display.cost = slow;
        next();
        display.cost = 219;
        const uint32_t gone = next(), share_of = slow * install_share;
        INFO(slow, ": ", gone);
        CHECK((gone > last && gone > share_of * 9 / 10 && gone < share_of * 12 / 10 + 4000));
        last = gone;
        for (int i = 0; i != 20; ++i) CHECK(next() < 2 * motion::tick); // and then as before
    }
    CHECK((!waited && !display.wrong));
}

TEST_CASE("present: nothing new on a moving screen sends nothing") {
    start();
    present(changed);
    present(moves); // the page in the other buffer
    display.pace = motion::still;
    present(moves);
    present(moves);
    const uint32_t sent = display.sent;
    present(moves);
    CHECK((display.sent == sent && !display.wrong && glass(0, 0) == 1));
}

TEST_CASE("present: a mark that blinks on a still page is shown each time, also back as the other buffer has it") {
    start();
    display.pace = motion::still;
    present(changed);
    const uint32_t whole = display.whole;
    for (uint32_t hollow : {4, 0, 4, 4, 0, 0, 4, 0}) {
        display.hollow = hollow;
        present(moves);
        REQUIRE((glass(303, 6) == hollow && !display.wrong));
    }
    CHECK(display.whole == whole);
}

TEST_CASE("present: a picture whose single dots changed is sent, with those dots flushed") {
    for (int dot : {1, 40}) {
        start();
        display.dot = dot;
        present(changed);
        for (uint16_t i = 1; i != 10; ++i) {
            display.place = i;
            present(moves);
            REQUIRE((glass(6 + dot * 8, 50) == i && glass(9 + dot * 8, 53) == i));
        }
        CHECK((!display.wrong && display.sent == 10));
    }
}

TEST_CASE("present: a transfer that did not start changes nothing the next picture relies on") {
    start();
    present(changed);
    const uint32_t was = shown;
    display.refuses = true;
    present(changed);
    CHECK((shown == was && result.presents == 1 && glass(0, 0) == 1));
    display.refuses = false;
    present(changed);
    CHECK((shown != was && result.presents == 2 && glass(0, 0) == 3 && !display.wrong));
    display.stuck = true; // a DMA that never ends: skipped, the buffer it reads left alone
    present(changed);
    const uint32_t skips = result.present_skips;
    present(changed);
    CHECK(((result.present_skips & 0xffff) == (skips & 0xffff) + 1 && !display.wrong));
}

TEST_CASE("present: the crash screen waits for the picture on its way, whatever the menu left") {
    for (uint32_t pictures : {1u, 2u})
        for (bool stale : {false, true}) {
            start();
            for (uint32_t i = 0; i != pictures; ++i) present(changed);
            if (stale) shown = shown ^ 1u; // a fault between the transfer's start and the swap
            display.kind = screen::crash;
            present(changed);
            CHECK((!display.wrong && shown == 0 && glass(10, 10) == 0xf800));
            start();
            present(changed);
            display.stuck = true; // it never ends: nothing is drawn (crash_show tries again)
            display.kind = screen::crash;
            const uint32_t draws = display.draws;
            present(changed);
            CHECK((!display.wrong && display.draws == draws));
        }
}

TEST_CASE("present: an OS finds the last picture in the stock framebuffer, all of it in memory, the DMA done") {
    for (uint32_t pictures : {1u, 2u, 3u}) {
        start();
        for (uint32_t i = 0; i != pictures; ++i) present(changed);
        display_finish();
        CHECK((!display.wrong && display.sending == 2 && !display.busy && shown == 0));
        CHECK(!std::memcmp(display.memory[0], display.glass, framebuffer_bytes));
        for (uint32_t i : {0u, 1u}) CHECK(!std::memcmp(display.memory[i], display.cache[i], framebuffer_bytes));
        present(changed); // a menu again (a choice that could not boot)
        CHECK((!display.wrong && glass(0, 0) == pictures + 1));
    }
}

namespace {
// Work of `units`, in turns of `turn` that end in a look at the screen, `waits` while B only waits; changed_every: the
// screen changes after so many turns. The pictures meanwhile, and the time they took of B.
struct Ran {
    uint32_t pictures, drawing;
};
Ran run(uint32_t units, uint32_t turn, bool waits, uint32_t changed_every, uint32_t pace = motion::work) {
    working = true;
    const uint32_t drawn = display.drawing, sent = display.sent;
    uint32_t turns = 0;
    for (const uint32_t from = display.now; display.now - from < units;) {
        display.now += turn;
        display.step();
        if (changed_every && ++turns % changed_every == 0) owed = true;
        const uint32_t before = display.now;
        if (owed) {
            owed = false;
            present(changed);
        } else if (frame_due(pace, waits)) {
            display.place = uint16_t((display.place + 1) % 50);
            present(moves);
        }
        if (display.now - before > 2 * display.cost + 100) waited = true; // longer than its drawing
    }
    working = false;
    return {display.sent - sent, display.drawing - drawn};
}
} // namespace

TEST_CASE("pace: what each moving screen gets, and what counts as work") {
    start();
    const auto quiet = [] { return !operation() && moving_pace() == motion::still; };
    CHECK(quiet());
    app.hold = true;
    CHECK((moving_pace() == motion::full && !operation()));
    app.hold = false;
    ui::empty_page(buffer(0), ui::picture_packs, "", 0, 0, false); // a picture that moves
    CHECK((moving_pace() == motion::full && !operation()));
    transferring = true;
    CHECK((moving_pace() == motion::half && operation()));
    transferring = false;
    ui::page_start(buffer(0));
    job = true; // a write, or an interrupted job in the menu
    CHECK(operation());
    checking_for = 1; // before the menu, where the look for an interrupted job is still to come: B only waits
    CHECK(!operation());
    job = false;
    checking_for = 0;
    // A plan's progress: at its pace while the dot is on its way, by the clock its screen runs on.
    working = true;
    clock_ms = 70000;
    progress_way.on = 1;
    progress_way.since = clock_ms - 10;
    CHECK((moving_pace() == motion::work && operation()));
    clock_ms += motion::glide_ms;
    CHECK(moving_pace() == motion::half);
    transferring = true;
    CHECK(moving_pace() == motion::half);
    // A firmware's import under the tutorial: only its waiting page moves, and its pictures come first.
    lesson_over = true;
    CHECK(moving_pace() == motion::still);
    ui::picture(buffer(0), ui::picture_usb, 26);
    CHECK((moving_pace() == motion::full && picture_first()));
    transferring = false;
    CHECK((moving_pace() == motion::full && operation() && picture_first()));
    ui::page_start(buffer(0));
    working = lesson_over = false;
    CHECK(quiet());
}

TEST_CASE("pace: the tutorial keeps every tick over transfers and imports, even after a costly setup") {
    for (bool files : {false, true}) {
        for (bool waits : {false, true}) {
            start();
            display.blank = true;
            display.kind = screen::tutorial;
            display.cost = 60;
            working = lesson_over = true;
            transferring = files;
            purse = {display.now, purse_owed};
            present(changed); // the first page, even with no credit left
            REQUIRE(display.sent == 1);
            present(changed); // the display is busy: owe the key's new page
            REQUIRE(owed);
            ui::picture(buffer(0), ui::picture_usb, 26);
            const Ran r = run(390625 * 9 / 10, 98, waits, 0, moving_pace());
            CHECK((r.pictures >= 53 && !waited && !display.wrong));
            for (uint32_t i = 1; i < display.sent; ++i)
                CHECK(display.sent_at[i] - display.sent_at[i - 1] < motion::tick + 200);
            CHECK(purse.credit == purse_owed);
            ui::page_start(buffer(0));
        }
    }
}

TEST_CASE("pace: work gives its pictures a fiftieth of its time at most, and never waits for the display") {
    const uint32_t work_units = 10u * 390625u; // (ten seconds)
    for (uint32_t cost : {20u, 78u, 390u, 1170u, 5000u}) // 0.05 to 13 ms a picture
        for (uint32_t turn : {400u, 4000u, 30000u})
            for (bool waits : {false, true})
                for (uint32_t change : {0u, 1u, 7u, 50u}) {
                    start();
                    present(must);
                    display.blank = true;
                    display.cost = cost;
                    const Ran r = run(work_units, turn, waits, change);
                    INFO(cost, " ", turn, " ", waits, " ", change, ": ", r.pictures, " ", r.drawing);
                    // (and what was saved up before, and the last one)
                    REQUIRE((r.drawing <= work_units / 50 + purse_full / share + cost && !waited && !display.wrong &&
                             r.pictures > 5));
                }
    // What a cheap picture gets: 50 a second while B waits, half of that in the middle of its own work.
    start();
    present(must);
    display.blank = true;
    display.cost = 60; // 0.15 ms
    const uint32_t waiting = run(work_units, 40, true, 0).pictures, busy = run(work_units, 40, false, 0).pictures;
    INFO(waiting, " ", busy);
    CHECK((waiting > 485 && waiting <= 500 && busy > 240 && busy <= 250));
}

TEST_CASE("pace: \"almost there\" moves at full pace over the setup, never waits for the display and leaves no debt") {
    for (bool waits : {false, true}) {
        start();
        present(must);
        display.blank = true;
        display.cost = 780; // 2 ms a picture: far past the share that work gives
        ui::empty_page(buffer(0), ui::picture_packs, "", 0, 0, false); // a picture that moves
        working = page_waiting = true;
        const uint32_t pace = moving_pace();
        const Ran r = run(390625, 780, waits, 0, pace); // a second, a chance to draw every 2 ms
        INFO(waits, " ", r.pictures);
        CHECK((pace == motion::full && r.pictures >= 45 && !waited && !display.wrong && purse.credit == purse_full));
        working = true;
        page_waiting = false; // a computer came: the setup's progress, at its own pace
        CHECK(moving_pace() == motion::half);
        page_waiting = transferring = true; // files first
        CHECK((moving_pace() == motion::half && !picture_first()));
    }
}

TEST_CASE(
    "pace: a changed screen shows at once in work that has drawn little, and stays owed while the display is busy") {
    start();
    present(must);
    working = true;
    present(changed); // the transfer of the last one still runs
    CHECK((owed && display.sent == 1 && !waited));
    owed = false;
    display.now += dma_units;
    present(changed);
    CHECK((!owed && display.sent == 2 && !waited));
    present(must); // (the crash, a boot's last picture: it waits)
    CHECK((display.sent == 3 && waited));
}

namespace {
struct Pin { // high for `length` in every `period` units
    uint32_t t, period, length;
    bool high() { return period && (t += 2) % period < length; }
    uint32_t now() { return t; }
};
} // namespace

TEST_CASE("display_sync: waits for the display's pause, bounded, and gives a silent pin up") {
    Pin pin = {1000, 6504, 60};
    display_sync::State s = {};
    for (uint32_t i = 0; i != 100; ++i) {
        pin.t += 6000;
        REQUIRE(display_sync::wait(s, pin));
        REQUIRE(pin.t % pin.period < pin.length); // at its start, when the wait began before it
    }
    pin.period = 0; // none any more
    for (uint32_t i = 0; i != display_sync::give_up; ++i) {
        const uint32_t from = pin.t;
        pin.t += 3; // (the loop's own time)
        struct Silent {
            uint32_t t;
            bool high() { return false; }
            uint32_t now() { return t += 5; }
        } silent = {from};
        CHECK(!display_sync::wait(s, silent));
        CHECK(silent.t - from < display_sync::limit + 20);
    }
    const uint32_t t = pin.t;
    CHECK((!display_sync::wait(s, pin) && pin.t == t)); // given up: no wait at all
    s.misses = 0;
    pin = {0, 20000, 60}; // too rare: some misses, never given up while it still comes
    uint32_t came = 0;
    struct Rare {
        uint32_t t;
        bool high() { return t % 20000 < 60; }
        uint32_t now() { return t += 5; }
    } rare = {100};
    for (uint32_t i = 0; i != 50; ++i, rare.t += 100) came += display_sync::wait(s, rare);
    CHECK((came > 10 && s.misses < display_sync::give_up));
}

TEST_CASE("motion: send on the panel pulse without losing another refresh after late work") {
    for (uint32_t period : {6250u, 6510u, 6735u, 6836u}) {
        Pin pin = {0, period, 54};
        display_sync::State s = {};
        REQUIRE(display_sync::align(s, pin, true, 0));
        for (uint32_t i = 0; i != 54; ++i) {
            const uint32_t sent = pin.t;
            pin.t += 6030; // display transfer, draw and flush
            REQUIRE(display_sync::align(s, pin, false, sent));
            CHECK(pin.t % period < pin.length);
            CHECK((pin.t - sent >= period - 10 && pin.t - sent <= period + 10));
        }
        const uint32_t sent = pin.t;
        pin.t += display_sync::frame_limit + 200;
        CHECK_FALSE(display_sync::align(s, pin, false, sent));
        CHECK(pin.t - sent < display_sync::frame_limit + 210);
        CHECK(s.misses == 0);
        s.misses = display_sync::give_up; // missed after a successful pulse
        display_sync::begin(s);
        CHECK(display_sync::align(s, pin, true, 0));
    }
    for (uint32_t length : {0u, 6500u}) { // stuck low or high
        Pin pin = {0xfffff000u, 6500, length};
        display_sync::State s = {};
        for (uint32_t i = 0; i != display_sync::give_up; ++i) {
            const uint32_t sent = pin.t;
            pin.t += 6000;
            CHECK_FALSE(display_sync::align(s, pin, i == 0, sent));
            CHECK(pin.t - sent <= (i ? 0 : 6000) + display_sync::frame_limit + 10);
        }
        const uint32_t at = pin.t;
        display_sync::begin(s); // no pulse ever seen, keep the clock fallback
        CHECK_FALSE(display_sync::align(s, pin, true, 0));
        CHECK(pin.t == at);
    }
}

TEST_CASE("motion: steps by the time that went by, a glide never past its goal, never back") {
    CHECK((motion::ticks(6510) == 1 && motion::ticks(6300) == 1 && motion::ticks(9000) == 1));
    CHECK((motion::ticks(13020) == 2 && motion::ticks(19530) == 3 && motion::ticks(~0u) == 8));
    motion::Glide g = {};
    CHECK(motion::head_for(g, 1000, 50, false));
    CHECK(motion::place(g, 50) == 1000); // the first goal: there at once
    uint32_t last = 1000, goal = 1000;
    for (uint32_t ms = 60; ms < 2000; ms += 7) {
        if (ms % 5 == 0) goal += 700;
        motion::head_for(g, goal, ms, false);
        const uint32_t at = motion::place(g, ms);
        REQUIRE((at >= last && at <= goal));
        last = at;
    }
    CHECK(motion::place(g, 5000) == goal);
    motion::head_for(g, 5, 5000, false); // back (another job): at once
    CHECK(motion::place(g, 5000) == 5);
    CHECK((motion::pulse(0) == 0 && motion::pulse(512) == 256 && motion::pulse(1024) == 0));
    for (uint32_t ms = 1; ms != 512; ++ms) REQUIRE(motion::pulse(ms) >= motion::pulse(ms - 1));
}

#include "ui/signal_probe.hpp"
namespace {
struct Scripted { // a signal of `period` and `length` units, each period longer by `drift`
    uint32_t t, period, length, drift, start;
    bool high() {
        if (!period) return false;
        while (t - start >= period) start += period, period += drift;
        return t - start < length;
    }
    uint32_t now() { return t += 2; }
};
signal_probe::Verdict probe(Scripted pin, signal_probe::Sum& s) {
    s = {};
    for (int i = 0; i != 25; ++i) {
        signal_probe::Watch w;
        signal_probe::watch(pin, w);
        signal_probe::add(s, w);
        pin.t += 1234;
    }
    return signal_probe::verdict(s);
}
} // namespace

TEST_CASE("signal_probe: the period, the pulse and what they mean") {
    using namespace signal_probe;
    Sum s;
    CHECK(probe({0, 6504, 390, 0, 0}, s) == signal_probe::sync);
    CHECK((s.period_min >= 6500 && s.period_max <= 6508 && s.high_min >= 386 && s.high_max <= 394));
    CHECK(probe({0, 6504, 56, 0, 0}, s) == signal_probe::sync); // the shortest pulse the panel's defaults suggest
    CHECK(probe({0, 5700, 200, 0, 0}, s) == fast);
    CHECK((probe({0, 0, 0, 0, 0}, s) == silent && !s.rises));
    CHECK(probe({0, 900, 300, 0, 0}, s) == irregular); // noise
    CHECK(probe({0, 6000, 300, 40, 0}, s) == irregular);
}
