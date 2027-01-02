// target/ui/menu.hpp: the XY Forever menu state machine.
#include "doctest.h"
#include "ui/menu.hpp"
#include "ui/menu_view.hpp"
#include "records/settings.hpp"
#include <initializer_list>
#include <string>
#include <utility>
#include <string.h>
using namespace xyf;
using menu::Action;
using menu::Screen;

namespace {
static Action press(menu::State& s, uint32_t k) {
    const Action a = menu::key(s, k, true);
    menu::key(s, k, false);
    return a;
}
static catalog::Catalog cat;
const uint32_t m1 = menu::key_track1, m2 = m1 + 1, m3 = m1 + 2, m4 = m1 + 3, knob1 = menu::key_knob1, knob2 = knob1 + 1;
// Knob `knob` turned `rows` rows (< 0: back), as key_ui sends it; the last answer.
static Action turn(menu::State& s, uint32_t knob, int rows) {
    Action a = Action::none;
    for (int i = rows < 0 ? -rows : rows; i; --i) a = menu::key(s, menu::turn_key(knob, rows > 0), true);
    return a;
}
static Action shift(menu::State& s, uint32_t k) {
    menu::key(s, menu::key_shift, true);
    const Action a = press(s, k);
    menu::key(s, menu::key_shift, false);
    return a;
}
static Action shift_m4(menu::State& s) { return shift(s, m4); }
// A changes list of these rows (changes::Kind, the name), as mods_io leaves it.
static changes::List list;
static changes::Row list_rows[40];
static void listed(menu::State& s, std::initializer_list<std::pair<uint8_t, const char*>> rows) {
    changes::use(list, list_rows, 40);
    uint32_t ref = 0;
    for (const auto& r : rows) changes::add(list, r.first, true, ref++, r.second);
    s.changes = &list;
    s.pending = list.count != 0;
}
}  // namespace

TEST_CASE("Home: knob 1 the rows, its push opens one, knob 2 the startup firmware, m1 Review, m4 boot") {
    cat.count = 3;
    cat.default_index = 2;
    strcpy(cat.items[0].id, "granular");
    strcpy(cat.items[0].name, "open-xy: granular");
    cat.items[0].flags = 1;
    strcpy(cat.items[1].id, "noimage");
    strcpy(cat.items[1].name, "noimage");
    cat.items[1].flags = 0;
    strcpy(cat.items[2].id, "opxy-121");
    strcpy(cat.items[2].name, "OP-XY 1.2.1");
    cat.items[2].flags = 1;
    menu::State s;
    menu::start(s, &cat);
    REQUIRE((s.screen == Screen::main && s.main_selected == menu::item_firmware));
    REQUIRE(!strcmp(menu::boot_label(s), "OP-XY 1.2.1"));
    REQUIRE((!strcmp(menu::main_label(s, menu::item_content), "sound packs") &&
             !strcmp(menu::main_label(s, menu::item_mods), "mods")));
    REQUIRE(press(s, m4) == Action::continue_boot);
    for (uint32_t k : {uint32_t(menu::key_play), uint32_t(menu::key_stop), uint32_t(menu::key_minus),
                       uint32_t(menu::key_plus), m1, m2, m3, knob2, knob1 + 3})
        REQUIRE(press(s, k) == Action::none);
    s.firmware = &cat.items[2]; // the startup base (the caller's)
    REQUIRE((turn(s, 2, 1) == Action::none && turn(s, 1, -1) == Action::none && s.main_selected == 0));
    // knob 2 steps through the bases that can boot, clamped: back past the one without an image, then forward again
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && s.firmware == &cat.items[0]));
    REQUIRE((turn(s, 2, -1) == Action::none && turn(s, 2, 1) == Action::pick_startup && s.firmware == &cat.items[2] &&
             !strcmp(s.picked, cat.items[2].id)));
    s.base_marks = 1u << 2; // marked for deletion: never picked, and no startup firmware: from the first again
    REQUIRE((turn(s, 2, 1) == Action::pick_startup && s.firmware == &cat.items[0]));
    REQUIRE((turn(s, 2, 1) == Action::none && s.firmware == &cat.items[0])); // stepped past
    s.base_marks = 0;
    s.firmware = &cat.items[2];
    // the mods row only while an Open-XY that loads them starts next: a selection on it moves to the row before it
    uint32_t rows[menu::main_items];
    REQUIRE((menu::home_rows(s, rows) == 4 && rows[2] == menu::item_device && rows[3] == menu::item_settings));
    for (uint32_t i = 0; i != 4; ++i) {
        s.main_selected = rows[i];
        REQUIRE(menu::home_index(s, rows, 4) == i);
    }
    s.main_selected = menu::item_firmware;
    cat.items[0].kind = store::kind_open_xy;
    cat.items[0].flags |= catalog::flag_loader;
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && menu::home_rows(s, rows) == 5 && rows[2] == menu::item_mods));
    s.main_selected = menu::item_mods;
    for (uint8_t kind : {store::kind_unknown, store::kind_official, store::kind_unverified, store::kind_custom}) {
        cat.items[0].kind = kind;
        REQUIRE((menu::home_rows(s, rows) == 4 && menu::home_index(s, rows, 4) == 1));
    }
    // an Open-XY whose record says it can't load them: never; one that doesn't say: once there are mod files
    cat.items[0].kind = store::kind_open_xy;
    static open_xy::Table mods;
    open_xy::clear(mods);
    for (uint32_t files : {0u, 2u}) {
        mods.files = files;
        s.mods = &mods;
        cat.items[0].flags = catalog::flag_usable | catalog::flag_no_loader;
        REQUIRE(menu::home_rows(s, rows) == 4);
        cat.items[0].flags = catalog::flag_usable;
        REQUIRE(menu::home_rows(s, rows) == (files ? 5 : 4));
        s.mods = 0; // not read yet
        REQUIRE(menu::home_rows(s, rows) == 4);
    }
    s.firmware = 0;
    s.unchosen = true;
    REQUIRE(menu::home_rows(s, rows) == 4);
    s.unchosen = false;
    s.firmware = &cat.items[2];
    s.picked[0] = 0; // taken
    s.main_selected = menu::item_firmware;
    cat.items[2].kind = store::kind_open_xy;
    cat.items[2].flags |= catalog::flag_loader;
    for (uint32_t item : {menu::item_content, menu::item_mods, menu::item_device, menu::item_settings})
        REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == item && turn(s, 2, -1) == Action::none));
    REQUIRE(turn(s, 1, 1) == Action::none);
    // SHIFT + m4 does nothing while the next boot changes nothing
    REQUIRE(menu::key(s, menu::key_shift, true) == Action::redraw); // the labels change with SHIFT
    REQUIRE(menu::key(s, menu::key_shift, true) == Action::none);
    REQUIRE((press(s, m4) == Action::none && s.screen == Screen::main && !menu::page_note(s)));
    REQUIRE(menu::key(s, menu::key_shift, false) == Action::redraw);
    // a content change whose source is missing (undo_offer): m2 undoes it, m4 waits for that, from any page
    s.undo_offer = s.pending = true;
    REQUIRE((press(s, m2) == Action::undo && press(s, m4) == Action::redraw && s.screen == Screen::main));
    s.screen = Screen::content;
    REQUIRE((press(s, m4) == Action::redraw && s.screen == Screen::main));
    s.undo_offer = false;
    REQUIRE((press(s, m2) == Action::none && press(s, m4) == Action::apply && s.screen == Screen::main));
    s.pending = false;
    // m1: Review, only while the next boot changes something
    REQUIRE(press(s, m1) == Action::none);
    listed(s, {{changes::k_mod, "alpha"}});
    menu::key(s, menu::key_shift, true);
    REQUIRE(press(s, m1) == Action::none); // (SHIFT + m1 only goes back)
    menu::key(s, menu::key_shift, false);
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::changes));
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::main));
    listed(s, {});
    for (uint32_t made = 0; made != 4; ++made) { // one the caller has not listed yet
        REQUIRE(press(s, m1) == Action::none);
        s.unlisted = made == 0;
        s.picked[0] = made == 1 ? 'a' : 0;
        s.mods_edited = made == 2;
        s.pack_op = made == 3 ? menu::pack_op_toggle : 0;
        REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::changes));
        s.screen = Screen::main;
        s.unlisted = s.mods_edited = false;
        s.picked[0] = 0;
        s.pack_op = 0;
    }
    menu::start(s, 0);
    REQUIRE((menu::key(s, m4, false) == Action::none && menu::key(s, 99, true) == Action::none));
}

