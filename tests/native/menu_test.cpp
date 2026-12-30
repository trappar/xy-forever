// target/ui/menu.hpp: the XY Forever menu state machine.
#include "doctest.h"
#include "ui/menu.hpp"
#include "records/settings.hpp"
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
    menu::start(s, &cat);
    REQUIRE((s.screen == Screen::main && s.main_selected == menu::item_firmware));
    REQUIRE(!strcmp(menu::boot_label(s), "OP-XY 1.2.1"));
    // home is firmware, content, (mods, changes,) settings; knob 1 turns the rows (no wrap), m4 boots. PLAY, STOP,
    // - / +, the other knobs and m1-m3 do nothing here.
    REQUIRE((menu::main_items == 5 && menu::item_content == 1 && menu::item_changes == 3 && menu::item_settings == 4 &&
             !strcmp(menu::main_label(s, menu::item_content), "content") &&
             !strcmp(menu::main_label(s, menu::item_mods), "mods")));
    REQUIRE(press(s, m4) == Action::continue_boot);
    for (uint32_t k : {uint32_t(menu::key_play), uint32_t(menu::key_stop), uint32_t(menu::key_minus),
                       uint32_t(menu::key_plus), uint32_t(menu::key_track1), uint32_t(menu::key_track1 + 1),
                       uint32_t(menu::key_track1 + 2), uint32_t(menu::key_knob1 + 1), uint32_t(menu::key_knob1 + 3)})
        REQUIRE(press(s, k) == Action::none);
    s.firmware = &cat.items[2]; // the startup base (the caller's)
    REQUIRE((turn(s, 2, 1) == Action::none && turn(s, 1, -1) == Action::none && s.main_selected == 0));
    // knob 2 turned on the firmware row steps through the bases that can boot, clamped (the caller saves the
    // pick, as the Firmware page's knob 2): back from OS 1.2.1 past the one without an image, then forward again.
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && s.firmware == &cat.items[0]));
    REQUIRE((turn(s, 2, -1) == Action::none && turn(s, 2, 1) == Action::pick_startup && s.firmware == &cat.items[2] &&
             !strcmp(s.picked, cat.items[2].id)));
    s.base_marks = 1u << 2; // marked for deletion: stepped past, never picked
    REQUIRE(turn(s, 2, 1) == Action::none);
    s.base_marks = 0;
    s.firmware = &cat.items[2];
    // the mods row only while an Open-XY that loads them starts next: it comes and goes as knob 2 picks, a selection on it moves to
    // the row before it; none chosen: no row
    uint32_t rows[menu::main_items];
    REQUIRE((menu::home_rows(s, rows) == 3 && rows[2] == menu::item_settings));
    cat.items[0].kind = store::kind_open_xy;
    cat.items[0].flags |= catalog::flag_loader;
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && menu::home_rows(s, rows) == 4 && rows[2] == menu::item_mods));
    s.main_selected = menu::item_mods;
    for (uint8_t kind : {store::kind_unknown, store::kind_official, store::kind_unverified, store::kind_custom}) {
        cat.items[0].kind = kind;
        REQUIRE((menu::home_rows(s, rows) == 3 && menu::home_index(s, rows, 3) == 1));
    }
    // an Open-XY whose record says it can't load them: never; one that doesn't say: once there are mod files
    cat.items[0].kind = store::kind_open_xy;
    static open_xy::Table mods;
    open_xy::clear(mods);
    for (uint32_t files : {0u, 2u}) {
        mods.files = files;
        s.mods = &mods;
        cat.items[0].flags = catalog::flag_usable | catalog::flag_no_loader;
        REQUIRE(menu::home_rows(s, rows) == 3);
        cat.items[0].flags = catalog::flag_usable;
        REQUIRE(menu::home_rows(s, rows) == (files ? 4 : 3));
        s.mods = 0; // not read yet
        REQUIRE(menu::home_rows(s, rows) == 3);
    }
    s.firmware = 0;
    s.unchosen = true;
    REQUIRE(menu::home_rows(s, rows) == 3);
    s.unchosen = false;
    s.firmware = &cat.items[2];
    s.main_selected = menu::item_firmware;
    cat.items[2].kind = store::kind_open_xy;
    cat.items[2].flags |= catalog::flag_loader;
    REQUIRE(menu::home_rows(s, rows) == 4); // no changes: no Changes row
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_content));
    REQUIRE((turn(s, 2, -1) == Action::none && turn(s, 2, 1) == Action::none)); // knob 2: the firmware row's only
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_mods));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_settings)); // past changes
    REQUIRE((turn(s, 1, 1) == Action::none && s.main_selected == menu::item_settings));
    s.changes_count = 2;                     // the Changes row comes: knob 1 stops on it
    REQUIRE(
        (menu::home_rows(s, rows) == 5 && turn(s, 1, -1) == Action::redraw && s.main_selected == menu::item_changes));
    s.changes_count = 0; // and goes (its last change undone): the selection is the row before it, not settings
    REQUIRE((menu::home_index(s, rows, menu::home_rows(s, rows)) == 2 && rows[2] == menu::item_mods));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_settings)); // turns on from there
    s.main_selected = menu::item_firmware;
    // SHIFT + m4 does nothing while the next boot changes nothing (the picks taken).
    s.picked[0] = 0;
    REQUIRE(menu::key(s, menu::key_shift, true) == Action::redraw); // home's labels change with SHIFT
    REQUIRE(menu::key(s, menu::key_shift, true) == Action::none);
    REQUIRE((press(s, m4) == Action::none && s.screen == Screen::main && !menu::main_note(s)));
    REQUIRE(menu::key(s, menu::key_shift, false) == Action::redraw);
    // m4 while a content change's source is missing (undo_offer): it undoes that first.
    s.undo_offer = true;
    s.pending = true;
    REQUIRE((press(s, m4) == Action::undo && s.screen == Screen::main));
    s.undo_offer = false;                         // pending ("(to apply)", "(rebuild)", a flip): it converges
    REQUIRE((press(s, m4) == Action::apply && s.screen == Screen::main));
    // the saved selection cannot be built: home's line says why, whichever row is selected; m4 still converges
    // (it fails with that reason).
    s.continue_note = "The saved firmware is missing: pick another.";
    REQUIRE((menu::main_note(s) == s.continue_note && press(s, m4) == Action::apply));
    turn(s, 1, 1);
    REQUIRE(menu::main_note(s) == s.continue_note);
    s.pending = false;
    s.continue_note = 0;
    // Settings is section . setting . value: knob 1 the section, knob 2 its setting, knob 3 the value (set at
    // once: set_setting, with setting_value and settings_picked; a turn clamps, a click wraps). Knob 1's click goes into the
    // section's page (setting . value: knobs 1 and 2), knob 2's into the setting's page (its values: knob 1). m1 back
    // to where each came from; -, +, PLAY and STOP do nothing there.
    menu::start(s, &cat);
    turn(s, 1, 9);
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::settings &&
             s.settings_section == settings::section_startup && menu::settings_row(s) == settings::row_power_on));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main)); // m1: back
    REQUIRE((s.main_selected == menu::item_settings && press(s, menu::key_knob1) == Action::redraw &&
             s.screen == Screen::settings));
    for (uint32_t k :
         {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play), uint32_t(menu::key_stop), m4})
        REQUIRE(press(s, k) == Action::none);
    REQUIRE((turn(s, 1, -1) == Action::none && turn(s, 1, 1) == Action::redraw &&
             s.settings_section == settings::section_usb && menu::settings_row(s) == settings::row_usb));
    REQUIRE((turn(s, 2, 1) == Action::redraw && menu::settings_row(s) == settings::row_confirm));
    REQUIRE(turn(s, 2, 1) == Action::none); // the last setting: clamped
    s.setting_value[settings::row_confirm] = 1;
    REQUIRE((turn(s, 3, 1) == Action::none && turn(s, 3, -1) == Action::set_setting &&
             s.settings_picked == 1u << settings::row_confirm && s.setting_value[settings::row_confirm] == 0));
    REQUIRE((press(s, menu::key_knob1 + 2) == Action::set_setting && s.setting_value[settings::row_confirm] == 1));
    REQUIRE((press(s, menu::key_knob1 + 2) == Action::set_setting && !s.setting_value[settings::row_confirm])); // wraps
    s.setting_value[settings::row_confirm] = 1;
    turn(s, 1, -1);
    REQUIRE(menu::settings_row(s) == settings::row_power_on); // each section keeps its row
    turn(s, 1, 1);
    REQUIRE(menu::settings_row(s) == settings::row_confirm);
    turn(s, 2, -1);
    s.setting_value[settings::row_usb] = settings::usb_serial;
    REQUIRE((press(s, menu::key_knob1 + 2) == Action::set_setting &&
             s.setting_value[settings::row_usb] == settings::usb_mtp_serial));
    REQUIRE((turn(s, 4, 1) == Action::none)); // no fourth column
    // About's facts: read-only, nothing inside.
    turn(s, 1, 2);
    REQUIRE((s.settings_section == settings::section_about && menu::about_shown(s) &&
             press(s, menu::key_knob1 + 1) == Action::none && turn(s, 3, 1) == Action::none));
    // Settings' last row, uninstall: nothing beside it, so only knob 1's push opens its page; m1 back. Only m4 held
    // to the band's end uninstalls: let go early, nothing; the other keys do nothing.
    turn(s, 2, 9);
    REQUIRE((menu::settings_row(s) == settings::info_firmware && press(s, menu::key_knob1 + 1) == Action::none &&
             s.screen == Screen::settings)); // About: facts only
    turn(s, 1, 1);
    REQUIRE((menu::settings_row(s) == settings::row_uninstall && turn(s, 2, 1) == Action::none &&
             turn(s, 3, 1) == Action::none && press(s, menu::key_knob1 + 1) == Action::none &&
             press(s, menu::key_knob1 + 2) == Action::none && press(s, menu::key_knob1 + 3) == Action::none &&
             press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::uninstall && !menu::about_shown(s)));
    for (uint32_t k : {uint32_t(menu::key_play), uint32_t(menu::key_stop), uint32_t(menu::key_knob1)})
        REQUIRE(press(s, k) == Action::none);
    REQUIRE((turn(s, 1, 1) == Action::none && s.screen == Screen::uninstall));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::settings));
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::uninstall));
    s.uninstall_os = 1;
    REQUIRE((press(s, m4) == Action::none && !s.hold));
    s.uninstall_os = 4;
    REQUIRE((press(s, m4) == Action::none && !s.hold));
    s.uninstall_os = 2;
    REQUIRE((menu::key(s, m4, true) == Action::redraw && s.hold));
    menu::hold_step(s, 5000);
    REQUIRE((menu::hold_step(s, 5000 + menu::hold_ms / 2) == Action::redraw && menu::hold_due(s)));
    REQUIRE((menu::key(s, m4, false) == Action::redraw && !s.hold && s.screen == Screen::uninstall));
    REQUIRE((menu::key(s, m4, true) == Action::redraw && s.hold));
    menu::hold_step(s, 7000);
    REQUIRE(
        (menu::hold_step(s, 7000 + menu::hold_ms) == Action::uninstall && !s.hold && s.screen == Screen::uninstall));
    REQUIRE(menu::key(s, m4, false) == Action::none);
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::settings));
    // A section's page: knob 1 the setting, knob 2 its value; back to Settings.
    turn(s, 1, -3);
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::section &&
             s.settings_section == settings::section_usb));
    REQUIRE((turn(s, 1, 1) == Action::redraw && menu::settings_row(s) == settings::row_confirm));
    REQUIRE((turn(s, 2, -1) == Action::set_setting && !s.setting_value[settings::row_confirm] &&
             turn(s, 3, 1) == Action::none));
    s.setting_value[settings::row_confirm] = 1;
    // A setting's page from there: knob 1 its value; back to the section's page, then Settings, then home.
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::setting));
    REQUIRE((turn(s, 1, -1) == Action::set_setting && !s.setting_value[settings::row_confirm]));
    REQUIRE((press(s, menu::key_knob1) == Action::set_setting && s.setting_value[settings::row_confirm])); // the next
    REQUIRE((turn(s, 2, 1) == Action::none && press(s, menu::key_knob1 + 1) == Action::none));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::section));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::settings));
    REQUIRE((press(s, menu::key_knob1 + 1) == Action::redraw && s.screen == Screen::setting)); // knob 2: in
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::settings));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main));
    menu::start(s, 0);
    REQUIRE((menu::key(s, m4, false) == Action::none && menu::key(s, 99, true) == Action::none));
    // while storage starts the first row says so and nothing that needs the library opens; Settings does.
    menu::start(s, 0);
    REQUIRE(s.storage == menu::storage_unknown);
    s.storage = menu::storage_waiting;
    REQUIRE(!strcmp(menu::boot_label(s), ""));
    s.storage = menu::storage_starting;
    REQUIRE(!strcmp(menu::boot_label(s), "Starting storage..."));
    REQUIRE((press(s, m4) == Action::none && s.screen == Screen::main && !s.note)); // the header says it
    for (uint32_t row = menu::item_firmware; row != menu::item_changes; ++row) {
        s.main_selected = row;
        s.note = 0;
        REQUIRE((menu::needs_storage(s, row) && press(s, menu::key_knob1) == Action::none && !s.note &&
                 s.screen == Screen::main));
    }
    REQUIRE(!menu::needs_storage(s, menu::item_settings));
    turn(s, 1, 1);
    REQUIRE((s.main_selected == menu::item_settings && s.note == 0 && press(s, menu::key_knob1) == Action::redraw &&
             s.screen == Screen::settings));
    press(s, menu::key_track1); // m1: back home
    s.storage = menu::storage_checking;
    REQUIRE(!strcmp(menu::boot_label(s), "Starting storage..."));
    s.storage = menu::storage_unavailable;
    REQUIRE((!strcmp(menu::boot_label(s), "Storage unavailable") && press(s, m4) == Action::none && !s.note));
    menu::start(s, &cat);
    s.storage = menu::storage_ready; // the library known: as before
    REQUIRE(press(s, m4) == Action::continue_boot);
    cat.default_index = ~0u;
    REQUIRE(!strcmp(menu::boot_label(s), "Continue (no startup firmware set)"));
}

