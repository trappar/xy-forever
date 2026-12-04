// target/xyf_menu.hpp: the XY Forever menu state machine.
#include "doctest.h"
#include "xyf_menu.hpp"
#include "xyf_settings.hpp"
#include <initializer_list>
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
const uint32_t m4 = menu::key_track1 + 3;
// Knob `knob` turned `rows` rows (< 0: back), as key_ui sends it; the last answer.
static Action turn(menu::State& s, uint32_t knob, int rows) {
    Action a = Action::none;
    for (int i = rows < 0 ? -rows : rows; i; --i) a = menu::key(s, menu::turn_key(knob, rows > 0), true);
    return a;
}
static Action shift_m4(menu::State& s) {
    menu::key(s, menu::key_shift, true);
    const Action a = press(s, m4);
    menu::key(s, menu::key_shift, false);
    return a;
}
}  // namespace

TEST_CASE("menu state machine") {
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
    menu::start(s, &cat, false);
    REQUIRE((s.screen == Screen::main && s.main_selected == menu::item_firmware));
    REQUIRE(!strcmp(menu::boot_label(s), "OP-XY 1.2.1"));
    // #187: home is firmware, content, mods, (changes,) settings; knob 1 turns the rows (no wrap), m4 boots. PLAY,
    // STOP, - / +, the other knobs and m1-m3 do nothing here.
    REQUIRE((menu::main_items == 5 && menu::item_content == 1 && menu::item_changes == 3 && menu::item_settings == 4 &&
             !strcmp(menu::main_label(s, menu::item_content), "content")));
    REQUIRE(press(s, m4) == Action::continue_boot);
    for (uint32_t k : {uint32_t(menu::key_play), uint32_t(menu::key_stop), uint32_t(menu::key_minus),
                       uint32_t(menu::key_plus), uint32_t(menu::key_track1), uint32_t(menu::key_track1 + 1),
                       uint32_t(menu::key_track1 + 2), uint32_t(menu::key_knob1 + 1), uint32_t(menu::key_knob1 + 3)})
        REQUIRE(press(s, k) == Action::none);
    REQUIRE((turn(s, 2, 1) == Action::none && turn(s, 1, -1) == Action::none && s.main_selected == 0));
    uint32_t rows[menu::main_items];
    REQUIRE(menu::home_rows(s, rows) == 4); // no changes: no Changes row
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_content));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_mods));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_settings)); // past changes
    REQUIRE((turn(s, 1, 1) == Action::none && s.main_selected == menu::item_settings));
    s.changes_count = 2;                     // the Changes row comes: knob 1 stops on it
    REQUIRE(
        (menu::home_rows(s, rows) == 5 && turn(s, 1, -1) == Action::redraw && s.main_selected == menu::item_changes));
    s.changes_count = 0;                     // and goes: the selection moves to the row after it
    REQUIRE((menu::home_index(s, rows, menu::home_rows(s, rows)) == 3 && rows[3] == menu::item_settings));
    // Knob 1's push goes into a row: Mods opens the page (stage 1 runs it; the menu itself stays on main);
    // firmware has no page until base switching (#188).
    s.main_selected = menu::item_mods;
    REQUIRE((press(s, menu::key_knob1) == Action::open_mods && s.screen == Screen::main));
    s.main_selected = menu::item_firmware;
    REQUIRE(press(s, menu::key_knob1) == Action::none);
    // SHIFT + m4: no setup with mods saved: it says why; with one, safe_mode at once (#197: no confirmation); in safe
    // mode it restores at once.
    REQUIRE(menu::key(s, menu::key_shift, true) == Action::redraw); // home's labels change with SHIFT
    REQUIRE(menu::key(s, menu::key_shift, true) == Action::none);
    REQUIRE((press(s, m4) == Action::redraw && s.screen == Screen::main && menu::main_note(s) &&
             !strcmp(menu::main_note(s), "No mods are saved: the OP-XY already boots without them.")));
    REQUIRE(menu::key(s, menu::key_shift, false) == Action::redraw);
    REQUIRE((turn(s, 1, 1) == Action::redraw && !menu::main_note(s)));
    s.safe_label = "Boot without mods";
    REQUIRE((shift_m4(s) == Action::safe_mode && s.screen == Screen::main));
    s.safe_label = "Restore Open-XY (2 mods)";
    s.safe_restore = true;
    REQUIRE((shift_m4(s) == Action::restore && s.screen == Screen::main));
    s.safe_label = 0;
    s.safe_restore = false;
    // m4 while a content change's source is missing (undo_offer): it undoes that first.
    s.undo_offer = true;
    s.pending = true;
    REQUIRE((press(s, m4) == Action::undo && s.screen == Screen::main));
    s.undo_offer = false;                         // #197: pending ("(to apply)", "(rebuild)", a flip): it converges
    REQUIRE((press(s, m4) == Action::apply && s.screen == Screen::main));
    // #197: the saved selection cannot be built: home's line says why, whichever row is selected; m4 still converges
    // (it fails with that reason).
    s.continue_note = "Too big for the mods memory: turn some mods off.";
    REQUIRE((menu::main_note(s) == s.continue_note && press(s, m4) == Action::apply));
    turn(s, 1, 1);
    REQUIRE(menu::main_note(s) == s.continue_note);
    s.pending = false;
    s.continue_note = 0;
    // #21: Settings: Mod memory, Menu at power-on, USB mode, Ask before USB control (#65), About. PLAY on a setting is change_setting with its
    // row; About opens the About page (the home menu has no Info row) and returns to Settings.
    menu::start(s, &cat, false);
    turn(s, 1, 9);
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::settings && s.settings_selected == 0));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main)); // m1: back
    REQUIRE((s.main_selected == menu::item_settings && press(s, menu::key_knob1) == Action::redraw &&
             s.screen == Screen::settings));
    REQUIRE((turn(s, 3, 1) == Action::redraw && s.settings_selected == 1)); // any knob: - / + here (not redesigned)
    turn(s, 1, -1);
    REQUIRE((settings::rows == 6 && !strcmp(settings::label(settings::row_power_on), "Menu at power-on") &&
             !strcmp(settings::label(settings::row_usb), "USB mode") &&
             !strcmp(settings::label(settings::row_about), "About")));
    REQUIRE((press(s, menu::key_play) == Action::change_setting && s.entry == settings::row_memory));
    press(s, menu::key_plus);
    REQUIRE((press(s, menu::key_play) == Action::change_setting && s.entry == settings::row_power_on));
    press(s, menu::key_plus);
    REQUIRE((press(s, menu::key_play) == Action::change_setting && s.entry == settings::row_usb));
    press(s, menu::key_plus);
    REQUIRE((press(s, menu::key_play) == Action::change_setting && s.entry == settings::row_confirm));
    press(s, menu::key_plus);
    REQUIRE((press(s, menu::key_play) == Action::change_setting && s.entry == settings::row_saver));   // #315
    press(s, menu::key_plus);
    REQUIRE((press(s, menu::key_play) == Action::redraw && s.screen == Screen::info));       // About
    REQUIRE((press(s, menu::key_play) == Action::redraw && s.screen == Screen::settings));
    press(s, menu::key_play);
    REQUIRE((press(s, menu::key_stop) == Action::redraw && s.screen == Screen::settings));
    REQUIRE((press(s, menu::key_stop) == Action::redraw && s.screen == Screen::main));
    // #21: the option list the caller opens on change_setting (any number of options): - / + move and wrap, PLAY
    // picks (pick_setting, back on Settings), STOP leaves it unchanged; the heading's row stays selected.
    {
        static const char* const three[] = {"One", "Two", "Three"};
        press(s, menu::key_knob1);                                      // Settings (still the row), on About
        press(s, menu::key_minus);
        press(s, menu::key_minus);
        press(s, menu::key_minus);
        press(s, menu::key_minus);
        REQUIRE((press(s, menu::key_play) == Action::change_setting && s.entry == settings::row_power_on));
        menu::open_options(s, three, 3, 1);
        REQUIRE(
            (s.screen == Screen::options && s.option_count == 3 && s.option_current == 1 && s.option_selected == 1));
        REQUIRE((press(s, menu::key_plus) == Action::redraw && s.option_selected == 2));
        REQUIRE((press(s, menu::key_plus) == Action::redraw && s.option_selected == 0));   // wraps
        REQUIRE((press(s, menu::key_minus) == Action::redraw && s.option_selected == 2));
        REQUIRE((press(s, menu::key_track1 + 1) == Action::none && press(s, menu::key_shift) == Action::none));
        REQUIRE((press(s, menu::key_stop) == Action::redraw && s.screen == Screen::settings)); // back: nothing picked
        REQUIRE((s.settings_selected == settings::row_power_on && s.option_current == 1));
        press(s, menu::key_play);
        menu::open_options(s, three, 3, 1);
        press(s, menu::key_minus);
        REQUIRE((press(s, menu::key_knob1) == Action::pick_setting && s.screen == Screen::settings &&
                 s.entry == settings::row_power_on && s.option_selected == 0));
        static const char* const ten[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
        menu::open_options(s, ten, 10, 9); // bounded: max_options, current in range
        REQUIRE((s.option_count == menu::max_options && s.option_current == 0));
        press(s, menu::key_stop);
        press(s, menu::key_stop);
        REQUIRE(s.screen == Screen::main);
    }
    // No usable firmware and nothing built in: home is firmware ("none") and settings; m4 says why it cannot boot.
    cat.items[0].flags = cat.items[2].flags = 0;
    menu::start(s, &cat, false);
    REQUIRE((s.screen == Screen::home_empty && s.no_firmware && menu::home_rows(s, rows) == 2 &&
             rows[1] == menu::item_settings));
    REQUIRE((press(s, m4) == Action::redraw && !strcmp(s.note, "No firmware to boot yet.")));
    REQUIRE((turn(s, 1, 1) == Action::redraw && press(s, menu::key_knob1) == Action::redraw &&
             s.screen == Screen::settings));
    REQUIRE((press(s, menu::key_stop) == Action::redraw && s.screen == Screen::home_empty));
    menu::start(s, &cat, true);
    REQUIRE((s.screen == Screen::main && !s.no_firmware)); // built-in copy counts
    menu::start(s, 0, true);
    REQUIRE(!strcmp(menu::boot_label(s), "Continue (built-in OP-XY)"));
    REQUIRE((menu::key(s, m4, false) == Action::none && menu::key(s, 99, true) == Action::none));
    // 193: while storage starts the first row says so and nothing that needs the library opens; Settings does.
    menu::start(s, 0, true);
    REQUIRE(s.storage == menu::storage_unknown);
    s.storage = menu::storage_waiting;
    REQUIRE(!strcmp(menu::boot_label(s), ""));
    s.storage = menu::storage_starting;
    REQUIRE(!strcmp(menu::boot_label(s), "Starting storage..."));
    REQUIRE(
        (press(s, m4) == Action::redraw && s.screen == Screen::main && !strcmp(s.note, "Storage is still starting.")));
    for (uint32_t row = menu::item_firmware; row != menu::item_changes; ++row) {
        s.main_selected = row;
        s.note = 0;
        REQUIRE((menu::needs_storage(s, row) && (press(s, menu::key_knob1) == Action::redraw || !row) &&
                 s.screen == Screen::main));
    }
    REQUIRE(!menu::needs_storage(s, menu::item_settings));
    turn(s, 1, 1);
    REQUIRE((s.main_selected == menu::item_settings && s.note == 0 && press(s, menu::key_knob1) == Action::redraw &&
             s.screen == Screen::settings));
    press(s, menu::key_stop);
    s.storage = menu::storage_checking;
    REQUIRE(!strcmp(menu::boot_label(s), "Starting storage..."));
    s.storage = menu::storage_unavailable;
    REQUIRE((!strcmp(menu::boot_label(s), "Storage unavailable") && press(s, m4) == Action::redraw &&
             !strcmp(s.note, "Storage unavailable: the firmware library can't be read.")));
    menu::start(s, &cat, true);
    s.storage = menu::storage_ready; // the library known: as before
    REQUIRE((!menu::needs_storage(s, menu::item_mods) && press(s, m4) == Action::continue_boot));
    cat.default_index = ~0u;
    REQUIRE(!strcmp(menu::boot_label(s), "Continue (no default firmware set)"));
}