TEST_CASE("m4 boots from every page but Uninstall, or says why it can't") {
    cat.count = 1;
    cat.default_index = 0;
    cat.items[0].flags = 1;
    cat.items[0].kind = store::kind_official;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    for (Screen page : {Screen::main, Screen::firmware, Screen::content, Screen::mods, Screen::changes,
                        Screen::settings, Screen::device, Screen::about, Screen::uninstall}) {
        const bool boots = page != Screen::uninstall;
        s.screen = page; // (Firmware: on the startup one)
        REQUIRE(press(s, m4) == (boots ? Action::continue_boot : Action::none));
        s.pending = true;
        REQUIRE(press(s, m4) == (boots ? Action::apply : Action::none));
        s.pending = false;
    }
    s.screen = Screen::main;
    cat.default_index = ~0u;
    REQUIRE((press(s, m4) == Action::redraw && !strcmp(s.note, "Choose a startup firmware.")));
    cat.count = 0;
    REQUIRE((press(s, m4) == Action::redraw && !strcmp(s.note, "Nothing to boot yet: add a firmware.")));
}

TEST_CASE("Firmware: m4 boots the selected firmware once, the startup one as everywhere") {
    cat.count = 4;
    cat.default_index = 0;
    const char* const ids[4] = {"opxy-121", "open-xy", "broken", "new"};
    for (uint32_t i = 0; i != 4; ++i) strcpy(cat.items[i].id, ids[i]);
    cat.items[0].flags = cat.items[1].flags = catalog::flag_usable;
    cat.items[2].flags = 0;
    cat.items[3].flags = catalog::flag_pending | catalog::flag_content_missing; // installs at the next boot
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::firmware && menu::once_entry(s) == ~0u));
    REQUIRE((press(s, m4) == Action::continue_boot && !s.once[0]));
    turn(s, 1, 1);
    for (bool pending : {false, true}) {
        s.pending = pending;
        REQUIRE((press(s, m4) == Action::boot_once && !strcmp(s.once, "open-xy") && !s.picked[0]));
        REQUIRE(menu::next_startup(s) == &cat.items[0]);
        REQUIRE(shift(s, m4) == (pending ? Action::apply_stay : Action::none)); // as everywhere
    }
    REQUIRE(menu::boots(Action::boot_once));
    s.base_marks = 1u << 1; // marked for deletion: why not
    REQUIRE((menu::once_blocked(s, 1) && press(s, m4) == Action::redraw && s.note == menu::note_marked));
    s.base_marks = 0;
    s.refusal_disk = "Not enough space: free 12 MiB more.";
    REQUIRE((menu::once_blocked(s, 1) && press(s, m4) == Action::redraw && s.note == s.refusal_disk));
    s.refusal_disk = 0;
    turn(s, 1, 1); // can't boot: the page says so already
    REQUIRE((menu::once_blocked(s, 2) && press(s, m4) == Action::none));
    turn(s, 1, 1);
    REQUIRE((!menu::once_blocked(s, 3) && press(s, m4) == Action::boot_once && !strcmp(s.once, "new")));
    s.undo_offer = true; // Home's offer first
    REQUIRE((press(s, m4) == Action::redraw && s.screen == Screen::main));
    s.undo_offer = false;
    cat.default_index = ~0u; // no startup firmware needed
    s.screen = Screen::firmware;
    REQUIRE((menu::cannot_boot(s) && press(s, m4) == Action::boot_once));
}

