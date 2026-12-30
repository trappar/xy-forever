#ifndef XYF_MENU_HPP
#define XYF_MENU_HPP
#include <stdint.h>
#include "boot/catalog.hpp"
#include "content/open_xy_mods.hpp"
#include "records/settings.hpp"
// XY Forever menu logic (processor b): a pure state machine. Keys in, an
// action out, and a model the UI pages draw. No stock calls, no I/O.
namespace xyf { namespace menu {
// Key enum indices from the stock bootloader table (KLeft/KRight are the
// physical "-" / "+" keys). Stop = back on every screen. A push of any of the four knobs
// (KEncClick1..4 = key_knob1..+3) is PLAY on the pages not redesigned yet; the redesigned home takes knob
// 1's push as "go in". The turns come as turn_key().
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
// Or'd into - / + for a knob turn's row (key_ui turn_knobs), with the knob
// (knob n turns column n) in knob_bits: turn_key(n, forward). A page that knows no knobs reads it as - / +.
static const uint32_t key_turn = 0x100u, knob_shift = 10u, knob_bits = 3u << knob_shift;
inline uint32_t turn_key(uint32_t knob, bool forward) {
    return (forward ? uint32_t(key_plus) : uint32_t(key_minus)) | key_turn | ((knob - 1u) & 3u) << knob_shift;
}
inline uint32_t turn_knob(uint32_t k) { return ((k & knob_bits) >> knob_shift) + 1u; }   // 1..4
// what the host's diag.key injects for a knob turn (test only; the PSoC never sends these): key 56 + 2 (n - 1)
// turns knob n back one row, the next key forward.
static const uint32_t key_turn_first = 56, key_turn_last = 63;
// Settings is section . setting . value (Screen::settings), with a section's own page (Screen::section) and a
// setting's own page (Screen::setting); settings.hpp. Every build has them.
// content: the Content page (the content packs); pack: a pack's own page. changes: what the
// next boot changes (changes.hpp), a row each. firmware: the bases (base switching). uninstall: About's Uninstall
// row's own page (a Settings page). mods: Open-XY's mods; mod_kind: one kind's own page; mod: a mod's own page. The simulator's log gives the numbers
// (its tests read them).
enum class Screen : uint32_t {
    main = 0,
    settings = 3,
    setting,
    content,
    pack,
    changes,
    section,
    firmware,
    uninstall,
    mods,
    mod,
    mod_kind
};
enum class Action : uint32_t {
    none,
    redraw,          // state changed: draw again
    continue_boot,   // boot the default
    set_setting, // a setting's new value is in setting_value, its bit in settings_picked (the picks below)
    undo, // the first row while a content change's source is missing (State::undo_offer): undo it
    apply, // the first row while the saved setup is not applied (pending): converge to it, then boot
    undo_change, // m4 pressed on a Changes row (entry): the caller puts that input back as applied, or
                 // says why not (changes_note)
    uninstall, // m4 held to the end on the Uninstall page: the caller starts the uninstall job (its line in
               // settings_note)
    pick_startup, // knob 1's push or knob 2 on a Firmware row, or knob 2 on home's: the new startup base is in
                  // picked and firmware (the picks below)
    mark_base, // m4 on a Firmware row: mark or unmark deletion. base_note explains a refusal.
    apply_stay // SHIFT + m4 on home while m4 would change something first (applies): apply's plan, then the menu
};
// Main menu rows, in order. No MTP mode row (MTP is always on with the composite USB device). No Info
// row (Settings' About). No Uninstall row on home (it is About's last row, and the web app's).
// (the redesign): home is firmware, content, mods, changes (only while the next boot changes something) and settings,
// each with its value; m4 boots, SHIFT + m4 applies the changes and stays.
enum MainItem : uint32_t {
    item_firmware = 0,
    item_content = 1,
    item_mods = 2,
    item_changes = 3,
    item_settings = 4,
    main_items = 5
};
// what B knows about A's storage, set by the caller every pass (product: xyf_boot::storage_view).
// unknown: not set yet (start());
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
    storage_unavailable,
    storage_retrying // it did not open: asked again
};
// The views that end by themselves: home's header says each, with a dot that blinks.
inline bool storage_waits(uint32_t view) {
    return view == storage_starting || view == storage_checking || view == storage_repairing ||
           view == storage_retrying;
}
// Keys 6..9 (key_track1..) are m1-m4, the buttons under the screen: m1 back, m4 boot. (Keys 10..13 are the knob pushes.)
struct State {
    Screen screen;
    uint32_t main_selected;
    bool shift_held;
    const catalog::Catalog* catalog; // may be null (library not loaded)
    uint32_t entry; // the catalog entry for mark_base, the list's row for undo_change
    // The picks: a click shows its value at once and the next click counts from it, also when several come before the
    // caller looks (inside a wait on storage, where the caller must not change what the waiting code uses). The caller
    // takes the last ones, between waits and before any action, and clears them; until then it leaves firmware and
    // those setting_value as they are. picked: the startup base's id ("": none); settings_picked: a bit per
    // settings.hpp Row whose setting_value is new. A rescan keeps both.
    char picked[sizeof(catalog::Item::id)];
    uint32_t settings_picked;
    // Set by the caller (mods_io) every pass. pending: the plan of the saved inputs is not empty (or a
    // toggle flipped is not written yet, or the changes list has a row): PLAY on the first row converges, then boots.
    // continue_label: the first row's text (0: the default's name). continue_note: why the saved inputs cannot be
    // applied (the first row's status line while it is selected), 0: none.
    // refusal_disk, why the packs to unpack do not fit (every boot that applies changes is refused): the
    // row's PLAY then says it (note) and nothing starts.
    bool pending;
    bool workspace_due; // set by the caller while SHIFT is held on home: m4 would swap the workspace first
    // unchosen: a setup is saved, a firmware could start and none is chosen: home's row and boot_label are
    // continue_label, and m4 never boots.
    bool unchosen;
    const char* continue_label;
    const char* continue_note;
    const char* refusal_disk;
    // the changes list (the caller's, every pass): changes_count rows in all (home's Changes row),
    // changes_shown of them listed (change_titles, change_values; change_keeps: what stays when the row is undone,
    // after its title (" stays off."), 0: not undone here); the Changes screen's row and its line (an undo's).
    uint32_t changes_count, changes_shown, changes_selected;
    const char* const* change_titles;
    const char* const* change_values;
    const char* const* change_keeps;
    const char* changes_note;
    // Set by the caller every pass: undo_offer, the status line offers to undo a content change whose source is
    // missing (usb_menu content_line): PLAY on the first row does that.
    bool undo_offer;
    // The Settings pages' line.
    const char* settings_note;
    // the selected section (knob 1 on Settings), each section's selected row, and the page a setting's own page
    // goes back to. setting_value: the settings.json settings' values (settings.hpp Row),
    // set by the caller every pass (usb_menu settings_view), and by a pick.
    uint32_t settings_section;
    uint8_t settings_rows[settings::sections], setting_value[settings::rows];
    Screen setting_back;
    // the Content page (Screen::content: pack . on/off) and a pack's own page (Screen::pack: its facts).
    // The caller (usb_menu_pack_list.cpp) sets every pass: pack_names (what each row shows),
    // pack_flags (PackFlag below), pack_count (rows), pack_ready (read), pack_note (why they cannot be read), disk_text
    // (the header's budget: the disk free after the next boot; disk_short: the packs to unpack do not fit), pack_facts
    // (the selected pack's size, version, by). The keys set pack_selected, pack_fact (the pack's page's row),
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
    bool pack_failed; // the packs could not be read: how many there are is not known
    bool packs_wait; // storage is there, the packs still being read: home goes on saying "checking storage"
    // the Mods page (Screen::mods: Open-XY's mods, kind . name . on/off . what is wrong), a kind's own page
    // (Screen::mod_kind, without the first column) and a mod's own page (Screen::mod: its facts; m1 goes to mods_back).
    // The caller (usb_menu_open_xy.cpp) sets every pass: mods (0 until they are read), mods_cells (room to draw the
    // rows: too many for the stack), mods_note (a save's line). The keys turn a mod in the table itself, so no click is
    // lost while storage works, and set mods_edited (the caller saves the change and clears it) and mods_line (why a
    // mod can't be turned on). mods_selected: of the rows the filter lists (open_xy::show); mods_rows: each filter's, while
    // the pages are open.
    open_xy::Table* mods;
    void* mods_cells;
    const char* mods_note;
    const char* mods_line;
    char mods_text[open_xy::problem_bytes];
    uint32_t mods_selected, mod_fact;
    uint16_t mods_rows[open_xy::filters];
    Screen mods_back;
    bool mods_edited;
    // what the Uninstall page restores, as the look at its files found it (names and sizes; the whole check runs once
    // the owner has confirmed), or as an uninstall that found damaged files offers it instead (the caller's, every pass:
    // usb_menu uninstall_check): 0 not known (the library's entries say), 1 checking, 2 OS 1.2.1, 3 the previous
    // entry, 4 none, 5 the upgrade entry, 6 OS 1.2.1 with incomplete factory content, 7 failed check,
    // 8 the OS is verified but the factory set needed for a switch is gone.
    uint32_t uninstall_os;
    const char *uninstall_why, *uninstall_next; // 7: why it failed, and what to do next (0: not said)
    bool can_uninstall() const {
        return uninstall_os == 2 || uninstall_os == 3 || uninstall_os == 5 || uninstall_os == 6;
    }
    // StorageView (the caller's, after start() and every pass) and the line a refused row left (0: none).
    uint32_t storage;
    const char* note;
    // home's line that passes (pass_line: something the user may like to know, not a failure), its time
    // (passing_step), kept across a rescan; pressed: a key was pressed since the caller last looked (key(): a failure's
    // or a refusal's line stays until then).
    const char* passing;
    uint32_t passing_since;
    bool passing_timed, pressed;
    // while storage starts, is checked or repaired, home's striped bar moves a step each time this does (the
    // caller's, every ~200 ms).
    uint32_t wait_phase;
    // home's values and dots, set by the caller (mods_io menu_state) every pass: the base the next boot
    // starts (firmware, 0: the catalog's default; shown as name and version) and a bit per MainItem the next boot
    // changes (the changes list's rows). Content's count comes from pack_flags.
    const catalog::Item* firmware;
    uint32_t home_marks;
    // the Firmware page (Screen::firmware: the bases, a check mark beside the startup one). The keys set base_selected (of
    // bases()).
    // base_marks, base_deletable (the caller's, every pass): a bit per catalog entry marked for deletion (the next boot
    // deletes it), and one per entry m4 can mark; base_note: the page's line (why m4 or knob 2 did nothing).
    uint32_t base_selected, base_marks, base_deletable;
    const char* base_note;
};
// Holding + or - moves through lists.
// A row's flags (pack_flags): on (saved on for the current base; a pack installed without our records too, until
// it is turned off: every pack can be turned on or off and deleted), unavailable (its record is damaged, so XY Forever doesn't know what it is: it can't be turned on), changes (the next boot changes it: the row is
// marked), marked (marked for deletion: the next boot deletes it; listed until then, "delete" for its on/off).
enum PackFlag : uint8_t { pf_on = 1, pf_unavailable = 4, pf_changes = 8, pf_marked = 16 };
// pack_op: knob 2 on a pack (its on/off), SHIFT + m3 (every pack on, or off when all are on), m4 (the delete mark
// set, or taken away again: keep).
enum PackOp : uint32_t { pack_op_none = 0, pack_op_toggle, pack_op_all, pack_op_delete, pack_op_keep };
static const uint32_t pack_facts_count = 3, max_packs = 24; // size, version, by; pack_plan.hpp's
static const char pack_unusable[] = "Can't read this pack: delete it, then add it again."; // pf_unavailable
// holding m4 uninstalls (the guide's hold band; Changes' undo is a press): hold_ms in all, its fill in
// hold_steps.
static const uint32_t hold_ms = 1200, hold_steps = 12;
// the most bases listed: the whole library (the page scrolls).
static const uint32_t max_bases = catalog::max_entries;
// the Mods page's columns of a cell for each mod (name, on/off, what is wrong; the kinds come before them); a mod's own
// page: on/off, kind, size, version.
static const uint32_t mods_columns = 3, mod_facts = 4;
inline bool on_mods(Screen screen) {
    return screen == Screen::mods || screen == Screen::mod_kind || screen == Screen::mod;
}
// The selected mod (0: none, or not read yet).
inline open_xy::Row* selected_mod(const State& s) {
    return s.mods && s.mods_selected < s.mods->shown ? &s.mods->rows[s.mods->list[s.mods_selected]] : 0;
}
// What SHIFT + m3 does on the Mods page to the mods listed: on, those whose file is not bad; off, once all of them are.
enum class AllMods : uint32_t { none, on, off };
AllMods all_mods(const State& s);
// The filter chosen: what it lists now, its own row selected.
void show_mods(State& s, uint32_t filter);
// A mod's page: on/off, kind, size, and its version when it has one.
inline uint32_t mod_rows(const State& s) {
    const open_xy::Row* r = selected_mod(s);
    return r && open_xy::has_version(*r) ? mod_facts : mod_facts - 1;
}
// The firmware the next boot starts (0: none chosen), as home's firmware row names it.
inline const catalog::Item* next_startup(const State& s) {
    if (s.firmware || s.unchosen) return s.firmware;
    return s.catalog && s.catalog->default_index < s.catalog->count ? &s.catalog->items[s.catalog->default_index] : 0;
}
// Whether firmware loads mods from files: an Open-XY whose record says so; one whose record doesn't say (added before it
// could, or by xyf dev) while there are mod files (mods: 0 not read yet).
inline bool loads_mods(const catalog::Item* firmware, const open_xy::Table* mods, bool any = false) { // any: a file
    if (!firmware || firmware->kind != store::kind_open_xy || (firmware->flags & catalog::flag_no_loader)) return false;
    return (firmware->flags & catalog::flag_loader) || any || (mods && mods->files);
}
// The next boot turns it on or off (settings.json).
inline bool mod_changes(const State& s, const open_xy::Row& r) {
    return loads_mods(next_startup(s), s.mods) && open_xy::edited(r);
}
// Why no mod can be turned (open_xy::fixed).
inline const char* mods_fixed_line(const open_xy::Table& t) {
    return t.settings == open_xy::s_newer ? "Open-XY's settings are from a newer version." :
                                            "Open-XY's settings can't be read.";
}
inline bool pack_deletable(const State& s) { return s.pack_ready && s.pack_selected < s.pack_count && s.pack_flags; }
// A pass while m4 is held (hold): the band's fill (hold_fill of hold_steps, from the pass after the press), at hold_ms
// (the band gone) the uninstall (uninstall). redraw when the fill changed. A rescan keeps the hold.
// hold_due: when the fill next changes (ms; the simulator's clock steps to it), 0 with no hold.
Action hold_step(State& state, uint32_t now_ms);
uint32_t hold_due(const State& state);
// a line that is only for information goes passing_ms after it is first drawn; a confirmation of what the user
// just did is never shown (they see it), a failure or a line to act on stays until the next key press. pass_line:
// line (the caller's home line) passes (0: none does). passing_step, each pass: the passing line's time from the pass
// that draws it; the line once it has gone (the caller's line goes back to blank and is drawn once), else 0.
// passing_due: when it goes (ms; the simulator's clock steps to it), 0 with none.
static const uint32_t passing_ms = 5000;
void pass_line(State& state, const char* line);
const char* passing_step(State& state, uint32_t now_ms);
uint32_t passing_due(const State& state);
// a boot's action (m4 on home) that waits for a save to be written (the caller's, each pass): it goes on only
// while home shows. Home left, it is dropped (0), so nothing boots from another page.
inline uint32_t waiting_boot(const State& state, uint32_t action) { return state.screen == Screen::main ? action : 0u; }
// the row needs the library (shown dimmed, PLAY refused while storage is not ready). Settings never does
// (its About row; a setting that needs A says so).
bool needs_storage(const State& state, uint32_t item);
// Start screen: the main menu, everything else cleared.
void start(State& state, const catalog::Catalog* catalog);
// A rescan (the library read again: a USB job's end, a pack save's own write): the new catalog; the refused key's line
// goes, and Content (or a pack's page) is read again (pack_reload) while its rows stay. Everything else stays as it is,
// the page shown and the keys held among it; the caller sets what follows from the catalog (mods_io menu_state).
void rescan(State& state, const catalog::Catalog* catalog);
// SHIFT + m4 on home does something (its label "apply"): m4 would change something before the boot, and the status
// line offers no undo. (picked, mods_edited: a firmware picked, a mod turned, not taken yet.)
inline bool applies(const State& s) {
    return !s.undo_offer && (s.pending || s.workspace_due || s.picked[0] || s.mods_edited);
}
// One key event (pressed = 1 on press, 0 on release). Returns the action.
Action key(State& state, uint32_t key, bool pressed);
// Label of a main-menu row ("content").
const char* main_label(const State& state, uint32_t item);
// What the next boot starts ("OP-XY 1.2.1"; while storage starts, that), as the first
// row said before the redesign (the simulator's log still says it).
const char* boot_label(const State& state);
// home's rows now, MainItem values in order (changes only while there are some), and the index of the selected one among them (a row that went: the next one).
uint32_t home_rows(const State& state, uint32_t* rows);
uint32_t home_index(const State& state, const uint32_t* rows, uint32_t count);
// The Firmware page's rows: the catalog's firmwares that boot alone (the bases; not only official ones), their
// catalog indices into rows (at most max_bases), how many.
uint32_t bases(const State& state, uint32_t* rows);
// A firmware as the menu names it: its name, then its version ("OP-XY 1.2.1"), cut to fit out (bytes); home's, About's,
// the Firmware page's, the starting screen's and why the menu opened. A firmware added from the host (kind custom) has
// no version: its "version" is the first 12 hex digits of its image's sha256 (the web app and xyf dev write it), so only
// its name shows.
const char* firmware_name(char* out, uint32_t bytes, const catalog::Item& firmware);
// The main menu's line: a refused key's (State::note), else why the saved setup cannot boot (continue_note, the disk
// refusal), else 0.
const char* main_note(const State& state);
// the Settings pages (Settings, a section's, a setting's; Uninstall's).
inline bool in_settings(Screen screen) {
    return screen == Screen::settings || screen == Screen::section || screen == Screen::setting ||
           screen == Screen::uninstall;
}
// The setting (or About's fact) selected on the Settings pages.
inline uint32_t settings_row(const State& s) {
    return settings::section_row(s.settings_section, s.settings_rows[s.settings_section]);
}
// A setting's value now (~0: not known yet).
uint32_t setting_value(const State& state, uint32_t row);
// About's facts are on screen (the image hash settles while the menu runs: draw again when it does).
inline bool about_shown(const State& s) {
    return (s.screen == Screen::settings || s.screen == Screen::section) &&
           s.settings_section == settings::section_about;
}
}}
#endif