TEST_CASE("the Content page: a pack installed without our records turns off and deletes as any pack") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.main_selected = menu::item_content;
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::content));
    static const char* const names[1] = {"Miike Snow"};
    static const uint8_t flags[1] = {menu::pf_on};
    s.pack_names = names;
    s.pack_flags = flags;
    s.pack_count = 1;
    s.pack_ready = true;
    s.pack_reload = false;
    REQUIRE((turn(s, 2, -1) == Action::redraw && s.pack_op == menu::pack_op_toggle && !s.pack_result));
    s.pack_op = menu::pack_op_none;
    CHECK(menu::pack_deletable(s));
    CHECK((press(s, menu::key_track1 + 3) == Action::redraw && s.pack_op == menu::pack_op_delete));
}

TEST_CASE("the Content page: pack . on/off, a pack's own page, m4 marks one of ours for deletion") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.main_selected = menu::item_content;
    REQUIRE(
        (press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::content && s.pack_reload && !s.pack_ready));
    REQUIRE(turn(s, 2, 1) == Action::none); // nothing read yet
    static const char* const names[3] = {"Snaps", "Douglas Carr", "Old"};
    // on; off; off and made for another base
    static const uint8_t flags[3] = {menu::pf_on, 0, menu::pf_unavailable};
    s.pack_names = names;
    s.pack_flags = flags;
    s.pack_count = 3;
    s.pack_ready = true;
    s.pack_reload = false;
    // Knob 2 sets the on/off (clockwise on: already on, nothing), its push steps it; the caller saves, then clears it.
    REQUIRE(turn(s, 2, 1) == Action::none);
    REQUIRE((turn(s, 2, -1) == Action::redraw && s.pack_op == menu::pack_op_toggle));
    REQUIRE(turn(s, 1, 1) == Action::none); // not until the last one is saved
    s.pack_op = menu::pack_op_none;
    REQUIRE((press(s, menu::key_knob1 + 1) == Action::redraw && s.pack_op == menu::pack_op_toggle));
    s.pack_op = menu::pack_op_none;
    // Knob 1 moves the selection (clamped); -, +, PLAY and STOP do nothing.
    REQUIRE((turn(s, 1, 2) == Action::redraw && s.pack_selected == 2 && turn(s, 1, 1) == Action::none));
    for (uint32_t k : {menu::key_minus, menu::key_plus, menu::key_play, menu::key_stop})
        REQUIRE((press(s, k) == Action::none && s.screen == Screen::content && s.pack_selected == 2));
    REQUIRE((turn(s, 2, 1) == Action::redraw && !s.pack_op && s.pack_result &&
             !strcmp(s.pack_result, "Can't read this pack: delete it, then add it again."))); // unavailable: never on
    // SHIFT + m3: every pack
    menu::key(s, menu::key_shift, true);
    REQUIRE((press(s, menu::key_track1 + 2) == Action::redraw && s.pack_op == menu::pack_op_all));
    menu::key(s, menu::key_shift, false);
    s.pack_op = menu::pack_op_none;
    // Knob 1's push: the pack's page (on/off, size, runs on, version, by); knob 2 only on its on/off row; m1 back.
    REQUIRE((turn(s, 1, -2) == Action::redraw && s.pack_selected == 0));
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::pack && s.pack_fact == 0));
    REQUIRE(press(s, menu::key_knob1) == Action::none);
    REQUIRE((press(s, m4) == Action::none && !s.hold)); // deletes only where the pack is listed
    REQUIRE((turn(s, 2, -1) == Action::redraw && s.pack_op == menu::pack_op_toggle));
    s.pack_op = menu::pack_op_none;
    REQUIRE((turn(s, 1, menu::pack_facts_count) == Action::redraw && s.pack_fact == menu::pack_facts_count));
    REQUIRE((press(s, menu::key_knob1 + 1) == Action::none && !s.pack_op));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::content));
    // m4 marks the pack for deletion at once (no hold); a marked one's m4 takes the mark away, its knob 2 says why
    // it does not turn.
    REQUIRE((press(s, m4) == Action::redraw && !s.hold && s.pack_op == menu::pack_op_delete && !menu::hold_due(s)));
    s.pack_op = menu::pack_op_none;
    static const uint8_t marked[3] = {menu::pf_marked | menu::pf_changes, 0, menu::pf_unavailable};
    s.pack_flags = marked; // the caller: saved, listed as marked
    REQUIRE((turn(s, 2, 1) == Action::redraw && !s.pack_op &&
             !strcmp(s.pack_result, "Deleted at the next boot: m4 undoes it.")));
    REQUIRE((press(s, m4) == Action::redraw && s.pack_op == menu::pack_op_keep));
    menu::rescan(s, &cat); // a rescan keeps the rows (read again meanwhile: no frame without them) and the save
    REQUIRE((s.screen == Screen::content && s.pack_reload && s.pack_ready && s.pack_count == 3 &&
             s.pack_names == names && s.pack_flags == marked && s.pack_op == menu::pack_op_keep));
    s.pack_flags = flags;
    s.pack_op = menu::pack_op_none;
    // A flip made as a job ends (its rescan before the caller's save): kept, saved once the list is read again.
    REQUIRE((turn(s, 2, -1) == Action::redraw && s.pack_op == menu::pack_op_toggle));
    s.pack_result = "Deleted at the next boot.";
    menu::rescan(s, &cat);
    REQUIRE((s.screen == Screen::content && s.pack_op == menu::pack_op_toggle && s.pack_selected == 0 &&
             s.pack_reload && s.pack_ready && !strcmp(s.pack_result, "Deleted at the next boot.")));
    s.pack_op = menu::pack_op_none;
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main));
    s.pack_reload = false; // the caller took it
    s.main_selected = menu::item_changes; // home: a rescan keeps its row, never another page
    menu::rescan(s, &cat);
    REQUIRE((s.screen == Screen::main && s.main_selected == menu::item_changes && !s.pack_reload && s.pack_ready &&
             s.pack_count == 3)); // home's content count stays too
}