TEST_CASE("Mods: m4 resumes paused mods, then boots") {
    static open_xy::Table t;
    open_xy::clear(t);
    cat.count = 1;
    cat.default_index = 0;
    cat.items[0].flags = 1;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.screen = Screen::mods;
    s.mods = &t;
    t.held = open_xy::held_crashes;
    REQUIRE((press(s, m4) == Action::continue_boot && !s.mods_resume)); // no mods: nothing to resume
    t.files = 1;
    s.pending = true;
    for (int i = 0; i != 2; ++i) // (the second press never boots: the caller is still at it)
        REQUIRE((press(s, m4) == Action::redraw && s.mods_resume && s.screen == Screen::mods));
    REQUIRE(shift(s, m4) == Action::apply_stay);
    s.screen = Screen::main; // from any other page it boots
    REQUIRE(press(s, m4) == Action::apply);
    s.screen = Screen::mods;
    s.mods_resume = false; // done
    t.held = open_xy::held_none;
    REQUIRE((press(s, m4) == Action::apply && !s.mods_resume));
}

TEST_CASE("Home while storage is not there: no key does anything") {
    menu::State s;
    menu::start(s, 0);
    REQUIRE(s.storage == menu::storage_unknown);
    s.storage = menu::storage_waiting;
    REQUIRE(!strcmp(menu::boot_label(s), ""));
    for (uint32_t view : {menu::storage_checking, menu::storage_unavailable}) {
        s.storage = view;
        REQUIRE(!strcmp(menu::boot_label(s),
                        view == menu::storage_unavailable ? "Storage unavailable" : "Starting storage..."));
        for (uint32_t k : {m1, m2, m3, m4, knob1, menu::turn_key(1, true), menu::turn_key(2, true)})
            REQUIRE((press(s, k) == Action::none && s.screen == Screen::main && !s.note));
    }
}

TEST_CASE("Settings: knob 1 the row, knob 2 its value, m3 the next one") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.main_selected = menu::item_settings;
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::settings && s.settings_selected == 0));
    REQUIRE((turn(s, 1, -1) == Action::none && turn(s, 1, 2) == Action::redraw &&
             s.settings_selected == settings::row_confirm));
    s.setting_value[settings::row_confirm] = 1;
    REQUIRE((turn(s, 2, 1) == Action::none && turn(s, 2, -1) == Action::set_setting &&
             s.settings_picked == 1u << settings::row_confirm && !s.setting_value[settings::row_confirm]));
    for (uint32_t k : {m3, knob1, knob2}) { // the next value, wrapping
        const uint8_t was = s.setting_value[settings::row_confirm];
        REQUIRE((press(s, k) == Action::set_setting && s.setting_value[settings::row_confirm] == !was));
    }
    for (uint32_t k : {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play),
                       uint32_t(menu::key_stop), m2, knob1 + 2, menu::turn_key(3, true)})
        REQUIRE(press(s, k) == Action::none);
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::main && press(s, knob1) == Action::redraw &&
             s.settings_selected == settings::row_confirm)); // where it was left
    REQUIRE((turn(s, 1, 9) == Action::none && s.settings_selected == settings::row_workspaces)); // the last one
}