TEST_CASE("the Content page (#292): packs toggled as mods are, a pack's own page, SHIFT+M4 deletes one of ours") {
    menu::State s;
    menu::start(s, &cat, true);
    s.storage = menu::storage_ready;
    s.main_selected = menu::item_content;
    REQUIRE(
        (press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::content && s.pack_reload && !s.pack_ready));
    REQUIRE(press(s, menu::key_play) == Action::none); // nothing read yet
    static const char* const names[3] = {"Snaps", "Douglas Carr", "Old"};
    // on and ours; ours, off; ours, off and made for another base
    static const uint8_t flags[3] = {menu::pf_on | menu::pf_ours, menu::pf_ours, menu::pf_ours | menu::pf_unavailable};
    s.pack_names = names;
    s.pack_flags = flags;
    s.pack_count = 3;
    s.pack_ready = true;
    s.pack_reload = false;
    // PLAY (any knob push but knob 1's) asks for the selected pack's on/off; the caller saves it, then clears it.
    REQUIRE((press(s, menu::key_knob1 + 1) == Action::redraw && s.pack_op == menu::pack_op_toggle));
    REQUIRE(press(s, menu::key_plus) == Action::none); // not until the last one is saved
    s.pack_op = menu::pack_op_none;
    REQUIRE((press(s, menu::key_minus) == Action::redraw && s.pack_selected == 2)); // wraps
    REQUIRE((press(s, menu::key_play) == Action::redraw && !s.pack_op && s.pack_result &&
             !strcmp(s.pack_result, "Not made for this firmware."))); // unavailable: never on
    // SHIFT+PLAY: every pack
    menu::key(s, menu::key_shift, true);
    REQUIRE((press(s, menu::key_play) == Action::redraw && s.pack_op == menu::pack_op_all));
    menu::key(s, menu::key_shift, false);
    s.pack_op = menu::pack_op_none;
    // Knob 1's push: into the pack's page; - / + the next pack there; PLAY its on/off; STOP back to the list.
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::pack && s.pack_selected == 2));
    REQUIRE((press(s, menu::key_plus) == Action::redraw && s.screen == Screen::pack && s.pack_selected == 0));
    REQUIRE(press(s, menu::key_knob1) == Action::none);
    REQUIRE((press(s, menu::key_play) == Action::redraw && s.pack_op == menu::pack_op_toggle));
    s.pack_op = menu::pack_op_none;
    REQUIRE((press(s, menu::key_stop) == Action::redraw && s.screen == Screen::content));
    // SHIFT+M4: the delete dialog (M4 alone: nothing; the hold comes with #187); STOP cancels; Delete marks it.
    REQUIRE((press(s, m4) == Action::none && !s.pack_confirm));
    menu::key(s, menu::key_shift, true);
    REQUIRE((menu::key(s, m4, true) == Action::redraw && s.pack_confirm && !s.confirm_accept));
    menu::key(s, menu::key_shift, false);
    REQUIRE((press(s, menu::key_stop) == Action::redraw && !s.pack_confirm && !s.pack_op)); // cancelled
    menu::key(s, menu::key_shift, true);
    menu::key(s, m4, true);
    menu::key(s, menu::key_shift, false);
    press(s, menu::key_plus); // the dialog's Delete
    REQUIRE((press(s, menu::key_play) == Action::redraw && s.pack_op == menu::pack_op_delete && !s.pack_confirm));
    s.pack_op = menu::pack_op_none;
    REQUIRE((press(s, menu::key_stop) == Action::redraw && s.screen == Screen::main));
}

