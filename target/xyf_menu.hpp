#ifndef XYF_MENU_HPP
#define XYF_MENU_HPP
#include <stdint.h>
#include "xyf_catalog.hpp"
#include "xyf_settings.hpp"
// XY Forever menu logic (processor b): a pure state machine. Keys in, an
// action out, and a model the UI pages draw. No stock calls, no I/O.
namespace xyf { namespace menu {
// Key enum indices from the stock bootloader table (KLeft/KRight are the
// physical "-" / "+" keys). Stop = back on every screen. A push of any of the four knobs
// (KEncClick1..4 = key_knob1..+3) is PLAY on the pages not redesigned yet (SHIFT + push = SHIFT + PLAY); #187's home
// takes knob 1's push as "go in". The turns come as turn_key().
enum Key : uint32_t {
    key_minus = 53,
    key_plus = 54,
    key_play = 51,
    key_stop = 52,
    key_shift = 55,
    key_track1 = 6,
    key_knob1 = 10,
    knobs = 4,
    tracks = 4
};
// A knob push as PLAY; any other key unchanged.
inline uint32_t as_play(uint32_t k) { return k - key_knob1 < knobs ? uint32_t(key_play) : k; }
// Or'd into - / + for a knob turn's row (key_ui turn_knobs; the Mods page: SHIFT + turn = its filter), with the knob
// (#187: knob n turns column n) in knob_bits: turn_key(n, forward). A page that knows no knobs reads it as - / +.
static const uint32_t key_turn = 0x100u, knob_shift = 10u, knob_bits = 3u << knob_shift;
inline uint32_t turn_key(uint32_t knob, bool forward) {
    return (forward ? uint32_t(key_plus) : uint32_t(key_minus)) | key_turn | ((knob - 1u) & 3u) << knob_shift;
}
inline uint32_t turn_knob(uint32_t k) { return ((k & knob_bits) >> knob_shift) + 1u; }   // 1..4
// #187: what the host's diag.key injects for a knob turn (test only; the PSoC never sends these): key 56 + 2 (n - 1)
// turns knob n back one row, the next key forward.
static const uint32_t key_turn_first = 56, key_turn_last = 63;
// #187: Settings is section . setting . value (Screen::settings), with a section's own page (Screen::section) and a
// setting's own page (Screen::setting); xyf_settings.hpp. The offline stage-2 modes build without them
// (XYF_SETTING_OPTIONS): their narrow stage 1 (XYF_SMALL_CRC, xyf_build.py) has no settings.json and no room; their
// Settings page keeps its rows (PLAY answers nothing there).
#if !defined(XYF_SMALL_CRC)
#define XYF_SETTING_OPTIONS 1
#endif
// content (#292): the Content page (the content packs, beside Mods); pack: a pack's own page. changes (#293): what the
// next boot changes (xyf_changes.hpp), a row each. firmware (#187): the bases (base switching: #188); base: a base's
// own page. info: the offline modes' About page. uninstall (#318): About's Uninstall row's own page (a Settings page).
enum class Screen : uint32_t {
    main,
    info,
    home_empty,
    settings,
    setting,
    content,
    pack,
    changes,
    section,
    firmware,
    base,
    uninstall
};
enum class Action : uint32_t {
    none,
    redraw,          // state changed: draw again
    continue_boot,   // boot the default (or the built-in copy)
    safe_mode,       // "Boot without mods" (at once): the base with its official content, booted (the setup is kept)
    restore,         // "Restore Open-XY": the saved Open-XY back as the default, booted
    open_mods,       // open the Mods page (xyf_mods; stage 1 runs it)
    set_setting, // #187: setting `entry` (xyf_settings.hpp Row) takes value `setting_pick` at once (the caller's;
                 // settings_note: why not)
    undo, // the first row while a content change's source is missing (State::undo_offer): undo it
    apply, // the first row while the saved setup is not applied (pending): converge to it, then boot
    undo_change, // #293, #413: m4 pressed on a Changes row (entry): the caller puts that input back as applied, or
                 // says why not (changes_note)
    uninstall, // #318: m4 held to the end on the Uninstall page: the caller starts the uninstall job (its line in
               // settings_note)
    pick_base, // #407: knob 2 on a Firmware row: catalog entry `entry` is saved as the base the next boot starts
    mark_base // m4 on a Firmware row: catalog entry `entry` marked for deletion, or its mark taken away (the caller's;
    // base_note: why not)
};
// Main menu rows, in order. 188: no MTP mode row (MTP is always on with the composite USB device). #21: no Info
// row (Settings' About). #197: no Uninstall row on home (#318: it is About's last row, and the web app's).
// #187 (the redesign): home is firmware, content, mods, changes (only while the next boot changes something) and
// settings, each with its value; m4 boots and SHIFT + m4 is the safe boot (or Restore). The offline stage-2 modes keep
// the old home (Continue, the safe-mode row, Mods, Settings): their narrow stage 1 has no room for the new frame.
#if defined(XYF_SETTING_OPTIONS)
enum MainItem : uint32_t {
    item_firmware = 0,
    item_content = 1,
    item_mods = 2,
    item_changes = 3,
    item_settings = 4,
    main_items = 5
};
#else
enum MainItem : uint32_t { item_continue = 0, item_safe = 1, item_mods = 2, item_settings = 3, main_items = 4 };
#endif
// 193: what B knows about A's storage, set by the caller every pass (product: xyf_boot::storage_view).
// unknown: not reported (the offline modes, whose stock OS is embedded: "Continue (built-in OP-XY)");
// waiting: the first 400 ms of A's mount (the first row stays blank: a normal library arrives in about
// 250 ms); starting / checking (a long mount: yaffs's full scan, no checkpoint) / repairing: the
// first row says "Starting storage...", nothing that needs the library opens; unavailable: the library
// cannot be read this boot (nothing can boot), the first row says so. ready: the library is known.
enum StorageView : uint32_t {
    storage_unknown = 0,
    storage_ready,
    storage_waiting,
    storage_starting,
    storage_checking,
    storage_repairing,
    storage_unavailable
};
// The offline modes: TRACK1..TRACK4 (keys 6..9) jump to Continue, the safe-mode row, Mods and Settings (the last row).
// #187: they are m1-m4, the buttons under the screen: m1 back, m4 boot. (Keys 10..13 are the knob pushes.)
struct State {
    Screen screen, info_return; // info_return: screen PLAY goes back to from Info
    uint32_t main_selected; // (the "no firmware" home has one row: no selection)
    bool shift_held;
    const catalog::Catalog* catalog; // may be null (library not loaded)
    uint32_t entry; // the setting for set_setting (#407: the catalog entry for pick_base)
    // Set by the caller (xyf_mods_io) every pass. pending: the plan of the saved inputs is not empty (#197; or a
    // toggle flipped is not written yet, or the changes list has a row): PLAY on the first row converges, then boots.
    // continue_label: the first row's text (0: the default's name). continue_note: why the saved selection cannot be
    // built (the first row's status line while it is selected), 0: none.
    // #293 (B7): refusal_build, why the saved mods cannot be built (Continue out of safe mode and Restore Open-XY are
    // refused with it); refusal_disk, why the packs to unpack do not fit (every boot that applies changes is refused):
    // the row's PLAY then says it (note) and nothing starts.
    bool pending;
    const char* continue_label;
    const char* continue_note;
    const char* refusal_build;
    const char* refusal_disk;
    // #293 (B6): the changes list (the caller's, every pass): changes_count rows in all (home's Changes row),
    // changes_shown of them listed (change_titles, change_values; change_keeps: what stays when the row is undone,
    // after its title (" stays off."), 0: not undone here); the Changes screen's row and its line (an undo's).
    uint32_t changes_count, changes_shown, changes_selected;
    const char* const* change_titles;
    const char* const* change_values;
    const char* const* change_keeps;
    const char* changes_note;
    // Set by the caller every pass: the safe-mode row's text, 0 while no setup with mods is saved (the row reads
    // "Boot without mods", dimmed, and PLAY says why); safe_restore: it is "Restore Open-XY". PLAY acts at once
    // (no confirmation). undo_offer: the status line offers to undo a content change whose source is missing
    // (usb_service content_line): PLAY on the first row does that.
    const char* safe_label;
    bool safe_restore, undo_offer;
    // The Settings pages' line. The Mod memory row (xyf_settings.hpp Memory) and its pending mark (the next boot
    // builds it), set by the caller (xyf_mods_io menu_state) every pass. The offline modes: the page's row.
    const char* settings_note;
    uint32_t memory;
    bool memory_pending;
#if !defined(XYF_SETTING_OPTIONS)
    uint32_t settings_selected;
#else
    // #187: the selected section (knob 1 on Settings), each section's selected row, and the page a setting's own page
    // goes back to. setting_value: the settings.json settings' values (xyf_settings.hpp Row; Mod memory's is memory),
    // set by the caller every pass (usb_service settings_view). setting_pick: set_setting's value.
    uint32_t settings_section, setting_pick;
    uint8_t settings_rows[settings::sections], setting_value[settings::rows];
    Screen setting_back;
    // #292, #187: the Content page (Screen::content: pack . on/off) and a pack's own page (Screen::pack: its facts), as
    // the Mods page works. The caller (usb_service_pack_list.ipp) sets every pass: pack_names (what each row shows),
    // pack_flags (PackFlag below), pack_count (rows), pack_ready (read), pack_note (why they cannot be read), disk_text
    // (the header's budget: the disk free after the next boot; disk_short: the packs to unpack do not fit), pack_facts
    // (the selected pack's size, runs on, version, by). The keys set pack_selected, pack_fact (the pack's page's row),
    // pack_reload (the page opened: read it again), pack_op (what to save: PackOp; the caller does it and clears it, its
    // line in pack_result) and the hold band (hold: m4 held on the Uninstall page, hold_step fills
    // it).
    const char* const* pack_names;
    const uint8_t* pack_flags;
    const char* const* pack_facts;
    const char* pack_note;
    const char* pack_result;
    const char* disk_text;
    uint32_t pack_count, pack_selected, pack_fact, pack_op;
    uint32_t hold_since, hold_fill;
    bool pack_ready, pack_reload, disk_short, hold, hold_timed;
    // #417: what the Uninstall page restores, as the uninstall's own check found it (the caller's, every pass:
    // usb_service uninstall_check): 0 not known (the library's entries say), 1 checking, 2 OS 1.2.1, 3 the previous
    // entry, 4 none, 5 the upgrade entry (upgrade/'s other OS).
    uint32_t uninstall_os;
#endif
    // 193: StorageView (the caller's, after start() and every pass) and the line a refused row left (0: none).
    uint32_t storage;
    const char* note;
    // #413: home's line that passes (pass_line: something the user may like to know, not a failure), its time
    // (passing_step), kept across a rescan; pressed: a key was pressed since the caller last looked (key(): a failure's
    // or a refusal's line stays until then).
    const char* passing;
    uint32_t passing_since;
    bool passing_timed, pressed;
    bool no_firmware; // start(): nothing to boot (Screen::home_empty is home)
    // #393: mods switched off (start(): xyf_mods_switch.hpp): home has no Mods row, Settings no mods section, SHIFT +
    // m4 no safe boot (the caller leaves the rest of the mods out: safe_label, refusal_build, the changes list's rows).
    bool mods_off;
#if defined(XYF_SETTING_OPTIONS)
    // #187: while storage starts, is checked or repaired, home's striped bar moves a step each time this does (the
    // caller's, every ~200 ms).
    uint32_t wait_phase;
#endif
#if defined(XYF_SETTING_OPTIONS)
    // #187: home's values and dots, set by the caller (xyf_mods_io menu_state) every pass: the base the next boot
    // starts (firmware, 0: the catalog's default; shown as name and version), how many mods are on (mods_known: the
    // saved setup is read), and a bit per MainItem the next boot changes (the changes list's rows). Content's count
    // comes from pack_flags.
    const catalog::Item* firmware;
    uint32_t mods_on, home_marks;
    bool mods_known;
    // #187: the Firmware page (Screen::firmware: base . running / boots next) and a base's own page (Screen::base: its
    // facts). running: the base the last boot applied (the caller's; 0: firmware). base_off: the add-ons on that the
    // next base turns off (the caller's; 0 until bases can be picked, #188). The keys set base_selected (of bases())
    // and base_fact.
    // base_marks, base_deletable (the caller's, every pass): a bit per catalog entry marked for deletion (the next boot
    // deletes it), and one per entry m4 can mark; base_note: the page's line (why m4 or knob 2 did nothing).
    const catalog::Item* running;
    uint32_t base_off, base_selected, base_fact, base_marks, base_deletable;
    const char* base_note;
    uint32_t
        differ; // #407: 1 when the OS 1.2.1 content the first start found differs from official, 0 not (~0u: not known)
#endif
};
// Holding + or - moves through lists.
#if defined(XYF_SETTING_OPTIONS)
// A row's flags (pack_flags): on (saved on for the current base), ours (#290: a pack XY Forever imported, or a .tfw in
// the inbox: it can be turned on or off and deleted; else #425 installed without our records: always on),
// unavailable (not made for the current base: it cannot be turned on), changes (the next boot changes it: the row is
// marked), marked (#413: marked for deletion: the next boot deletes it; listed until then, "delete" for its on/off).
enum PackFlag : uint8_t { pf_on = 1, pf_ours = 2, pf_unavailable = 4, pf_changes = 8, pf_marked = 16 };
// pack_op: knob 2 on a pack (its on/off), SHIFT + m3 (every pack on, or off when all are on), m4 (#413: the delete mark
// set, or taken away again: keep).
enum PackOp : uint32_t { pack_op_none = 0, pack_op_toggle, pack_op_all, pack_op_delete, pack_op_keep };
static const uint32_t pack_facts_count = 4, max_packs = 24; // size, runs on, version, by; xyf_pack_plan.hpp's
// #187: holding m4 uninstalls (the guide's hold band; Changes' undo is a press since #413): hold_ms in all, its fill in
// hold_steps.
static const uint32_t hold_ms = 1200, hold_steps = 12;
// #187: a base's facts (boots next, version, status, #407 content) and the most bases listed (a page of rows).
static const uint32_t base_facts = 4, max_bases = 8;
inline bool pack_deletable(const State& s) {
    return s.pack_ready && s.pack_selected < s.pack_count && s.pack_flags && (s.pack_flags[s.pack_selected] & pf_ours);
}
// A pass while m4 is held (hold): the band's fill (hold_fill of hold_steps, from the pass after the press), at hold_ms
// (the band gone) the uninstall (#318: uninstall). redraw when the fill changed. A rescan keeps the hold.
// hold_due: when the fill next changes (ms; the simulator's clock steps to it), 0 with no hold.
Action hold_step(State& state, uint32_t now_ms);
uint32_t hold_due(const State& state);
#endif
// #413: a line that is only for information goes passing_ms after it is first drawn; a confirmation of what the user
// just did is never shown (they see it), a failure or a line to act on stays until the next key press. pass_line:
// line (the caller's home line) passes (0: none does). passing_step, each pass: the passing line's time from the pass
// that draws it; the line once it has gone (the caller's line goes back to blank and is drawn once), else 0.
// passing_due: when it goes (ms; the simulator's clock steps to it), 0 with none.
static const uint32_t passing_ms = 5000;
void pass_line(State& state, const char* line);
const char* passing_step(State& state, uint32_t now_ms);
uint32_t passing_due(const State& state);
// #418: a boot's action (m4 on home) that waits for a save to be written (the caller's, each pass): it goes on only
// while home shows. #411: home left, it is dropped (0), so nothing boots from another page.
inline uint32_t waiting_boot(const State& state, uint32_t action) { return state.screen == Screen::main ? action : 0u; }
// 193: the row needs the library (shown dimmed, PLAY refused while storage is not ready). Settings never does
// (its About row; a setting that needs A says so).
bool needs_storage(const State& state, uint32_t item);
// Start screen: the main menu, or the "no firmware" home when no catalog
// entry is usable and there is nothing built in to continue to.
void start(State& state, const catalog::Catalog* catalog, bool has_builtin);
// A rescan (the library read again: a USB job's end, a pack save's own write): start() afresh (with the built-in copy),
// keeping home's row, the storage view, the settings' rows and values and the packs as read (the next pass sets them
// again: no frame in between shows them gone). The Settings pages and Content (or a pack's page) stay on screen with
// their selection and line; Content is read again (pack_reload) while its rows stay, with a held m4 and a flip or
// delete not saved yet (pack_op).
void rescan(State& state, const catalog::Catalog* catalog);
// One key event (pressed = 1 on press, 0 on release). Returns the action.
Action key(State& state, uint32_t key, bool pressed);
// Label of a main-menu row ("mods"; the offline modes' first row: boot_label).
const char* main_label(const State& state, uint32_t item);
// What the next boot starts ("OP-XY 1.2.1", "Open-XY - 2 mods - 1.2.1"; while storage starts, that), as the first
// row said before #187 (the simulator's log and the menu log still say it).
const char* boot_label(const State& state);
#if defined(XYF_SETTING_OPTIONS)
// #187: home's rows now, MainItem values in order (changes only while there are some; no firmware: firmware and
// settings), and the index of the selected one among them (a row that went: the next one).
uint32_t home_rows(const State& state, uint32_t* rows);
uint32_t home_index(const State& state, const uint32_t* rows, uint32_t count);
// The Settings page's sections now, settings::Section values in order (#393: mods off, no mods section), how many.
uint32_t settings_sections(const State& state, uint32_t* sections);
// The Firmware page's rows: the catalog's firmwares that boot alone (the bases; #407: not only official ones), their
// catalog indices into rows (at most max_bases), how many.
uint32_t bases(const State& state, uint32_t* rows);
#endif
// The main menu's line: a refused key's (State::note), else why the saved setup cannot boot (continue_note, the disk
// refusal; the offline modes: while the first row is selected), else 0.
const char* main_note(const State& state);
#if defined(XYF_SETTING_OPTIONS)
// #187: the Settings pages (Settings, a section's, a setting's; #318: Uninstall's).
inline bool in_settings(Screen screen) {
    return screen == Screen::settings || screen == Screen::section || screen == Screen::setting ||
           screen == Screen::uninstall;
}
// The setting (or About's fact) selected on the Settings pages.
inline uint32_t settings_row(const State& s) {
    return settings::section_row(s.settings_section, s.settings_rows[s.settings_section]);
}
// A setting's value now (Mod memory: from memory; ~0: not known yet).
uint32_t setting_value(const State& state, uint32_t row);
// About's facts are on screen (the image hash settles while the menu runs: draw again when it does).
inline bool about_shown(const State& s) {
    return (s.screen == Screen::settings || s.screen == Screen::section) &&
           s.settings_section == settings::section_about;
}
#else
inline bool about_shown(const State& s) { return s.screen == Screen::info; }
#endif
}}
#endif