TEST_CASE("Changes: home's count, the list, holding m4 undoes a row, refusals before anything starts") {
    cat.count = 1;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY 1.2.1");
    cat.items[0].flags = 1;
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    uint32_t rows[menu::main_items];
    REQUIRE(menu::home_rows(s, rows) == 3);
    // The caller's list: three rows; home gets the Changes row, its count the caller's.
    static const char* const titles[] = {"alpha", "beta", "firmware"};
    static const char* const values[] = {"on", "off", "OP-XY 1.2.5"};
    static const char* const keeps[] = {" stays off.", " stays on.", 0};
    s.changes_count = s.changes_shown = 3;
    s.change_titles = titles;
    s.change_values = values;
    s.change_keeps = keeps;
    s.pending = true;
    REQUIRE((menu::home_rows(s, rows) == 4 && rows[2] == menu::item_changes &&
             !strcmp(menu::main_label(s, menu::item_changes), "changes")));
    s.main_selected = menu::item_changes;
    REQUIRE(press(s, menu::key_knob1) == Action::redraw);
    REQUIRE((s.screen == Screen::changes && s.changes_selected == 0));
    // Knob 1 turns the list (clamped); rows have no page; -, +, PLAY, STOP and the other knobs do nothing.
    for (uint32_t k :
         {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play), uint32_t(menu::key_stop),
          uint32_t(menu::key_knob1), menu::key_knob1 + 1u, menu::key_track1 + 1u, menu::key_track1 + 2u})
        REQUIRE((press(s, k) == Action::none && s.screen == Screen::changes));
    REQUIRE((turn(s, 2, 1) == Action::none && turn(s, 1, -1) == Action::none));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.changes_selected == 1));
    // m4's press undoes the selected row at once (as on Content): no band, no hold; a row that can't be undone
    // here asks the caller the same way, who says why.
    REQUIRE((menu::key(s, m4, true) == Action::undo_change && s.entry == 1 && !s.hold && !menu::hold_due(s)));
    REQUIRE((menu::key(s, m4, false) == Action::none && !s.hold));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.changes_selected == 2 && turn(s, 1, 1) == Action::none));
    REQUIRE((press(s, m4) == Action::undo_change && s.entry == 2 && !s.hold));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main));
    s.changes_shown = 0; // nothing listed: m4 there does nothing
    s.screen = Screen::changes;
    REQUIRE((press(s, m4) == Action::none && !s.hold));
    s.screen = Screen::main;
    s.changes_shown = 3;
    // a refusal: m4 says it, no action (nothing starts).
    REQUIRE(press(s, m4) == Action::apply);
    s.refusal_disk = "Too little space for the packs: 12.0 MiB short.";
    REQUIRE(press(s, m4) == Action::redraw);
    REQUIRE(menu::main_note(s) == s.refusal_disk);
    s.note = 0;
    REQUIRE(menu::main_note(s) == s.refusal_disk); // it stands while it holds
    REQUIRE(press(s, m4) == Action::redraw);
    s.pending = false; // nothing to change: it boots as it is
    REQUIRE(press(s, m4) == Action::continue_boot);
}