TEST_CASE("Changes (#293): home's count, the list, PLAY undoes a row, refusals before anything starts") {
    cat.count = 1;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY 1.2.1");
    cat.items[0].flags = 1;
    menu::State s;
    menu::start(s, &cat, false);
    s.storage = menu::storage_ready;
    uint32_t rows[menu::main_items];
    REQUIRE(menu::home_rows(s, rows) == 4);
    // The caller's list: two rows; home gets the Changes row, its count the caller's.
    static const char* const titles[] = {"alpha", "Mod memory"};
    static const char* const values[] = {"on", "4 MiB"};
    s.changes_count = s.changes_shown = 2;
    s.change_titles = titles;
    s.change_values = values;
    s.pending = true;
    REQUIRE((menu::home_rows(s, rows) == 5 && rows[3] == menu::item_changes &&
             !strcmp(menu::main_label(s, menu::item_changes), "changes")));
    s.main_selected = menu::item_changes;
    REQUIRE(press(s, menu::key_knob1) == Action::redraw);
    REQUIRE((s.screen == Screen::changes && s.changes_selected == 0));
    REQUIRE(press(s, menu::key_plus) == Action::redraw);
    REQUIRE(press(s, menu::key_play) == Action::undo_change);
    REQUIRE(s.entry == 1);
    REQUIRE(press(s, menu::key_plus) == Action::redraw);   // wraps
    REQUIRE(s.changes_selected == 0);
    REQUIRE(press(s, menu::key_stop) == Action::redraw);
    REQUIRE(s.screen == Screen::main);
    s.changes_shown = 0;   // nothing listed: PLAY there does nothing
    s.screen = Screen::changes;
    REQUIRE(press(s, menu::key_play) == Action::none);
    s.screen = Screen::main;
    s.changes_shown = 2;
    // B7: a refusal: m4 says it, no action (nothing starts); in safe mode only the disk refuses.
    s.refusal_build = "Too big for the mods memory: turn some mods off.";
    REQUIRE(press(s, m4) == Action::redraw);
    REQUIRE(menu::main_note(s) == s.refusal_build);
    s.safe_label = "Restore Open-XY (1 mod)";
    s.safe_restore = true;
    REQUIRE(press(s, m4) == Action::apply);   // the base boots: no build
    REQUIRE(shift_m4(s) == Action::redraw);   // Restore builds: refused
    REQUIRE(menu::main_note(s) == s.refusal_build);
    s.refusal_build = 0;
    REQUIRE(shift_m4(s) == Action::restore);
    s.refusal_disk = "Too little space for the packs: 12.0 MiB short.";
    s.safe_restore = false;
    s.safe_label = "Boot without mods";
    REQUIRE(shift_m4(s) == Action::redraw);   // the packs apply in safe mode too
    REQUIRE(menu::main_note(s) == s.refusal_disk);
    s.note = 0;
    REQUIRE(menu::main_note(s) == s.refusal_disk); // it stands while it holds
    REQUIRE(press(s, m4) == Action::redraw);
    s.pending = false;   // nothing to change: it boots as it is
    REQUIRE(press(s, m4) == Action::continue_boot);
}