TEST_CASE("Device: each row opens its page, and back leads to that row") {
    using App = menu::Bluetooth::App;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.settings_selected = settings::row_saver;
    s.main_selected = menu::item_device;
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::device && s.device_selected == 0));
    const Screen pages[] = {Screen::versions, Screen::device, Screen::about, Screen::uninstall};
    for (uint32_t row = 0; row != 4; ++row) {
        REQUIRE((s.device_selected == row && turn(s, 2, 1) == Action::none && press(s, m2) == Action::none &&
                 shift(s, m3) == Action::none));
        for (uint32_t k : {m3, knob1, knob2}) {
            REQUIRE((press(s, k) == (pages[row] == Screen::device ? Action::tutorial : Action::redraw) &&
                     s.screen == pages[row] && !s.settings_picked));
            if (pages[row] != Screen::device) REQUIRE(press(s, m1) == Action::redraw);
            REQUIRE((s.screen == Screen::device && s.device_selected == row));
        }
        turn(s, 1, 1);
    }
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::main && s.main_selected == menu::item_device &&
             s.settings_selected == settings::row_saver));
    // the install page that XY Forever opened by itself: done, it leads back over the versions to their row
    s.bluetooth.have[2] = true;
    REQUIRE((menu::bluetooth_open(s, App::v102) == Action::bluetooth_check && press(s, m1) == Action::redraw &&
             s.screen == Screen::versions && press(s, m1) == Action::redraw && s.screen == Screen::device &&
             s.device_selected == 0));
}

TEST_CASE("the Bluetooth question: m1 leads to where it opened, or starts what waited; m3 and m4 do nothing") {
    using B = menu::Bluetooth;
    for (Screen from : {Screen::main, Screen::firmware, Screen::content, Screen::mods, Screen::settings, Screen::device,
                        Screen::versions, Screen::about})
        for (bool installed : {false, true}) {
            menu::State s;
            menu::start(s, &cat);
            s.storage = menu::storage_ready;
            s.screen = from;
            s.settings_selected = 2;
            REQUIRE(menu::bluetooth_offer(s, B::App::v102, B::no_start) == Action::bluetooth_check);
            s.bluetooth.phase = B::ready;
            REQUIRE((press(s, m2) == Action::none && press(s, m3) == Action::none && press(s, m4) == Action::none &&
                     press(s, menu::key_play) == Action::none && s.screen == Screen::bluetooth && !s.hold)); // no power
            if (installed) s.bluetooth.offers = false, s.bluetooth.phase = B::done; // (the caller's, as the hold ends)
            REQUIRE((press(s, m1) == Action::redraw && s.screen == from && s.settings_selected == 2));
            const char* const note = menu::page_note(s);
            REQUIRE((installed ? !note : std::string(note) == "You can install it later under device."));
            if (note) REQUIRE(menu::informs(note));
        }
    for (B::Start starts : {B::start_default, B::start_once}) {
        const Action goes = starts == B::start_once ? Action::boot_applied : Action::continue_boot;
        menu::State s;
        menu::start(s, &cat);
        s.storage = menu::storage_ready;
        menu::bluetooth_offer(s, B::App::v102, starts);
        s.bluetooth.phase = B::ready;
        REQUIRE((press(s, m1) == goes && s.screen == Screen::main));
        menu::bluetooth_offer(s, B::App::v102, starts);
        s.bluetooth.offers = false;
        s.bluetooth.phase = B::done;
        if (starts == B::start_once) REQUIRE(press(s, m4) == goes);
        REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::main && !s.note));
        // and the page opened by hand leads where it always did
        s.screen = Screen::versions;
        menu::bluetooth_open(s, B::App::v102);
        REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::versions && !s.note));
    }
}

TEST_CASE("Uninstall: only m2 held to the end of its bar uninstalls") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.screen = Screen::uninstall;
    for (uint32_t os : {0u, 1u, 4u, 7u, 8u}) {
        s.uninstall_os = os;
        REQUIRE((press(s, m2) == Action::none && !s.hold));
    }
    s.uninstall_os = 2;
    for (uint32_t k : {m3, m4, uint32_t(menu::key_play), uint32_t(menu::key_stop), knob1, menu::turn_key(1, true)})
        REQUIRE((press(s, k) == Action::none && !s.hold));
    REQUIRE((shift(s, m2) == Action::redraw || !s.hold));
    REQUIRE(!s.hold);
    REQUIRE((menu::key(s, m2, true) == Action::redraw && s.hold));
    menu::hold_step(s, 5000);
    REQUIRE((menu::hold_step(s, 5000 + menu::hold_ms / 2) == Action::none && s.hold_for == menu::hold_ms / 2));
    REQUIRE(menu::hold_due(s) == 5000 + menu::hold_ms);
    REQUIRE((menu::key(s, m1, true) == Action::none && s.screen == Screen::uninstall)); // the bar has the keys
    REQUIRE((menu::key(s, m2, false) == Action::redraw && !s.hold && menu::page_note(s) == menu::note_hold &&
             menu::informs(menu::page_note(s)))); // let go early: how to do it
    REQUIRE((menu::key(s, m2, true) == Action::redraw && s.hold && !menu::page_note(s)));
    menu::hold_step(s, 7000);
    REQUIRE((menu::hold_step(s, 7000 + menu::hold_ms) == Action::uninstall && !s.hold));
    REQUIRE((menu::key(s, m2, false) == Action::none && s.screen == Screen::uninstall));
}

