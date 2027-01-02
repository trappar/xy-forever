#ifndef XYF_MENU_HPP
#define XYF_MENU_HPP
#include <stdint.h>
#include "boot/catalog.hpp"
#include "boot/changes.hpp"
#include "content/open_xy_mods.hpp"
#include "records/settings.hpp"
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
#include "../../native/ble_update.hpp"
#endif
// XY Forever menu logic (processor b): a pure state machine. Keys in, an
// action out, and a model the UI pages draw. No stock calls, no I/O.
namespace xyf { namespace menu {
// Key enum indices from the stock bootloader table (KLeft/KRight are the physical "-" / "+" keys). The turns come as
// turn_key().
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
constexpr uint32_t turn_key(uint32_t knob, bool forward) {
    return (forward ? uint32_t(key_plus) : uint32_t(key_minus)) | key_turn | ((knob - 1u) & 3u) << knob_shift;
}
inline uint32_t turn_knob(uint32_t k) { return ((k & knob_bits) >> knob_shift) + 1u; }   // 1..4
// what the host's diag.key injects for a knob turn (test only; the PSoC never sends these): key 56 + 2 (n - 1)
// turns knob n back one row, the next key forward.
static const uint32_t key_turn_first = 56, key_turn_last = 63;
// The pages: Home, then the ones its rows and m1 open. content: the sound packs. changes: Review, what the next boot
// changes. firmware: the bases. mods: Open-XY's mods, by filter. device: the Bluetooth
// chip and what is no setting; about and uninstall open from it. The simulator's log gives the numbers (its tests read them).
enum class Screen : uint32_t {
    main = 0,
    settings = 3,
    content = 5,
    changes = 7,
    about,
    firmware,
    uninstall,
    mods,
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    bluetooth, // installs one version: one page from the hold to the end
    versions,  // the Bluetooth versions: from Device
#endif
    device = 14
};
enum class Action : uint32_t {
    none,
    redraw,          // state changed: draw again
    continue_boot,   // boot the default
    set_setting, // a setting's new value is in setting_value, its bit in settings_picked (the picks below)
    undo, // m2 on Home while a content change's source is missing (State::undo_offer): undo it
    apply, // the saved setup is not applied (pending): converge to it, then boot
    undo_change, // m2 on a Review row (entry): the caller puts that input back as applied, or
                 // says why not (changes_note)
    undo_all,    // m3 on Review: every one
    uninstall, // m2 held to the end on the Uninstall page: the caller starts the uninstall job (its line in
               // settings_note)
    pick_startup, // Firmware's m3 or knob 2 on Home's firmware row: the new startup base is in
                  // picked and firmware (the picks below)
    mark_base, // m2 on a Firmware row: mark or unmark deletion. base_note explains a refusal.
    apply_stay, // SHIFT + m4 while m4 would change something first (applies): apply's plan, then the menu
    boot_once, // m4 on a firmware that isn't the startup one (State::once): apply's plan, then that firmware, one time
    boot_applied, // the caller's own: a boot once whose plan is done
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    bluetooth_check, // the install page opened, or m2 on it after a stop: look at the file and the chip
    bluetooth_confirm, // its hold, to the end
#endif
    tutorial // Device's row: the caller starts it (tutorial.hpp)
};
// An action that applies what waits, or boots.
inline bool boots(Action a) {
    return a == Action::continue_boot || a == Action::apply || a == Action::apply_stay || a == Action::boot_once ||
           a == Action::boot_applied;
}
// Home's rows, in order. m1 opens Review while the next boot changes something. On every page m1 goes back, m2 deletes
// or undoes, m3 switches, m4 boots (Firmware: the selected one, once; Mods: resumes paused mods); SHIFT + m4 applies the
// changes and stays.
enum MainItem : uint32_t {
    item_firmware = 0,
    item_content = 1,
    item_mods = 2,
    item_settings = 3,
    item_device = 4,
    main_items = 5
};
// what B knows about A's storage, set by the caller every pass (product: xyf_boot::storage_view).
// unknown: not set yet (start());
// waiting: A mounts (Home's values stay blank); checking: that takes longer than storage_long_ms (yaffs's full scan, no
// checkpoint) / repairing: Home is dimmed and the status box says why; unavailable: the library cannot be read this boot (nothing can boot). ready: the library is
// known.
enum StorageView : uint32_t {
    storage_unknown = 0,
    storage_ready,
    storage_waiting,
    storage_checking,
    storage_repairing,
    storage_unavailable,
    storage_retrying // it did not open: asked again
};
// A mount answers within 0.7 s, or scans for 4.5 s and more: between the two, so what Home says stays to be read.
static const uint32_t storage_long_ms = 1500;
// The views that end by themselves.
inline bool storage_waits(uint32_t view) {
    return view == storage_checking || view == storage_repairing || view == storage_retrying;
}
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The Bluetooth chip's pages (docs/architecture/bluetooth-sender.md, "The page"): the versions, opened from Device, the
// install page, and Uninstall's step before it while the chip has another version than the stock OP-XY's.
// The caller's, every pass: what the chip has (none: no application), the version whose install did not finish (none: no
// such), whether the chip answered, which versions have a file, by App; whether Uninstall waits for the chip's answer;
// either: nothing says which version did not finish, so each can be installed.
struct BluetoothKnown {
    xyf_core::ble::App now, unfinished;
    bool answered, have[3], asks, either;
};
struct Bluetooth : BluetoothKnown {
    using App = xyf_core::ble::App;
    // ready: a hold may start the install (with powered). stopped: title and line say why, m2 looks again.
    enum Phase : uint8_t { looks, ready, runs, done, stopped };
    // The keys'. target: the install page's. uninstalls: opened from Uninstall, where back goes.
    App target;
    uint32_t selected; // the versions' row
    bool uninstalls;
    // offers: the page opened by itself and asks (bluetooth_offer), until its hold is complete. leads: back leads to origin
    // instead, from that opening on. starts: the start that waits for the answer. brought: the newest version that came with a
    // firmware since the last question, none: nothing to ask; by: that firmware ("OP-XY 1.2.6").
    enum Start : uint8_t { no_start, start_default, start_once };
    bool offers, leads;
    Start starts;
    Screen origin;
    App brought;
    char by[40];
    // The caller's, of the install page. low: the power is known and not enough. cable: on USB power.
    Phase phase;
    bool powered, low, cable;
    uint16_t bar; // how far it runs, of ui::hold_full
    const char *title, *line;
};
#endif
// Keys 6..9 (key_track1..) are m1-m4, the buttons under the screen. (Keys 10..13 are the knob pushes.)
struct State {
    Screen screen;
    uint32_t main_selected;
    bool shift_held;
    const catalog::Catalog* catalog; // may be null (library not loaded)
    uint32_t entry; // the catalog entry for mark_base, the list's row for undo_change
    char mark_id[sizeof(catalog::Item::id)]; // mark_base's firmware, and whether m2 took its mark away: what was asked,
    bool mark_was; // should the library be read again before the caller runs it (still_marks)
    // The picks: a click shows its value at once and the next click counts from it, also when several come before the
    // caller looks (inside a wait on storage, where the caller must not change what the waiting code uses). The caller
    // takes the last ones, between waits and before any action, and clears them; until then it leaves firmware and
    // those setting_value as they are. picked: the startup base's id ("": none); settings_picked: a bit per
    // settings.hpp Row whose setting_value is new. A rescan keeps both.
    char picked[sizeof(catalog::Item::id)];
    uint32_t settings_picked;
    // Set by the caller (mods_io) every pass. pending: the plan of the saved inputs is not empty (or a
    // toggle flipped is not written yet, or the changes list has a row): m4 converges, then boots.
    // continue_label: what starts (0: the default's name). continue_note: why the saved inputs cannot be
    // applied, 0: none.
    // refusal_disk, why the packs to unpack do not fit (every boot that applies changes is refused): m4 then says it
    // (note) and nothing starts.
    bool pending;
    bool workspace_due; // set by the caller while SHIFT is held on home: m4 would swap the workspace first
    // unchosen: a setup is saved, a firmware could start and none is chosen: boot_label is
    // continue_label, and m4 never boots.
    bool unchosen;
    const char* continue_label;
    const char* continue_note;
    const char* refusal_disk;
    // the changes list (the caller's, every pass): Home's count is its total; change_was, the firmware the last boot
    // started (0: not known). Review's row and its line (an undo's).
    const changes::List* changes;
    bool unlisted; // a change was made that changes does not list yet (set here or by the caller, who clears it)
    const catalog::Item* change_was;
    uint32_t changes_selected;
    const char* changes_note;
    // Set by the caller every pass: undo_offer, the status line offers to undo a content change whose source is
    // missing (usb_menu content_line): m2 on Home does that. line_runs: the status line is a running job's.
    bool undo_offer, line_runs;
    // Settings' line, its row (settings.hpp Row) and the values, set by the caller every pass (usb_menu settings_view),
    // and by a pick.
    const char* settings_note;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    Bluetooth bluetooth;
#endif
    uint32_t settings_selected, device_selected; // (Device's: from row_bluetooth)
    uint8_t setting_value[settings::rows];
    // the sound packs (Screen::content).
    // The caller (usb_menu_pack_list.cpp) sets every pass: pack_names (what each row shows),
    // pack_flags (PackFlag below), pack_kib (each one's size, 0 not known), pack_count (rows), pack_ready (read),
    // pack_note (why they cannot be read), disk_text (the top bar's: the disk free after the next boot; disk_short: what
    // is missing for the packs to unpack). The keys set pack_selected,
    // pack_reload (the page opened: read it again), pack_op (what to save: PackOp; the caller does it and clears it, its
    // line in pack_result) and the hold (hold: m2 held on the Uninstall page, hold_step times it).
    const char* const* pack_names;
    const uint8_t* pack_flags;
    const uint32_t* pack_kib;
    const char* pack_note;
    bool pack_more; // more than max_packs: the rest are not listed
    const char* pack_result;
    const char* disk_text;
    uint32_t pack_count, pack_selected, pack_op;
    uint32_t hold_since, hold_for; // when it began, its ms so far (the bar's fill)
    bool pack_ready, pack_reload, disk_short, hold, hold_timed;
    bool pack_failed; // the packs could not be read: how many there are is not known
    bool packs_wait; // storage is there, the packs still being read: home goes on saying that storage is checked
    // the Mods page (Screen::mods: the filters, the mods one lists, the selected one's facts).
    // The caller (usb_menu_open_xy.cpp) sets every pass: mods (0 until they are read), mods_note (a save's line). The
    // keys turn a mod in the table itself, so no click is
    // lost while storage works, and set mods_edited (the caller saves the change and clears it) and mods_line (why a
    // mod can't be turned on). mods_selected: of the rows the filter lists (open_xy::show); mods_rows: each filter's, while
    // the page is open.
    open_xy::Table* mods;
    const char* mods_note;
    const char* mods_line;
    char mods_text[open_xy::problem_bytes];
    uint32_t mods_selected;
    uint16_t mods_rows[open_xy::filters];
    bool mods_edited,
        mods_resume; // mods_resume: m4 on paused mods (the caller deletes what pauses them, and clears it)
    // the caller's too: the description of the mod in row mods_about_row - 1 of the table (0: none read)
    const char* mods_about;
    const char* mods_guide;
    bool guide_open, guide_pending; // a press before the selected file's delayed read
    uint32_t mods_about_row;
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
    // StorageView (the caller's, after start() and every pass) and the line a refused key left (0: none).
    uint32_t storage;
    const char* note;
    // home or Mods line that passes (pass_line: something the user may like to know, not a failure), its time
    // (passing_step), kept across a rescan; pressed: a key was pressed since the caller last looked (key(): a failure's
    // or a refusal's line stays until then).
    const char* passing;
    uint32_t passing_since;
    bool passing_timed, pressed;
    // home's values, set by the caller (mods_io menu_state) every pass: the base the next boot
    // starts (firmware, 0: the catalog's default; shown as name and version) and a bit per MainItem the next boot
    // changes (the changes list's rows: its value is amber). The packs' count comes from pack_flags.
    const catalog::Item* firmware;
    uint32_t home_marks;
    // the Firmware page (Screen::firmware: the bases, a filled ring at the startup one). The keys set base_selected (of
    // bases()).
    // base_marks, base_deletable (the caller's, every pass): a bit per catalog entry marked for deletion (the next boot
    // deletes it), and one per entry m2 can mark; base_note: the page's line (why m2 or m3 did nothing).
    // base_id: the selected one's, so that the selection stays on it when the library changes (rescan).
    uint32_t base_selected, base_marks, base_deletable;
    char base_id[sizeof(catalog::Item::id)];
    const char* base_note;
    char once[sizeof(catalog::Item::id)]; // boot_once's firmware
};
// Holding + or - moves through lists.
// A row's flags (pack_flags): on (saved on for the current base; a pack installed without our records too, until
// it is turned off: every pack can be turned on or off and deleted), unavailable (its record is damaged, so XY Forever
// doesn't know what it is: it can't be turned on), changes (the next boot changes it: the row is
// amber), marked (marked for deletion: the next boot deletes it; listed until then, struck out).
enum PackFlag : uint8_t { pf_on = 1, pf_unavailable = 4, pf_changes = 8, pf_marked = 16 };
// pack_op: m3 on a pack (its on/off), SHIFT + m3 (every pack on, or off when all are on), m2 (the delete mark
// set, or taken away again: keep).
enum PackOp : uint32_t { pack_op_none = 0, pack_op_toggle, pack_op_all, pack_op_delete, pack_op_keep };
static const uint32_t max_packs = 256; // pack_plan.hpp's
static const char pack_unusable[] = "Can't read this pack: delete it, then add it again."; // pf_unavailable
// holding m2 uninstalls: hold_ms in all.
static const uint32_t hold_ms = 1200;
// the most bases listed: the whole library (the page scrolls).
static const uint32_t max_bases = catalog::max_entries;
// What a change makes of it, as Review shows it.
inline const char* change_value(const State& s, const changes::Row& c) {
    return c.kind == changes::k_mod && c.on && s.mods && s.mods->held ? "on, paused" : changes::value(c);
}
inline bool on_mods(Screen screen) { return screen == Screen::mods; }
// The selected mod (0: none, or not read yet).
inline open_xy::Row* selected_mod(const State& s) {
    return s.mods && s.mods_selected < s.mods->shown ? &s.mods->rows[s.mods->list[s.mods_selected]] : 0;
}
// Its description, once read: never another mod's (0: none).
inline const char* selected_about(const State& s) {
    const bool own = selected_mod(s) && s.mods_about_row == s.mods->list[s.mods_selected] + 1u;
    return own ? s.mods_about : 0;
}
// Only after the selected row's text has arrived.
inline const char* selected_guide(const State& s) {
    return selected_about(s) && s.mods_guide && *s.mods_guide ? s.mods_guide : 0;
}
// Finish a knob 3 press when the selected mod's text arrives. Returns true for a redraw.
bool guide_step(State& s);
// What SHIFT + m3 does on the Mods page to the mods listed: on, those whose file is not bad; off, once all of them are.
enum class AllMods : uint32_t { none, on, off };
AllMods all_mods(const State& s);
// The filter chosen: what it lists now, its own row selected.
void show_mods(State& s, uint32_t filter);
// The next boot deletes that catalog entry.
bool base_marked(const State& state, uint32_t entry);
// The startup firmware as saved (0: none chosen).
inline const catalog::Item* saved_startup(const State& s) {
    if (s.firmware || s.unchosen) return s.firmware;
    return s.catalog && s.catalog->default_index < s.catalog->count ? &s.catalog->items[s.catalog->default_index] : 0;
}
// The firmware the next boot starts, as home's firmware row names it; 0: none chosen, or the next boot deletes it.
const catalog::Item* next_startup(const State& state);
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
// A pass while m2 is held (hold): its time from the pass after the press (hold_for), at hold_ms (the bar gone) the
// uninstall (uninstall; a measuring build: nothing). A rescan keeps the hold. hold_time: the time alone, for a picture.
// hold_due: when it ends (ms; the simulator's clock steps to it), 0 with no hold.
void hold_time(State& state, uint32_t now_ms);
Action hold_step(State& state, uint32_t now_ms);
uint32_t hold_due(const State& state);
// a line that is only for information goes passing_ms after it is first drawn; a confirmation of what the user
// just did is never shown (they see it), a failure or a line to act on stays until the next key press. pass_line:
// line (home or mods_line) passes (0: none does). passing_step, each pass: the passing line's time from the pass
// that draws it; the line once it has gone (mods_line clears here, the caller clears its own line and redraws), else 0.
// passing_due: when it goes (ms; the simulator's clock steps to it), 0 with none.
static const uint32_t passing_ms = 5000;
void pass_line(State& state, const char* line);
const char* passing_step(State& state, uint32_t now_ms);
uint32_t passing_due(const State& state);
// a boot's action (m4) that waits for a save to be written (the caller's, each pass; the caller shows Home meanwhile): it
// goes on only while home shows. Home left, it is dropped (0).
inline uint32_t waiting_boot(const State& state, uint32_t action) { return state.screen == Screen::main ? action : 0u; }
// Storage is not there yet, or not at all: Home is dimmed and its keys do nothing.
inline bool storage_down(const State& s) { return s.storage != storage_unknown && s.storage != storage_ready; }
// Start screen: the main menu, everything else cleared.
void start(State& state, const catalog::Catalog* catalog);
// A rescan (the library read again: a USB job's end, a pack save's own write): the new catalog; the refused key's line
// goes, and the sound packs are read again on their page (pack_reload) while its rows stay; Firmware's selection stays on
// its firmware (gone: the row now there). Everything else stays as it is,
// the page shown and the keys held among it; the caller sets what follows from the catalog (mods_io menu_state).
void rescan(State& state, const catalog::Catalog* catalog);
// mark_base asked before a rescan: entry is that firmware's again. False: it is gone, or its mark is not as it was.
bool still_marks(State& state);
// SHIFT + m4 does something (its label "apply"): m4 would change something before the boot, and the status
// line offers no undo. (picked, mods_edited: a firmware picked, a mod turned, not taken yet.)
inline bool applies(const State& s) {
    return !s.undo_offer && (s.pending || s.workspace_due || s.picked[0] || s.mods_edited || s.pack_op);
}
// m1 on Home opens Review: the next boot changes something, listed already or not.
inline bool reviews(const State& s) {
    return s.unlisted || s.picked[0] || s.mods_edited || s.pack_op || (s.changes && changes::total(*s.changes));
}
// One key event (pressed = 1 on press, 0 on release). Returns the action.
Action key(State& state, uint32_t key, bool pressed);
// Label of a home row ("sound packs").
const char* main_label(const State& state, uint32_t item);
// What the next boot starts ("OP-XY 1.2.1"; while storage starts, that), as the first
// row said before the redesign (the simulator's log still says it).
const char* boot_label(const State& state);
// home's rows now, MainItem values in order (mods only while what starts next can load them), and the index of the
// selected one among them (a row that went: the one before it).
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
const char* firmware_name(char* out, uint32_t bytes, const char* name, const char* version, uint32_t kind);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The versions page's rows, the newest first.
inline Bluetooth::App bluetooth_version(uint32_t row) { return row ? Bluetooth::App::v101 : Bluetooth::App::v102; }
// An install of it can start: another version than the chip's, with a file (an unfinished one has its own).
bool bluetooth_installs(const State& state, Bluetooth::App app);
// Uninstall needs this version on the chip first (none: no).
Bluetooth::App bluetooth_first(const State& state);
// The install page for app opens.
Action bluetooth_open(State& state, Bluetooth::App app);
// The same as a question, over the page shown or before a start; and back from the page, its m1 (also the caller's, when
// the look finds nothing to offer: said false).
Action bluetooth_offer(State& state, Bluetooth::App app, Bluetooth::Start starts);
Action bluetooth_back(State& state, bool said);
inline bool bluetooth_runs(const State& s) {
    return s.screen == Screen::bluetooth && s.bluetooth.phase == Bluetooth::runs;
}
#endif
// Why the next boot can't happen: nothing to boot, none chosen, the disk refusal, the saved setup's; 0: it can. Every page
// says it, and m4 there.
// (SHIFT + m4 applies the changes without a startup firmware too: only the disk refuses it.)
const char* cannot_boot(const State& state);
// The selected page's answer to a press (0: none), and what a line is (its text decides): it only informs (nothing is
// wrong), or something still runs and it ends by itself.
const char* page_note(const State& state);
bool informs(const char* line);
bool waits(const char* line);
// The firmware m4 on this page boots once: the selected one when it isn't the startup firmware; ~0: m4 boots as everywhere.
uint32_t once_entry(const State& state);
// It can't start: marked for deletion, broken, or the disk is short.
bool once_blocked(const State& state, uint32_t entry);
// m4 on this page resumes the mods.
inline bool resumes(const State& s) { return on_mods(s.screen) && s.mods && s.mods->held && s.mods->files; }
extern const char note_hold[], note_import[], note_marked[], note_kept[], note_stays[], note_marked_first[],
    note_applies[], note_packs_unread[];
// The rows of Settings or, with the same look and keys, of Device: n of settings.hpp's Row from first, and the selected
// one, counted from there.
struct Part {
    uint32_t first, n;
};
inline Part part(const State& s) {
    if (s.screen != Screen::device) return {0, settings::rows};
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    return {settings::row_bluetooth, settings::page_rows - settings::row_bluetooth};
#else
    return {settings::row_tutorial, settings::page_rows - settings::row_tutorial}; // (no Bluetooth pages in this build)
#endif
}
// A setting's value now (~0: not known yet).
uint32_t setting_value(const State& state, uint32_t row);
// About is on screen (the image hash settles while the menu runs: draw again when it does).
inline bool about_shown(const State& s) { return s.screen == Screen::about; }
}}
#endif