TEST_CASE("Firmware: the bases; knob 1 moves, its push or knob 2 picks the startup one") {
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
    // Knob 1's push on home's firmware row: the list, the startup base selected.
    s.firmware = &cat.items[2];
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::firmware && s.base_selected == 1));
    // knob 1's push and knob 2 (push or turn) pick the selected base (the caller saves it as the startup base);
    // knob 1 turns the list (clamped); m4 asks the caller to mark it for deletion (or to take the mark away); -, +,
    // PLAY, STOP, m2 and m3 do nothing. A marked base is not picked: the line says why.
    REQUIRE((press(s, menu::key_knob1) == Action::pick_startup && !strcmp(s.picked, cat.items[2].id) &&
             s.screen == Screen::firmware));
    s.picked[0] = 0;
    REQUIRE((press(s, menu::key_knob1 + 1u) == Action::pick_startup && !strcmp(s.picked, cat.items[2].id) &&
             s.screen == Screen::firmware));
    s.picked[0] = 0;
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && !strcmp(s.picked, cat.items[2].id)));
    s.entry = 0;
    REQUIRE((press(s, m4) == Action::mark_base && s.entry == 2 && s.screen == Screen::firmware));
    s.base_marks = 1u << 2;
    REQUIRE((press(s, menu::key_knob1 + 1u) == Action::redraw && s.base_note));
    REQUIRE((press(s, menu::key_track1 + 1u) == Action::none && !s.base_note));
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.base_note));
    s.base_marks = 0;
    for (uint32_t k : {uint32_t(menu::key_minus), uint32_t(menu::key_plus), uint32_t(menu::key_play),
                       uint32_t(menu::key_stop), menu::key_track1 + 1u, menu::key_track1 + 2u})
        REQUIRE((press(s, k) == Action::none && s.screen == Screen::firmware && !s.hold));
    REQUIRE(turn(s, 1, 1) == Action::none);
    REQUIRE((turn(s, 1, -1) == Action::redraw && s.base_selected == 0));
    menu::rescan(s, &cat); // a rescan keeps the page and its row
    REQUIRE((s.screen == Screen::firmware && s.base_selected == 0));
    REQUIRE((press(s, menu::key_knob1) == Action::pick_startup && !strcmp(s.picked, cat.items[0].id)));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main)); // m1: back home
    // No base in the library: the page says so.
    cat.count = 0;
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::firmware && !menu::bases(s, rows)));
    REQUIRE((press(s, menu::key_knob1) == Action::none && turn(s, 1, 1) == Action::none));
}