TEST_CASE("Sound packs: m3 or knob 1's push turns one on or off, m2 deletes or undoes, SHIFT + m3 all") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.main_selected = menu::item_content;
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::content && s.pack_reload && !s.pack_ready));
    REQUIRE((turn(s, 1, 1) == Action::none && press(s, m3) == Action::none)); // nothing read yet
    static const char* const names[3] = {"Snaps", "Douglas Carr", "Old"};
    static const uint8_t flags[3] = {menu::pf_on, 0, menu::pf_unavailable}; // on; off; its record damaged
    s.pack_names = names;
    s.pack_flags = flags;
    s.pack_count = 3;
    s.pack_ready = true;
    s.pack_reload = false;
    for (uint32_t k : {m3, knob1}) {
        REQUIRE((press(s, k) == Action::redraw && s.pack_op == menu::pack_op_toggle));
        REQUIRE((turn(s, 1, 1) == Action::none && press(s, m2) == Action::none)); // not until it is saved
        s.pack_op = menu::pack_op_none;
    }
    REQUIRE((turn(s, 1, 2) == Action::redraw && s.pack_selected == 2 && turn(s, 1, 1) == Action::none));
    for (uint32_t k : {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play),
                       uint32_t(menu::key_stop), knob2, menu::turn_key(2, true)})
        REQUIRE((press(s, k) == Action::none && s.pack_selected == 2));
    REQUIRE((press(s, m3) == Action::none && !s.pack_op)); // damaged: never on, deleted only
    REQUIRE((shift(s, m3) == Action::redraw && s.pack_op == menu::pack_op_all));
    s.pack_op = menu::pack_op_none;
    REQUIRE((press(s, m2) == Action::redraw && !s.hold && s.pack_op == menu::pack_op_delete));
    s.pack_op = menu::pack_op_none;
    turn(s, 1, -2);
    static const uint8_t marked[3] = {menu::pf_marked | menu::pf_changes, 0, menu::pf_unavailable};
    s.pack_flags = marked; // the caller: saved, listed as marked
    REQUIRE((press(s, m3) == Action::redraw && !s.pack_op && menu::page_note(s) == menu::note_marked));
    REQUIRE((press(s, m2) == Action::redraw && s.pack_op == menu::pack_op_keep));
    menu::rescan(s, &cat); // a rescan keeps the rows (read again meanwhile: no frame without them) and the save
    REQUIRE((s.screen == Screen::content && s.pack_reload && s.pack_ready && s.pack_count == 3 &&
             s.pack_names == names && s.pack_flags == marked && s.pack_op == menu::pack_op_keep));
    s.pack_op = menu::pack_op_none;
    s.pack_result = "Can't save: try again.";
    menu::rescan(s, &cat);
    REQUIRE((s.pack_result && press(s, m1) == Action::redraw && s.screen == Screen::main));
    s.pack_reload = false; // the caller took it
    menu::rescan(s, &cat); // home: its row and the count stay, never another page
    REQUIRE((s.screen == Screen::main && s.main_selected == menu::item_content && !s.pack_reload && s.pack_ready &&
             s.pack_count == 3));
}

TEST_CASE("Review: m2 undoes a row, m3 every one; refusals before anything starts") {
    cat.count = 1;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY 1.2.1");
    cat.items[0].flags = 1;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    listed(s, {{changes::k_mod, "alpha"}, {changes::k_pack, "beta"}, {changes::k_startup, "OP-XY 1.2.5"}});
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::changes && s.changes_selected == 0));
    for (uint32_t k : {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play),
                       uint32_t(menu::key_stop), knob1, knob2, menu::turn_key(2, true)})
        REQUIRE((press(s, k) == Action::none && s.screen == Screen::changes));
    REQUIRE((turn(s, 1, -1) == Action::none && turn(s, 1, 1) == Action::redraw && s.changes_selected == 1));
    REQUIRE((press(s, m2) == Action::undo_change && s.entry == 1 && !s.hold));
    REQUIRE(press(s, m3) == Action::undo_all);
    listed(s, {}); // nothing listed: nothing to undo
    REQUIRE((press(s, m2) == Action::none && press(s, m3) == Action::none));
    // a refusal: m4 says it, no action (nothing starts), and it stands while it holds
    s.pending = true;
    REQUIRE(press(s, m4) == Action::apply);
    s.refusal_disk = "Not enough space: free 12 MiB more.";
    REQUIRE((press(s, m4) == Action::redraw && s.note == s.refusal_disk && menu::cannot_boot(s) == s.refusal_disk));
    REQUIRE((shift(s, m4) == Action::redraw && s.note == s.refusal_disk)); // SHIFT + m4 too
    // the startup firmware marked for deletion: none is left to boot, on every page, until another is chosen
    s.refusal_disk = 0;
    s.base_marks = 1u << 0;
    REQUIRE((!menu::next_startup(s) && menu::saved_startup(s) == &cat.items[0]));
    for (Screen page : {Screen::main, Screen::changes, Screen::content, Screen::mods, Screen::settings}) {
        s.screen = page;
        REQUIRE((press(s, m4) == Action::redraw && s.screen == page &&
                 !strcmp(menu::page_note(s), "Choose a startup firmware.") && !menu::informs(s.note)));
        REQUIRE(shift(s, m4) == Action::apply_stay); // the changes alone (room for a firmware)
    }
    s.base_marks = 0;
    s.pending = false;
    REQUIRE(press(s, m4) == Action::continue_boot);
}

