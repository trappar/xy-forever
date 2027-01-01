#include "ui/tutorial.hpp"
#include "records/store.hpp"
namespace xyf { namespace tutorial {
namespace {
using menu::Action;
using menu::Screen;
enum Step : uint32_t {
    go_down = 0,
    go_back,
    pick_firmware,
    open_packs,
    turn_pack,
    leave_packs,
    open_review,
    undo,
    boot,
    hold_play
};
const char* const pack_names[packs] = {"Night Drive", "Paper Moon", "Field Notes"};
const uint32_t pack_kib[packs] = {20071, 33383, 42496}; // 19.6, 32.6 and 41.5 MiB
const uint8_t packs_on = 6;
const uint32_t night_drive = 0; // the pack the steps are about: off at first

template<uint32_t n> void copy(char (&to)[n], const char* from) {
    uint32_t i = 0;
    for (; from[i] && i + 1 < n; ++i) to[i] = from[i];
    to[i] = 0;
}
uint32_t home_row(const menu::State& m) {
    uint32_t rows[menu::main_items];
    const uint32_t n = menu::home_rows(m, rows);
    return rows[menu::home_index(m, rows, n)];
}
const catalog::Item* now_runs(const Practice& p) { return &p.firmware.items[0]; }
bool on(const Practice& p, uint32_t pack) { return (p.pack_flags[pack] & menu::pf_on) != 0; }

// What the step asks for now. Whoever turned past a row is asked to turn back.
struct Ask {
    uint32_t control, number;
    const char *says, *about;
};
Ask ask(const State& t) {
    const Practice& p = *t.practice;
    const menu::State& m = p.menu;
    const uint32_t row = home_row(m);
    static const char list[] = "In a list, a push turns things on and off.",
                      review[] = "This is everything the next boot changes.",
                      to_firmware[] = "Turn knob 1 (dark grey) back to firmware.",
                      to_pack[] = "Turn knob 1 (dark grey) to Night Drive.";
    switch (t.step) {
    case go_down:
        return {ui::control_turn, 1, "Turn knob 1 (dark grey) down to settings.", "Knob 1 moves through the menu."};
    case go_back: return {ui::control_turn, 1, to_firmware, 0};
    case pick_firmware:
        if (row != menu::item_firmware) return {ui::control_turn, 1, to_firmware, 0};
        return {ui::control_turn, 2, "Turn knob 2 (mid grey) to OP-XY 1.2.1.",
                "Knob 1 picks a row, knob 2 changes its value."};
    case open_packs:
        if (row != menu::item_content) return {ui::control_turn, 1, "Turn knob 1 (dark grey) to sound packs.", 0};
        return {ui::control_push, 1, "Push knob 1 (dark grey) to open it.", 0};
    case turn_pack:
        if (m.pack_selected != night_drive) return {ui::control_turn, 1, to_pack, list};
        return {ui::control_push, 1, "Push knob 1 (dark grey) to turn it on.", list};
    case leave_packs:
        return {ui::control_button, 1, "Press button 1 to go back.",
                "Orange means it changes at the next boot, not now."};
    case open_review: return {ui::control_button, 1, "Press button 1 to review the changes.", 0};
    case undo:
        if (p.changes.rows[m.changes_selected].kind != changes::k_pack) return {ui::control_turn, 1, to_pack, review};
        return {ui::control_button, 2, "Press button 2 to undo it.", review};
    case boot:
        return {ui::control_button, 4, "Press button 4 to boot.",
                "It works on every page, and makes your changes first."};
    default: return {ui::control_play, 0, "Try it: hold PLAY.", 0};
    }
}
// Only what the step asks for works, and knob 1, which moves through the rows of every page here.
bool allowed(const State& t, uint32_t k) {
    const Ask a = ask(t);
    if (k & menu::key_turn) {
        const uint32_t knob = menu::turn_knob(k);
        return knob == 1 || (a.control == ui::control_turn && knob == a.number);
    }
    return (a.control == ui::control_push && k == menu::key_knob1 + a.number - 1) ||
           (a.control == ui::control_button && k == menu::key_track1 + a.number - 1);
}
bool solved(const State& t) {
    const Practice& p = *t.practice;
    switch (t.step) {
    case go_down: return home_row(p.menu) == menu::item_settings;
    case go_back: return home_row(p.menu) == menu::item_firmware;
    case pick_firmware: return menu::next_startup(p.menu) != now_runs(p);
    case open_packs: return p.menu.screen == Screen::content;
    case turn_pack: return on(p, night_drive);
    case leave_packs: return p.menu.screen == Screen::main;
    case open_review: return p.menu.screen == Screen::changes;
    case undo: return !on(p, night_drive);
    default: return false; // boot: once the practice boot is over; hold_play: once PLAY was held
    }
}

// What follows from the tables, as the menu's caller sets it for the real pages (mods_io menu_state): the changes list, the
// marks, the texts.
void settle(Practice& p) {
    menu::State& m = p.menu;
    const catalog::Item* const next = menu::next_startup(m);
    changes::use(p.changes, p.change_rows, 1 + packs);
    m.home_marks = 0;
    char name[changes::name_bytes];
    if (next != now_runs(p)) {
        changes::add(p.changes, changes::k_startup, true, 0, menu::firmware_name(name, sizeof(name), *next));
        m.home_marks = 1u << menu::item_firmware;
    }
    for (uint32_t i = 0; i != packs; ++i) {
        const bool is_on = on(p, i), differs = is_on != ((p.pack_was >> i & 1u) != 0);
        p.pack_flags[i] = uint8_t((is_on ? menu::pf_on : 0) | (differs ? menu::pf_changes : 0));
        if (!differs) continue;
        changes::add(p.changes, changes::k_pack, is_on, i, p.pack_names[i]);
        m.home_marks |= 1u << menu::item_content;
    }
    m.pending = p.changes.count != 0;
    if (m.changes_selected >= p.changes.count) m.changes_selected = p.changes.count ? p.changes.count - 1 : 0;
}
// The real pages ask their caller to save, read or undo something: done here, on the practice tables only.
void carry_out(Practice& p, Action action) {
    menu::State& m = p.menu;
    if (m.pack_reload) { // the page opened: its rows are there at once
        m.pack_reload = false;
        m.pack_ready = true;
        m.pack_count = packs;
    }
    if (m.pack_op == menu::pack_op_toggle) p.pack_flags[m.pack_selected] ^= menu::pf_on;
    m.pack_op = menu::pack_op_none;
    m.picked[0] = 0;
    if (action != Action::undo_change || m.entry >= p.changes.count) return;
    const changes::Row& r = p.changes.rows[m.entry];
    if (r.kind == changes::k_startup) m.firmware = now_runs(p);
    if (r.kind == changes::k_pack) p.pack_flags[r.ref] ^= menu::pf_on;
}
void go(State& t, uint32_t page, uint32_t now) {
    t.page = page;
    t.since = now;
    t.holds = t.blinks = false;
    t.followed = t.asked && now - t.asked < follow_ms;
}
bool blink(State& t, uint32_t now) { // one that runs goes on: no blinks wait behind it
    if (t.blinks) return false;
    t.blinks = true;
    t.blink = now;
    return true;
}
}

bool follow(State& t, uint32_t now) {
    t.asked = now;
    const bool draws = t.page == end && !t.followed;
    t.followed = true;
    return draws;
}

void show_offer(State& t) { go(t, offer, 0); }

void begin(State& t) {
    Practice& p = *t.practice;
    for (uint32_t i = 0; i != sizeof(p); ++i) reinterpret_cast<char*>(&p)[i] = 0; // (B has no memset)
    p.firmware.count = 2;
    catalog::Item *const own = p.firmware.items, *const stock = own + 1;
    copy(own->id, "practice-1");
    copy(own->name, "My Custom Firmware");
    own->kind = store::kind_custom;
    copy(stock->id, "practice-2");
    copy(stock->name, "OP-XY");
    copy(stock->version, "1.2.1");
    stock->kind = store::kind_official;
    own->flags = stock->flags = catalog::flag_usable;
    for (uint32_t i = 0; i != packs; ++i) {
        p.pack_names[i] = pack_names[i];
        p.pack_kib[i] = pack_kib[i];
        p.pack_flags[i] = packs_on >> i & 1u ? menu::pf_on : 0;
    }
    p.pack_was = packs_on;
    menu::State& m = p.menu;
    menu::start(m, &p.firmware);
    m.storage = menu::storage_ready;
    m.changes = &p.changes;
    m.change_was = own;
    m.pack_names = p.pack_names;
    m.pack_kib = p.pack_kib;
    m.pack_flags = p.pack_flags;
    m.pack_count = packs;
    m.pack_ready = true;
    m.disk_text = "1.8 GiB free";
    m.band = &p.band;
    settle(p);
    t.step = 0;
    go(t, steps, 0);
}

// PLAY was held for as long as the page asks: the last page.
bool held_out(State& t, uint32_t now) {
    if (t.page != play || !t.holds || now - t.since < play_ms) return false;
    go(t, end, now);
    return true;
}

bool key(State& t, uint32_t k, bool pressed, uint32_t now) {
    // (its release may be read before pass() saw the time was up)
    if (!pressed) return k == menu::key_play && (held_out(t, now) || end_hold(t));
    if (k == menu::key_shift) return false;
    const uint32_t m1 = menu::key_track1, m4 = m1 + 3;
    if (k == menu::key_stop || (k == m1 && t.page == offer) || (k == m4 && t.page == end)) {
        leave(t);
        return true;
    }
    if ((k == m4 && t.page == offer) || (k == m1 && t.page == end)) {
        begin(t);
        return true;
    }
    if (t.page == play) {
        if (t.holds) return false;
        if (k != menu::key_play) return blink(t, now);
        go(t, play, now);
        t.holds = true;
        return true;
    }
    if (t.page != steps) return false;
    if (!allowed(t, k)) return blink(t, now);
    Practice& p = *t.practice;
    const Action action = menu::key(p.menu, k, true);
    if (menu::boots(action)) { // only to the practice starting screen
        go(t, starting, now);
        return true;
    }
    carry_out(p, action);
    settle(p);
    while (solved(t)) ++t.step;
    return action != Action::none;
}

bool end_hold(State& t) {
    const bool held = t.holds;
    t.holds = false;
    return held;
}

bool pass(State& t, uint32_t now) {
    if (t.blinks && now - t.blink >= blink_ms) {
        t.blinks = false;
        return true;
    }
    if (t.page == starting && now - t.since >= starting_ms) {
        t.step = hold_play;
        go(t, play, now);
        return true;
    }
    return held_out(t, now);
}

uint32_t due(const State& t) {
    if (t.page == off) return 0;
    uint32_t at = t.page == starting ? t.since + starting_ms : t.page == play && t.holds ? t.since + play_ms : 0;
    if (t.blinks && (!at || t.blink + blink_ms < at)) at = t.blink + blink_ms;
    return at;
}

void set_band(State& t) {
    const Ask a = ask(t);
    ui::Band& b = t.practice->band;
    b.control = uint8_t(a.control);
    b.number = uint8_t(a.number);
    b.step = uint8_t(t.step + 1);
    b.steps = uint8_t(step_count);
    b.says = a.says;
    b.about = a.about;
    b.white = t.blinks;
}
}}
