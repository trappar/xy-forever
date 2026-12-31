#include "ui/tutorial.hpp"
#include "content/pack_plan.hpp"
#include "records/store.hpp"
namespace xyf { namespace tutorial {
namespace {
using menu::Action;
using menu::Screen;
enum Step : uint32_t {
    open_packs = 0,
    turn_pack,
    leave_packs,
    open_review,
    undo,
    leave_review,
    pick_firmware,
    open_mods,
    turn_mod,
    boot,
    hold_play
};
struct Example {
    const char *name, *kind, *version, *about;
    uint32_t kib;
    bool on;
};
const uint32_t examples = 12;
const Example mods[examples] = {
    {"Tide Organ", "synth", "2.0.1", "A drawbar organ with a slow rotary drift.", 61, true},
    {"Under Water", "synth", "1.3.0", "Soft pads that sink and rise with the filter.", 54, false},
    {"Acidline", "synth", "1.0.4", "A bass synth with a resonant filter, accent and slide.", 38, true},
    {"Paper Drum", "drum", "1.0.0", "Drums made from filtered noise and short clicks.", 44, true},
    {"Click Kit", "drum", "0.9.2", "Eight short electronic hits, each with its own pitch and decay.", 29, false},
    {"Glass", "sampler", "1.1.0", "Plays a sample in tiny grains. Freeze a moment, then play it as a chord.", 72, true},
    {"Grit Box", "effect", "1.2.0", "Reduce bit depth and sample rate. Tilt the tone before the signal breaks up.", 57,
     false},
    {"Quiet Room", "effect", "1.1.0",
     "A small, dark room reverb that ducks under the dry sound and opens up when you stop playing.", 48, true},
    {"Tape Loop", "effect", "2.1.3", "A worn tape delay with wow, flutter and a loop you can hold.", 66, true},
    {"Euclid", "player", "1.4.0", "Spreads a number of hits evenly over the bar.", 31, true},
    {"Drift", "player", "1.0.1", "Moves notes a little early or late, so a pattern breathes.", 26, false},
    {"Slow Clock", "extension", "1.0.0", "Runs a track at a half, a third or a quarter of the tempo.", 22, true}};
const char* const pack_names[packs] = {"Night Drive", "Paper Moon", "Field Notes"};
const uint32_t pack_kib[packs] = {20071, 33383, 42496}; // 19.6, 32.6 and 41.5 MiB
const uint8_t packs_on = 6;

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
bool selected_on(const menu::State& m) {
    if (m.screen == Screen::content) return (m.pack_flags[m.pack_selected] & menu::pf_on) != 0;
    const open_xy::Row* const mod = menu::selected_mod(m);
    return mod && open_xy::on(*mod);
}

// What the step asks for now.
struct Ask {
    uint32_t control, number;
    const char *says, *about;
};
Ask ask(const State& t) {
    const menu::State& m = t.practice->menu;
    const uint32_t row = home_row(m);
    static const char list[] = "In a list, a push turns things on and off.",
                      mods_list[] = "On this page, knob 2 is for the list of mods.";
    switch (t.step) {
    case open_packs:
        if (row != menu::item_content) return {ui::control_turn, 1, "Turn knob 1 (dark grey) to sound packs.", 0};
        return {ui::control_push, 1, "Push knob 1 (dark grey) to open it.", 0};
    case turn_pack:
        return {ui::control_push, 1,
                selected_on(m) ? "Push knob 1 (dark grey) to turn it off." : "Push knob 1 (dark grey) to turn it on.",
                list};
    case leave_packs:
        return {ui::control_button, 1, "Press button 1 to go back.",
                "Orange means it changes at the next boot, not now."};
    case open_review: return {ui::control_button, 1, "Press button 1 to review the change.", 0};
    case undo:
        return {ui::control_button, 2, "Press button 2 to undo it.", "This is everything the next boot changes."};
    case leave_review: return {ui::control_button, 1, "Press button 1 to go back.", 0};
    case pick_firmware:
        if (row != menu::item_firmware) return {ui::control_turn, 1, "Turn knob 1 (dark grey) to firmware.", 0};
        return {ui::control_turn, 2, "Turn knob 2 (mid grey) to Open-XY.", "Open-XY adds mods to this page."};
    case open_mods:
        if (row != menu::item_mods) return {ui::control_turn, 1, "Now open mods with knob 1 (dark grey).", 0};
        return {ui::control_push, 1, "Push knob 1 (dark grey) to open mods.", 0};
    case turn_mod:
        if (!m.mods_selected) return {ui::control_turn, 2, "Turn knob 2 (mid grey) to pick a mod.", mods_list};
        return {ui::control_push, 2,
                selected_on(m) ? "Push knob 2 (mid grey) to turn it off." : "Push knob 2 (mid grey) to turn it on.",
                mods_list};
    case boot:
        return {ui::control_button, 4, "Press button 4 to boot.",
                "It works on every page, and makes your changes first."};
    default: return {ui::control_play, 0, "Try it: hold PLAY.", 0};
    }
}
// Only what the step asks for works, and the knob that moves through the list on the page.
bool allowed(const State& t, uint32_t k) {
    const Ask a = ask(t);
    const bool on_mods = t.practice->menu.screen == Screen::mods;
    if (k & menu::key_turn) {
        const uint32_t knob = menu::turn_knob(k);
        return on_mods ? knob == 2 && t.step == turn_mod :
                         knob == 1 || (a.control == ui::control_turn && knob == a.number);
    }
    return (a.control == ui::control_push && k == menu::key_knob1 + a.number - 1) ||
           (a.control == ui::control_button && k == menu::key_track1 + a.number - 1);
}
bool solved(const State& t) {
    const Practice& p = *t.practice;
    switch (t.step) {
    case open_packs: return p.menu.screen == Screen::content;
    case turn_pack: return p.changes.count != 0;
    case leave_packs: return p.menu.screen == Screen::main;
    case open_review: return p.menu.screen == Screen::changes;
    case undo: return !p.changes.count;
    case leave_review: return p.menu.screen == Screen::main;
    case pick_firmware: return p.changes.count != 0;
    case open_mods: return p.menu.screen == Screen::mods;
    case turn_mod:
        for (uint32_t i = 0; i != p.changes.count; ++i)
            if (p.changes.rows[i].kind == changes::k_mod) return true;
        return false;
    default: return false; // boot: once the practice boot is over; hold_play: once PLAY was held
    }
}

// What follows from the tables, as the menu's caller sets it for the real pages (mods_io menu_state): the changes list, the
// marks, the texts.
void settle(Practice& p) {
    menu::State& m = p.menu;
    const catalog::Item* const next = menu::next_startup(m);
    changes::clear(p.changes);
    m.home_marks = 0;
    char name[changes::name_bytes];
    if (next != &p.firmware.items[0]) {
        changes::add(p.changes, changes::k_startup, true, 0, menu::firmware_name(name, sizeof(name), *next));
        m.home_marks = 1u << menu::item_firmware;
    }
    for (uint32_t i = 0; i != packs; ++i) {
        const bool on = (p.pack_flags[i] & menu::pf_on) != 0, differs = on != ((p.pack_was >> i & 1u) != 0);
        p.pack_flags[i] = uint8_t((on ? menu::pf_on : 0) | (differs ? menu::pf_changes : 0));
        if (!differs) continue;
        changes::add(p.changes, changes::k_pack, on, i, p.pack_names[i]);
        m.home_marks |= 1u << menu::item_content;
    }
    for (uint32_t i = 0; i != p.mods.files; ++i) {
        const open_xy::Row& r = p.mods.rows[i];
        if (!menu::mod_changes(m, r)) continue;
        changes::add(p.changes, changes::k_mod, open_xy::on(r), i, r.name);
        m.home_marks |= 1u << menu::item_mods;
    }
    m.pending = p.changes.count != 0;
    if (m.changes_selected >= p.changes.count) m.changes_selected = p.changes.count ? p.changes.count - 1 : 0;
    if (m.mods_selected < p.mods.shown) {
        const uint32_t row = p.mods.list[m.mods_selected];
        m.mods_about = mods[row].about;
        m.mods_about_row = row + 1;
    }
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
    m.mods_edited = false;
    if (action != Action::undo_change || m.entry >= p.changes.count) return;
    const changes::Row& r = p.changes.rows[m.entry];
    if (r.kind == changes::k_startup) m.firmware = &p.firmware.items[0];
    if (r.kind == changes::k_pack) p.pack_flags[r.ref] ^= menu::pf_on;
    if (r.kind == changes::k_mod) open_xy::turn(p.mods.rows[r.ref], !r.on);
}
void go(State& t, uint32_t page, uint32_t now) {
    t.page = page;
    t.since = now;
    t.holds = t.blinks = false;
}
bool blink(State& t, uint32_t now) { // one that runs goes on: no blinks wait behind it
    if (t.blinks) return false;
    t.blinks = true;
    t.blink = now;
    return true;
}
}

void show_offer(State& t) { go(t, offer, 0); }

void begin(State& t) {
    Practice& p = *t.practice;
    for (uint32_t i = 0; i != sizeof(p); ++i) reinterpret_cast<char*>(&p)[i] = 0; // (B has no memset)
    p.firmware.count = 2;
    catalog::Item *const stock = p.firmware.items, *const open = stock + 1;
    copy(stock->id, "practice-1");
    copy(stock->name, "OP-XY");
    copy(stock->version, "1.2.1");
    stock->kind = store::kind_official;
    stock->flags = catalog::flag_usable;
    copy(open->id, "practice-2");
    copy(open->name, "Open-XY");
    copy(open->version, open_xy_version);
    open->kind = store::kind_open_xy;
    open->flags = catalog::flag_usable | catalog::flag_loader;
    for (uint32_t i = 0; i != packs; ++i) {
        p.pack_names[i] = pack_names[i];
        p.pack_kib[i] = pack_kib[i];
        p.pack_flags[i] = packs_on >> i & 1u ? menu::pf_on : 0;
    }
    p.pack_was = packs_on;
    for (uint32_t i = 0; i != examples; ++i) {
        open_xy::Row& r = p.mods.rows[i];
        copy(r.name, mods[i].name);
        copy(r.kind, mods[i].kind);
        copy(r.version, mods[i].version);
        r.id[0] = char('a' + i);
        r.print = 1;
        r.size = mods[i].kib << 10;
        r.other[0] = r.other[1] = open_xy::no_row;
        r.flags = uint8_t(open_xy::f_file | open_xy::f_head | (mods[i].on ? open_xy::f_on | open_xy::f_saved : 0));
        p.mods.order[i] = uint16_t(i);
    }
    p.mods.count = p.mods.files = examples;
    open_xy::show(p.mods, open_xy::filter_all, true);
    menu::State& m = p.menu;
    menu::start(m, &p.firmware);
    m.storage = menu::storage_ready;
    m.changes = &p.changes;
    m.change_was = stock;
    m.pack_names = p.pack_names;
    m.pack_kib = p.pack_kib;
    m.pack_flags = p.pack_flags;
    m.pack_count = packs;
    m.pack_ready = true;
    m.disk_text = "1.8 GiB free";
    m.mods = &p.mods;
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
    if (menu::boots(action)) { // only to the practice progress screen
        p.run.save = mods::save_on;
        p.run.counted = p.run.steps = p.run.step_now = p.run.plan_steps = p.run.plan_now = 1;
        p.run.title = p.run.head = "saving changes";
        p.run.job_total = 40;
        p.way.on = 0;
        go(t, making, now);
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
    const uint32_t gone = now - t.since;
    if (t.blinks && now - t.blink >= blink_ms) {
        t.blinks = false;
        return true;
    }
    if (t.page == making && gone >= making_ms) {
        go(t, starting, now);
        return true;
    }
    if (t.page == starting && gone >= starting_ms) {
        t.step = hold_play;
        go(t, play, now);
        return true;
    }
    return held_out(t, now);
}

uint32_t due(const State& t) {
    if (t.page == off) return 0;
    uint32_t at = t.page == making          ? t.since + making_ms :
                  t.page == starting        ? t.since + starting_ms :
                  t.page == play && t.holds ? t.since + play_ms :
                                              0;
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