TEST_CASE("Firmware and Review: the selection stays on its item when the list changes") {
    static catalog::Catalog before, after;
    before.count = 3;
    before.default_index = 0;
    const char* const ids[] = {"a", "b", "c"};
    for (uint32_t i = 0; i != 3; ++i) {
        strcpy(before.items[i].id, ids[i]);
        before.items[i].kind = store::kind_custom;
        before.items[i].flags = catalog::flag_usable;
    }
    after = before;
    after.items[0] = before.items[2]; // "a" went, "c" is first now
    after.count = 2;
    menu::State s;
    menu::start(s, &before);
    s.storage = menu::storage_ready;
    REQUIRE((press(s, knob1) == Action::redraw && turn(s, 1, 1) == Action::redraw && turn(s, 1, 1) == Action::redraw));
    menu::rescan(s, &after);
    REQUIRE(s.base_selected == 0);
    REQUIRE((press(s, m2) == Action::mark_base && !strcmp(after.items[s.entry].id, "c") && s.unlisted));
    REQUIRE(menu::still_marks(s));
    menu::rescan(s, &before); // m2's firmware moves before the caller looks: entry follows it
    REQUIRE((menu::still_marks(s) && !strcmp(before.items[s.entry].id, "c")));
    s.base_marks = 1u << 2; // marked meanwhile: m2 again would take that away
    REQUIRE(!menu::still_marks(s));
    s.base_marks = 0;
    before.count = 2; // gone, another in its place or none
    REQUIRE(!menu::still_marks(s));
    menu::rescan(s, &after);
    after.count = 0; // gone: none
    menu::rescan(s, &after);
    REQUIRE((s.base_selected == 0 && press(s, m2) == Action::none));
    // Review: by kind and name, a pack's index moves with each reading
    static changes::List l;
    changes::Row was, rows[4];
    changes::use(l, rows, 4);
    changes::add(l, changes::k_pack, true, 0, "x");
    changes::add(l, changes::k_pack, true, 4, "y");
    changes::hold(was, l, 1);
    changes::clear(l);
    changes::add(l, changes::k_pack, true, 3, "y");
    REQUIRE(changes::where(l, was) == 0);
    changes::clear(l);
    REQUIRE(changes::where(l, was) == ~0u);
}

TEST_CASE("the status box: what a line is, by its text") {
    REQUIRE((menu::informs("OP-XY 1.2.1 is kept for recovery.") && menu::informs(menu::note_marked_first)));
    REQUIRE((menu::waits("Busy: try again.") && menu::waits("Settings are still being read.")));
    REQUIRE((!menu::informs("Can't save the change.") && !menu::waits("Can't save the change.")));
}

TEST_CASE("Firmware: knob 1 moves, m3 or its push makes one the startup firmware, m2 deletes") {
    cat.count = 3;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY");
    cat.items[0].kind = store::kind_official;
    cat.items[0].flags = 1;
    strcpy(cat.items[1].id, "mods-a"); // a build slot: not a base
    cat.items[1].kind = store::kind_open_xy;
    cat.items[1].flags = 1 | catalog::flag_mod_set;
    strcpy(cat.items[2].id, "opxy-125");
    strcpy(cat.items[2].name, "OP-XY");
    cat.items[2].kind = store::kind_official;
    cat.items[2].flags = catalog::flag_content_missing;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    uint32_t rows[menu::max_bases];
    REQUIRE((menu::bases(s, rows) == 2 && rows[0] == 0 && rows[1] == 2));
    s.firmware = &cat.items[2]; // the list opens with the startup one selected
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::firmware && s.base_selected == 1));
    REQUIRE((press(s, m3) == Action::none && turn(s, 1, 1) == Action::none)); // it is that already
    s.firmware = &cat.items[0];
    for (uint32_t k : {m3, knob1}) {
        REQUIRE((press(s, k) == Action::pick_startup && !strcmp(s.picked, cat.items[2].id) &&
                 s.screen == Screen::firmware));
        s.picked[0] = 0;
        s.firmware = &cat.items[0];
    }
    REQUIRE((press(s, m2) == Action::mark_base && s.entry == 2 && !s.hold));
    s.base_marks = 1u << 2; // marked: not picked, the line says why
    REQUIRE((press(s, m3) == Action::redraw && menu::page_note(s) == menu::note_marked));
    REQUIRE((press(s, knob2) == Action::redraw && !menu::page_note(s))); // any key: the line goes
    REQUIRE((press(s, m2) == Action::mark_base && s.entry == 2)); // the caller takes the mark away
    s.base_marks = 0;
    for (uint32_t k : {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play),
                       uint32_t(menu::key_stop), knob2, menu::turn_key(2, true)})
        REQUIRE((press(s, k) == Action::none && s.screen == Screen::firmware));
    REQUIRE((turn(s, 1, -1) == Action::redraw && s.base_selected == 0));
    menu::rescan(s, &cat); // a rescan keeps the page and its row
    REQUIRE((s.screen == Screen::firmware && s.base_selected == 0));
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::main));
    cat.count = 0;
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::firmware && !menu::bases(s, rows)));
    REQUIRE((press(s, m2) == Action::none && press(s, m3) == Action::none && turn(s, 1, 1) == Action::none));
}