TEST_CASE("Firmware: a full library, every entry a row (knob 1, its push, m4, home's knob 2)") {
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
    REQUIRE((press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::firmware && s.base_selected == 0));
    REQUIRE((turn(s, 1, 99) == Action::none && s.base_selected == catalog::max_entries - 1));
    REQUIRE((press(s, m4) == Action::mark_base && s.entry == catalog::max_entries - 1));
    REQUIRE((press(s, menu::key_knob1) == Action::pick_startup && s.firmware == &cat.items[catalog::max_entries - 1]));
    REQUIRE((press(s, menu::key_track1) == Action::redraw && s.screen == Screen::main));
    s.firmware = &cat.items[0];
    for (uint32_t i = 1; i != catalog::max_entries; ++i) { // home's knob 2 steps to every entry
        REQUIRE((turn(s, 2, 1) == Action::pick_startup && s.firmware == &cat.items[i]));
    }
    REQUIRE(turn(s, 2, 1) == Action::none);
    // A pick leaves another action's entry alone (m4's mark, not taken yet, must not move to another row), and a rescan
    // keeps the picks not taken yet.
    s.entry = 3;
    s.settings_picked = 1u << settings::row_saver;
    s.setting_value[settings::row_saver] = 4;
    REQUIRE((turn(s, 2, -1) == Action::pick_startup && s.entry == 3));
    menu::rescan(s, &cat);
    REQUIRE((!strcmp(s.picked, cat.items[catalog::max_entries - 2].id) &&
             s.settings_picked == 1u << settings::row_saver && s.setting_value[settings::row_saver] == 4));
}

