#include "ui/tutorial.hpp"
#include "../../native/text.hpp"
#include "records/store.hpp"
namespace xyf { namespace tutorial {
namespace {
using menu::Action;
using menu::Screen;
using xyf_core::text::copy;
const char* const pack_names[packs] = {"Night Drive", "Paper Moon", "Field Notes"};
const uint32_t pack_kib[packs] = {20071, 33383, 42496}; // 19.6, 32.6 and 41.5 MiB
const uint32_t packs_on = 6, mods_on = 5; // a bit for each
// By name, as the page sorts them.
struct Mod {
    const char *name, *kind, *version, *about;
    uint32_t kib;
};
const Mod examples[mods] = {
    {"Euclid", "player", "1.4.0", "Spreads a number of hits evenly over the bar.", 31},
    {"Tape Loop", "effect", "2.1.3", "A worn tape delay with wow, flutter and a loop you can hold.", 66},
    {"Tide Organ", "synth", "2.0.1", "A drawbar organ with a slow rotary drift.", 61}};
const uint32_t the_mod = 1, stock = 0, open_xy_at = 1;
const uint32_t m1 = menu::key_track1, m2 = m1 + 1, m3 = m1 + 2, m4 = m1 + 3;

uint32_t home_row(const menu::State& m) {
    uint32_t rows[menu::main_items];
    const uint32_t n = menu::home_rows(m, rows);
    return rows[menu::home_index(m, rows, n)];
}
bool mod_on(const Practice& p) { return open_xy::on(p.mods.rows[the_mod]); }

// What follows from the tables, as the menu's caller sets it for the real pages (mods_io menu_state): the changes list, the
// marks, the description.
void settle(Practice& p) {
    menu::State& m = p.menu;
    const catalog::Item* const next = menu::next_startup(m);
    changes::use(p.changes, p.change_rows, 2);
    m.home_marks = 0;
    char name[changes::name_bytes];
    if (next != &p.firmware.items[stock]) {
        changes::add(p.changes, changes::k_startup, true, 0, menu::firmware_name(name, sizeof(name), *next));
        m.home_marks = 1u << menu::item_firmware;
    }
    for (uint32_t i = 0; i != mods; ++i) {
        const open_xy::Row& r = p.mods.rows[i];
        if (!menu::mod_changes(m, r)) continue;
        changes::add(p.changes, changes::k_mod, open_xy::on(r), i, r.name);
        m.home_marks |= 1u << menu::item_mods;
    }
    m.pending = p.changes.count != 0;
    if (m.changes_selected >= p.changes.count) m.changes_selected = p.changes.count ? p.changes.count - 1 : 0;
    const open_xy::Row* const mod = menu::selected_mod(m);
    m.mods_about_row = mod ? uint32_t(mod - p.mods.rows) + 1 : 0;
    m.mods_about = mod ? examples[mod - p.mods.rows].about : 0;
}
void undo(Practice& p, const changes::Row& r) {
    if (r.kind == changes::k_startup) p.menu.firmware = &p.firmware.items[stock];
    else open_xy::turn(p.mods.rows[r.ref], !r.on);
}
// The real pages ask their caller to save or undo something: done here, on the practice tables only.
void carry_out(Practice& p, Action action) {
    menu::State& m = p.menu;
    m.picked[0] = 0;
    m.mods_edited = false;
    if (action == Action::undo_change && m.entry < p.changes.count) undo(p, p.changes.rows[m.entry]);
    if (action == Action::undo_all)
        for (uint32_t i = p.changes.count; i--;) undo(p, p.changes.rows[i]);
    settle(p);
}
void press(Practice& p, uint32_t k) { carry_out(p, menu::key(p.menu, k, true)); }

void firmware(catalog::Item& f, const char* id, const char* name, const char* version, uint8_t kind, uint16_t kib) {
    copy(f.id, id);
    copy(f.name, name);
    copy(f.version, version);
    f.kind = kind;
    f.flags = catalog::flag_usable;
    f.image_kib = kib;
}
// The practice pages as Home first shows them.
void fill(Practice& p) {
    for (uint32_t i = 0; i != sizeof(p); ++i) reinterpret_cast<char*>(&p)[i] = 0; // (B has no memset)
    p.firmware.count = 2;
    firmware(p.firmware.items[stock], "practice-1", "OP-XY", "1.2.1", store::kind_official, 18842); // 18.4 MiB
    firmware(p.firmware.items[open_xy_at], "practice-2", "Open-XY", "", store::kind_open_xy, 21812); // 21.3 MiB
    p.firmware.items[open_xy_at].flags |= catalog::flag_loader;
    for (uint32_t i = 0; i != packs; ++i) {
        p.pack_names[i] = pack_names[i];
        p.pack_kib[i] = pack_kib[i];
        p.pack_flags[i] = packs_on >> i & 1u ? menu::pf_on : 0;
    }
    p.mods.count = mods;
    for (uint32_t i = 0; i != mods; ++i) {
        open_xy::Row& r = p.mods.rows[i];
        const Mod& e = examples[i];
        copy(r.id, e.name);
        copy(r.name, e.name);
        copy(r.version, e.version);
        copy(r.kind, e.kind);
        r.print = i + 1;
        r.size = e.kib * 1024;
        r.other[0] = r.other[1] = open_xy::no_row;
        r.flags =
            uint8_t(open_xy::f_file | open_xy::f_head | (mods_on >> i & 1u ? open_xy::f_on | open_xy::f_saved : 0));
    }
    open_xy::sort(p.mods);
    menu::State& m = p.menu;
    menu::start(m, &p.firmware);
    m.storage = menu::storage_ready;
    m.firmware = m.change_was = &p.firmware.items[stock];
    m.base_deletable = 1u << open_xy_at;
    m.changes = &p.changes;
    m.pack_names = p.pack_names;
    m.pack_kib = p.pack_kib;
    m.pack_flags = p.pack_flags;
    m.pack_count = packs;
    m.pack_ready = true;
    m.disk_text = "1.8 GiB free";
    m.mods = &p.mods;
    settle(p);
}
// As step begins: everything before it done, with the real pages' own keys.
void catch_up(Practice& p, uint32_t step) {
    static constexpr uint32_t down = menu::turn_key(1, true), push = menu::key_knob1;
    static const uint8_t keys[steps] = {0, 0, 0, 1, 2, 4, 2, 2, 0}; // those that end each step, of:
    static const uint32_t all[] = {push, down, push, m1, down, down, push, menu::turn_key(2, true), push + 1, m1, m1};
    uint32_t n = 0;
    for (uint32_t s = start + 1; s <= step; ++s) n += keys[s];
    for (uint32_t i = 0; i != n; ++i) press(p, all[i]);
}
uint32_t page(const State& t) {
    if (waits(t)) return page_wait;
    switch (t.practice->menu.screen) {
    case Screen::firmware: return page_firmware;
    case Screen::mods: return page_mods;
    case Screen::changes: return page_review;
    default: return page_home;
    }
}
// The control a key is (no_control: none of those that the page knows).
uint32_t control(uint32_t k) {
    if (k & menu::key_turn) return turn_1 + menu::turn_knob(k) - 1;
    if (k - menu::key_knob1 < menu::knobs) return push_1 + k - menu::key_knob1;
    if (k - m1 < menu::tracks) return button_1 + k - m1;
    return k == menu::key_play ? uint32_t(play) : k == menu::key_stop ? uint32_t(stop) : uint32_t(no_control);
}
// Whether the step has a use for the key: the knob that moves through the page's rows, and what leads to its end.
bool useful(const State& t, uint32_t k) {
    const menu::State& m = t.practice->menu;
    const uint32_t knob = m.screen == Screen::mods ? 2 : 1, push = menu::key_knob1 + knob - 1;
    if (k & menu::key_turn) return menu::turn_knob(k) == knob;
    switch (t.step) {
    case open_firmware: return k == push && home_row(m) == menu::item_firmware;
    case choose: return (k == push || k == m3) && m.base_selected == open_xy_at;
    case open_mods: return m.screen == Screen::firmware ? k == m1 : k == push && home_row(m) == menu::item_mods;
    case turn_mod: return (k == push || k == m3) && menu::selected_mod(m) == &t.practice->mods.rows[the_mod];
    case open_review: return k == m1;
    case boot: return k == m4 || ((k == m2 || k == m3) && t.practice->changes.count);
    default: return false;
    }
}
// Its step ended with that key.
bool solved(const State& t) {
    const Practice& p = *t.practice;
    switch (t.step) {
    case open_firmware: return p.menu.screen == Screen::firmware;
    case choose: return p.menu.firmware == &p.firmware.items[open_xy_at];
    case open_mods: return p.menu.screen == Screen::mods;
    case turn_mod: return mod_on(p);
    case open_review: return p.menu.screen == Screen::changes;
    default: return false;
    }
}
}

void open(State& t, bool first) {
    if (shown(t)) return;
    t.stage = runs;
    t.step = start;
    t.first = first;
    t.seen = 0;
    ++t.opened;
}
void leave(State& t, uint32_t stage) {
    if (shown(t)) t.stage = stage;
}

void begin(State& t, uint32_t step) {
    open(t, false);
    t.stage = runs;
    if (t.step == step) return;
    const bool goes_on = t.step == look_around && step == open_firmware;
    t.step = step;
    t.seen = 0;
    if (goes_on || step == start) return;
    fill(*t.practice);
    catch_up(*t.practice, step);
}

bool follow(State& t, uint32_t now) {
    const bool draws = shown(t) && !t.linked;
    t.linked = true;
    t.asked = now;
    return draws;
}

void look(State& t, uint32_t now) {
    t.looks = true;
    t.looked = now;
}
bool page_comes(const State& t, uint32_t now) { return t.looks && now - t.looked < look_ms; }

void report(const State& t, Report& r) {
    const Practice* const p = t.practice;
    const bool began = shown(t) && t.step != start;
    r.stage = t.stage;
    r.step = shown(t) ? t.step : 0;
    r.page = began ? page(t) : uint32_t(page_wait);
    const menu::State* const m = began ? &p->menu : 0;
    r.line = r.page == page_home     ? home_row(*m) :
             r.page == page_firmware ? m->base_selected :
             r.page == page_mods     ? m->mods_selected :
             r.page != page_review   ? 0 :
             p->changes.count        ? m->changes_selected :
                                       0;
    r.chosen = began ? (p->menu.firmware == &p->firmware.items[open_xy_at] ? chose_open_xy : 0) |
                           (mod_on(*p) ? chose_mod : 0) :
                       0;
    r.seen = began ? t.seen : 0;
    r.control = t.control;
    r.worked = t.worked;
    r.uses = t.uses;
    r.opened = t.opened;
}

bool key(State& t, uint32_t k, bool pressed) {
    if (!pressed || !shown(t)) return false;
    const uint32_t c = control(k);
    bool worked = true, draws = true;
    if (t.stage == asks) t.stage = c == stop ? stopped : runs; // STOP again ends it, anything else goes on
    else if (!t.linked || t.step == start) {
        worked = draws = c == stop || c == button_1;
        if (worked) t.stage = stopped;
    } else if (c == stop) {
        t.stage = asks;
        draws = t.step != power; // (its page says nothing about it)
    } else if (t.step == power || !useful(t, k)) worked = draws = false;
    else {
        Practice& p = *t.practice;
        const uint32_t row = home_row(p.menu);
        const Action action = menu::key(p.menu, k, true);
        draws = action != Action::none;
        if (menu::boots(action)) t.step = power; // and nothing else
        else {
            carry_out(p, action);
            if (t.step == look_around) t.seen |= 1u << row | 1u << home_row(p.menu);
            if (solved(t)) ++t.step;
        }
    }
    if (c != no_control) {
        t.control = c;
        t.worked = worked;
        ++t.uses;
    }
    return draws;
}

bool pass(State& t, uint32_t now) {
    if (!t.linked || now - t.asked < follow_ms) return false;
    t.linked = false;
    if (t.stage == asks) t.stage = runs; // (its question was the page's too)
    return shown(t);
}
uint32_t due(const State& t) { return shown(t) && t.linked ? t.asked + follow_ms : 0; }
}}