TEST_CASE("Mods: knob 1 the filter, knob 2 the mod, m3 or its push turns it, SHIFT + m3 all") {
    static open_xy::Table t;
    open_xy::clear(t);
    t.files = 2;
    for (uint32_t i = 0; i != 2; ++i) strcpy(t.rows[i].name, i ? "beta" : "alpha");
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.screen = Screen::mods;
    REQUIRE((press(s, m3) == Action::none && turn(s, 2, 1) == Action::none)); // not read yet
    s.mods = &t;
    menu::show_mods(s, 0);
    REQUIRE(t.shown == 2);
    const bool was = open_xy::on(t.rows[t.list[0]]);
    REQUIRE((press(s, m3) == Action::redraw && s.mods_edited && open_xy::on(t.rows[t.list[0]]) == !was));
    REQUIRE((press(s, knob2) == Action::redraw && open_xy::on(t.rows[t.list[0]]) == was));
    REQUIRE((turn(s, 2, 1) == Action::redraw && s.mods_selected == 1 && turn(s, 2, 1) == Action::none));
    REQUIRE((press(s, knob1) == Action::none && press(s, m2) == Action::redraw && s.mods_line)); // a file not known
    open_xy::Row& beta = t.rows[t.list[1]];
    beta.print = 7;
    s.mods_edited = false;
    REQUIRE((press(s, m2) == Action::redraw && s.mods_edited && beta.marked == 7 && !s.mods_line));
    REQUIRE((press(s, m2) == Action::redraw && !beta.marked));
    REQUIRE((turn(s, 1, 1) == Action::redraw && t.filter == 1 && turn(s, 1, -1) == Action::redraw && !t.filter &&
             s.mods_selected == 1)); // each filter keeps its row
    REQUIRE((shift(s, m3) == Action::redraw && open_xy::count_on(t) == 2));
    REQUIRE((shift(s, m3) == Action::redraw && open_xy::count_on(t) == 0));
}

TEST_CASE("Firmware: a full library, every entry a row (knob 1, SHIFT's jumps, m2, home's knob 2)") {
    cat.count = catalog::max_entries;
    cat.default_index = 0;
    for (uint32_t i = 0; i != cat.count; ++i) {
        cat.items[i].id[0] = char('a' + i), cat.items[i].id[1] = 0;
        strcpy(cat.items[i].name, "OP-XY");
        cat.items[i].kind = store::kind_official;
        cat.items[i].flags = 1;
    }
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.firmware = &cat.items[0];
    uint32_t rows[menu::max_bases];
    REQUIRE(menu::bases(s, rows) == catalog::max_entries);
    REQUIRE((press(s, knob1) == Action::redraw && s.screen == Screen::firmware && s.base_selected == 0));
    REQUIRE((shift(s, menu::turn_key(1, true)) == Action::redraw && s.base_selected == 6)); // six rows a step
    REQUIRE((turn(s, 1, 99) == Action::none && s.base_selected == catalog::max_entries - 1));
    REQUIRE((press(s, m2) == Action::mark_base && s.entry == catalog::max_entries - 1));
    REQUIRE((press(s, knob1) == Action::pick_startup && s.firmware == &cat.items[catalog::max_entries - 1]));
    REQUIRE((press(s, m1) == Action::redraw && s.screen == Screen::main));
    s.firmware = &cat.items[0];
    for (uint32_t i = 1; i != catalog::max_entries; ++i) { // home's knob 2 steps to every entry
        REQUIRE((turn(s, 2, 1) == Action::pick_startup && s.firmware == &cat.items[i]));
    }
    REQUIRE(turn(s, 2, 1) == Action::none);
    // A pick leaves another action's entry alone (m2's mark, not taken yet, must not move to another row), and a rescan
    // keeps the picks not taken yet.
    s.entry = 3;
    s.settings_picked = 1u << settings::row_saver;
    s.setting_value[settings::row_saver] = 4;
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && s.entry == 3));
    menu::rescan(s, &cat);
    REQUIRE((!strcmp(s.picked, cat.items[catalog::max_entries - 2].id) &&
             s.settings_picked == 1u << settings::row_saver && s.setting_value[settings::row_saver] == 4));
}

TEST_CASE("menu: a line only for information goes passing_ms after it is drawn; a failure stays until a key") {
    cat.count = 1;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY 1.2.1");
    cat.items[0].flags = 1;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    static const char note[] = "OP-XY 1.2.1 is the default.";
    menu::pass_line(s, note);
    REQUIRE((!menu::passing_step(s, 1000) && menu::passing_due(s) == 1000 + menu::passing_ms)); // drawn from here
    menu::rescan(s, &cat); // a library read keeps it, and its time
    REQUIRE((!menu::passing_step(s, 1000 + menu::passing_ms - 1) && s.passing == note));
    REQUIRE((menu::passing_step(s, 1000 + menu::passing_ms) == note && !s.passing && !menu::passing_due(s)));
    REQUIRE(!menu::passing_step(s, 9000)); // gone once: one draw
    menu::pass_line(s, note);
    menu::pass_line(s, 0); // replaced (a failure, a new line): nothing passes
    REQUIRE((!menu::passing_step(s, 1000) && !menu::passing_step(s, 9000) && !menu::passing_due(s)));
    // What a computer does now shows instead of it, until its time is over; what is wrong stays above that.
    static const char failed[] = "Can't set the startup firmware.", installs[] = "USB: installing XY Forever";
    ui::Chrome chrome = {};
    char room[open_xy::problem_bytes];
    const auto says = [&](const char* line) { return menu::status_line(s, line, &chrome, room); };
    menu::pass_line(s, note);
    REQUIRE((says(note) == note && !menu::passing_step(s, 1000)));
    chrome.activity = installs;
    REQUIRE((says(note) == installs && says(failed) == failed));
    chrome.activity = 0;
    REQUIRE(says(note) == note);
    chrome.activity = installs;
    REQUIRE((menu::passing_step(s, 1000 + menu::passing_ms) == note && says(" ") == installs));
    // A page's failure stays however long, until the next key press (its own line, if it fails again, after it).
    s.screen = Screen::changes;
    s.changes_note = "Busy: try again.";
    REQUIRE((!s.pressed && s.changes_note));
    REQUIRE((menu::key(s, menu::key_track1 + 1, true) == Action::redraw && !s.changes_note && s.pressed));
    s.pressed = false;
    REQUIRE((menu::key(s, menu::key_track1 + 1, false) == Action::none && !s.pressed)); // a release is no key press
}