TEST_CASE("home and Settings rows: no mods section, no safe boot") {
    cat.count = 1;
    cat.default_index = 0;
    strcpy(cat.items[0].id, "opxy-121");
    strcpy(cat.items[0].name, "OP-XY 1.2.1");
    cat.items[0].flags = catalog::flag_usable | catalog::flag_loader;
    cat.items[0].kind = store::kind_open_xy;
    menu::State s;
    menu::start(s, &cat);
    uint32_t rows[menu::main_items];
    REQUIRE(menu::home_rows(s, rows) == 4);
    REQUIRE((rows[0] == menu::item_firmware && rows[1] == menu::item_content && rows[2] == menu::item_mods &&
             rows[3] == menu::item_settings));
    s.changes_count = 1;
    REQUIRE((menu::home_rows(s, rows) == 5 && rows[3] == menu::item_changes));
    s.changes_count = 0;
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_content));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_mods));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.main_selected == menu::item_settings));
    REQUIRE((shift_m4(s) == Action::none && !s.note)); // SHIFT + m4, nothing to apply: nothing (no label, no note)
    REQUIRE(press(s, m4) == Action::continue_boot);
    // Settings: start-up, usb, screen, about, uninstall
    REQUIRE((settings::sections == 5 && press(s, menu::key_knob1) == Action::redraw && s.screen == Screen::settings));
    turn(s, 1, 2);
    REQUIRE(s.settings_section == settings::section_screen);
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.settings_section == settings::section_about));
    REQUIRE((turn(s, 1, 1) == Action::redraw && s.settings_section == settings::section_uninstall));
    REQUIRE(turn(s, 1, 1) == Action::none);
    turn(s, 1, -1);
    REQUIRE((turn(s, 1, -1) == Action::redraw && s.settings_section == settings::section_screen));
    menu::rescan(s, &cat);
    REQUIRE(menu::home_rows(s, rows) == 4);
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
    // A page's failure stays however long, until the next key press (its own line, if it fails again, after it).
    s.screen = Screen::changes;
    s.changes_note = "Busy: try again.";
    REQUIRE((!s.pressed && s.changes_note));
    REQUIRE((menu::key(s, menu::key_track1 + 1, true) == Action::none && !s.changes_note && s.pressed));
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
    s.storage = menu::storage_starting;
    s.note = 0;
    REQUIRE((shift_m4(s) == Action::none && !s.note));
    s.storage = menu::storage_ready;
    s.undo_offer = true; // an undo offered: m4's alone
    s.note = 0;
    REQUIRE((!menu::applies(s) && shift_m4(s) == Action::none && !s.note && press(s, m4) == Action::undo));
    s.undo_offer = false;
    // SHIFT still held when the library is read again (a plan's end)
    menu::key(s, menu::key_shift, true);
    menu::rescan(s, &cat);
    REQUIRE((s.shift_held && press(s, m4) == Action::apply_stay));
    REQUIRE((menu::key(s, menu::key_shift, false) == Action::redraw && !s.shift_held));
}

TEST_CASE("a rescan keeps the uninstall's check, a key not seen yet and the Settings section") {
    menu::State s;
    menu::start(s, &cat);
    s.storage = menu::storage_ready;
    s.settings_section = settings::section_about;
    s.uninstall_os = 2;
    s.pressed = true;
    s.note = "Not enough space for the packs: free 2 KiB.";
    menu::rescan(s, &cat); // on home
    REQUIRE((s.settings_section == settings::section_about && s.pressed && !s.note));
    s.screen = Screen::uninstall;
    menu::rescan(s, &cat);
    REQUIRE((s.screen == Screen::uninstall && s.can_uninstall() && menu::key(s, m4, true) == Action::redraw && s.hold));
}