TEST_CASE("home: SHIFT + m4 applies what m4 would change before the boot, and stays") {
    cat.count = 1;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY 1.2.1");
    cat.items[0].flags = 1;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    REQUIRE((!menu::applies(s) && shift_m4(s) == Action::none));
    s.workspace_due = true; // only the workspace: m4 would swap it
    REQUIRE(shift_m4(s) == Action::apply_stay);
    s.workspace_due = false;
    s.pending = true;
    REQUIRE((shift_m4(s) == Action::apply_stay && press(s, m4) == Action::apply));
    // refused as a boot is: no room, storage not there (no firmware: A refuses m4's boot, "not in the library")
    s.refusal_disk = "Too little space for the packs: 2 KiB short.";
    REQUIRE((shift_m4(s) == Action::redraw && s.note == s.refusal_disk));
    s.refusal_disk = 0;
    s.storage = menu::storage_checking;
    s.note = 0;
    REQUIRE((shift_m4(s) == Action::none && !s.note));
    s.storage = menu::storage_ready;
    s.undo_offer = true; // an undo offered: m2's, first
    s.note = 0;
    REQUIRE((!menu::applies(s) && shift_m4(s) == Action::none && !s.note && press(s, m2) == Action::undo));
    s.undo_offer = false;
    // SHIFT still held when the library is read again (a plan's end)
    menu::key(s, menu::key_shift, true);
    menu::rescan(s, &cat);
    REQUIRE((s.shift_held && press(s, m4) == Action::apply_stay));
    REQUIRE((menu::key(s, menu::key_shift, false) == Action::redraw && !s.shift_held));
}

TEST_CASE("a rescan keeps the uninstall's check, a key not seen yet and the Settings row") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.settings_selected = settings::row_saver;
    s.uninstall_os = 2;
    s.pressed = true;
    s.note = "Not enough space for the packs: free 2 KiB.";
    menu::rescan(s, &cat); // on home
    REQUIRE((s.settings_selected == settings::row_saver && s.pressed && !s.note));
    s.screen = Screen::uninstall;
    menu::rescan(s, &cat);
    REQUIRE((s.screen == Screen::uninstall && s.can_uninstall() && menu::key(s, m2, true) == Action::redraw && s.hold));
}

TEST_CASE("Mods: knob 3 shows only this mod's guide and blocks edits until back") {
    static open_xy::Table t;
    open_xy::clear(t);
    t.files = 2;
    strcpy(t.rows[0].name, "alpha");
    strcpy(t.rows[1].name, "beta");
    t.order[1] = 1;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.screen = Screen::mods;
    s.mods = &t;
    menu::show_mods(s, 0);
    const auto knob3 = knob1 + 2;
    REQUIRE((press(s, knob3) == Action::none && s.guide_pending && !s.mods_line));
    s.mods_about = "Summary";
    s.mods_about_row = t.list[0] + 1u;
    s.mods_guide = "Hold MIX and tap REC.";
    REQUIRE((menu::guide_step(s) && s.guide_open && !s.guide_pending));
    REQUIRE((press(s, m2) == Action::none && press(s, m3) == Action::none && !s.mods_edited));
    REQUIRE((press(s, m1) == Action::redraw && !s.guide_open && s.screen == Screen::mods));
    REQUIRE((press(s, knob3) == Action::redraw && press(s, knob3) == Action::redraw && !s.guide_open));
    REQUIRE((turn(s, 2, 1) == Action::redraw && !menu::selected_guide(s)));
    REQUIRE((press(s, knob3) == Action::none && s.guide_pending && !s.mods_line));
    REQUIRE((turn(s, 2, -1) == Action::redraw && !s.guide_pending && !menu::guide_step(s)));
    REQUIRE(turn(s, 2, 1) == Action::redraw);
    REQUIRE(press(s, knob3) == Action::none);
    s.mods_about_row = t.list[1] + 1u;
    s.mods_guide = s.mods_about = ""; // a completed read, even without a description
    REQUIRE((menu::guide_step(s) && !s.guide_open && !s.guide_pending));
    REQUIRE((s.mods_line && !strcmp(s.mods_line, "This mod has no guide.") && menu::informs(s.mods_line)));
    REQUIRE((!menu::passing_step(s, 100) && menu::passing_due(s) == 100 + menu::passing_ms));
    REQUIRE((menu::passing_step(s, 100 + menu::passing_ms) && !menu::page_note(s)));
    REQUIRE((press(s, knob3) == Action::redraw && menu::page_note(s) && !s.mods_edited));
    REQUIRE((turn(s, 2, -1) == Action::redraw && !menu::page_note(s)));
}
