#include "ui/menu.hpp"
#include "records/settings.hpp"
#include "records/store.hpp"
namespace xyf { namespace menu {
namespace {
bool usable(const State& s, uint32_t i) { return s.catalog && i < s.catalog->count && (s.catalog->items[i].flags & 1); }
bool storage_down(const State& s) { return s.storage != storage_unknown && s.storage != storage_ready; }
Screen home(const State& s) { return s.no_firmware ? Screen::home_empty : Screen::main; }
}

const char* firmware_name(char* out, uint32_t bytes, const catalog::Item& f) {
    uint32_t at = 0;
    for (uint32_t i = 0; i != sizeof(f.name) && f.name[i] && at + 1 < bytes; ++i) out[at++] = f.name[i];
    if (f.kind == store::kind_custom) {
        out[at] = 0;
        return out;
    }
    if (f.version[0] && at + 1 < bytes) out[at++] = ' ';
    for (uint32_t i = 0; i != sizeof(f.version) && f.version[i] && at + 1 < bytes; ++i) out[at++] = f.version[i];
    out[at] = 0;
    return out;
}

bool needs_storage(const State& s, uint32_t item) { return storage_down(s) && item != item_settings; }

void start(State& s, const catalog::Catalog* catalog, bool has_builtin) {
    for (uint32_t i = 0; i != sizeof(s); ++i)
        reinterpret_cast<char*>(&s)[i] = 0;   // storage unknown (the caller sets it)
    s.catalog = catalog;
    bool any = has_builtin;
    for (uint32_t i = 0; !any && catalog && i != catalog->count; ++i) any = usable(s, i);
    s.screen = any ? Screen::main : Screen::home_empty;
    s.no_firmware = !any;
}

void rescan(State& s, const catalog::Catalog* catalog) {
    const uint32_t row = s.main_selected, storage = s.storage;
    const bool shift = s.shift_held, workspace = s.workspace_due;
    // Field by field: a copy of the whole state could compile to memcpy.
    const Screen screen = s.screen, back = s.setting_back;
    const bool packs = screen == Screen::content || screen == Screen::pack;
    const bool keep = packs || in_settings(screen) || screen == Screen::changes || screen == Screen::firmware;
    const uint32_t entry = s.entry, section = s.settings_section, pack = s.pack_selected, op = s.pack_op;
    const uint32_t change = s.changes_selected, base = s.base_selected;
    const uint32_t base_marks = s.base_marks, base_deletable = s.base_deletable; // the caller's, until its next pass
    const char *const note = s.settings_note, *const result = s.pack_result, *const said = s.changes_note;
    const char* const base_note = s.base_note;
    const bool hold = s.hold, timed = s.hold_timed;
    const uint32_t since = s.hold_since, fill = s.hold_fill;
    const char* const passing = s.passing; // home's passing line keeps its time
    const uint32_t passing_since = s.passing_since;
    const bool passing_timed = s.passing_timed;
    // The packs as read (the caller's): kept on every screen, so no frame shows them gone while they are read again
    const char* const* const pack_names = s.pack_names;
    const uint8_t* const pack_flags = s.pack_flags;
    const char* const* const pack_facts = s.pack_facts;
    const char *const pack_note = s.pack_note, *const disk_text = s.disk_text;
    const uint32_t pack_count = s.pack_count, pack_fact = s.pack_fact;
    const bool pack_ready = s.pack_ready, disk_short = s.disk_short;
    uint8_t rows[settings::sections + settings::rows];
    for (uint32_t i = 0; i != settings::sections; ++i) rows[i] = s.settings_rows[i];
    for (uint32_t i = 0; i != settings::rows; ++i) rows[settings::sections + i] = s.setting_value[i];
    char picked[sizeof(s.picked)];
    for (uint32_t i = 0; i != sizeof(picked); ++i) picked[i] = s.picked[i];
    const uint32_t settings_picked = s.settings_picked;
    start(s, catalog, true);
    for (uint32_t i = 0; i != sizeof(picked); ++i) s.picked[i] = picked[i]; // clicks not taken yet
    s.settings_picked = settings_picked;
    s.storage = storage; // the view stays (the caller's loop updates it)
    s.shift_held = shift;
    s.workspace_due = workspace;
    s.passing = passing;
    s.passing_since = passing_since;
    s.passing_timed = passing_timed;
    s.main_selected = row;
    for (uint32_t i = 0; i != settings::sections; ++i) s.settings_rows[i] = rows[i];
    for (uint32_t i = 0; i != settings::rows; ++i) s.setting_value[i] = rows[settings::sections + i];
    s.pack_names = pack_names;
    s.pack_flags = pack_flags;
    s.pack_facts = pack_facts;
    s.pack_note = pack_note;
    s.disk_text = disk_text;
    s.pack_count = pack_count;
    s.pack_ready = pack_ready;
    s.disk_short = disk_short;
    if (!keep) return;
    s.screen = screen;
    s.entry = entry;
    s.settings_note = note;
    s.settings_section = section;
    s.setting_back = back;
    s.changes_selected = change; // (the caller's next pass clamps it to the list)
    s.changes_note = said;
    s.base_selected = base;
    s.base_marks = base_marks;
    s.base_deletable = base_deletable;
    s.base_note = base_note;
    s.hold = hold; // a held m4 (the save's rescan): a delete waits for the list
    s.hold_timed = timed;
    s.hold_since = since;
    s.hold_fill = fill;
    if (!packs) return;
    s.pack_reload = true; // read again (a rescan can follow any change on the device), the last reading shown meanwhile
    s.pack_selected = pack;
    s.pack_fact = pack_fact;
    s.pack_result = result;
    s.pack_op = op; // a flip made as a job ended: saved once the list is read again
}

const char* boot_label(const State& s) {
    // while storage starts or is unavailable the row says so (product), never a fallback name.
    if (s.storage == storage_waiting) return "";
    if (s.storage == storage_unavailable) return "Storage unavailable";
    if (storage_down(s)) return "Starting storage...";
    if (s.continue_label) return s.continue_label;
    if (s.catalog && s.catalog->default_index < s.catalog->count)
        return s.catalog->items[s.catalog->default_index].name;
    if (s.storage == storage_ready) return "Continue (no startup firmware set)";
    return "Continue (built-in OP-XY)"; // offline modes: the embedded stock OS
}

const char* main_label(const State&, uint32_t item) {
    static const char* const names[main_items] = {"firmware", "content", "changes", "settings"};
    return item < main_items ? names[item] : "";
}

uint32_t home_rows(const State& s, uint32_t* rows) {
    uint32_t n = 0;
    rows[n++] = item_firmware;
    if (!s.no_firmware) {
        rows[n++] = item_content;
        if (s.changes_count) rows[n++] = item_changes; // only while the next boot changes something
    }
    rows[n++] = item_settings;
    return n;
}

uint32_t home_index(const State& s, const uint32_t* rows, uint32_t n) {
    uint32_t at = 0; // a row gone (changes, its last change undone): the one before it (content), not settings
    for (uint32_t i = 0; i != n; ++i)
        if (rows[i] <= s.main_selected) at = i;
    return at;
}

uint32_t bases(const State& s, uint32_t* rows) { // every firmware that boots alone (not a mod set)
    uint32_t n = 0;
    for (uint32_t i = 0; s.catalog && i != s.catalog->count && n != max_bases; ++i)
        if (!(s.catalog->items[i].flags & (catalog::flag_mod_set | catalog::flag_invalid_record))) rows[n++] = i;
    return n;
}

const char* main_note(const State& s) { // a refused key's line; the saved selection's while it stands
    if (s.note) return s.note;
    if (storage_down(s)) return 0;
    return s.continue_note ? s.continue_note : s.refusal_disk;
}

uint32_t setting_value(const State& s, uint32_t row) { return row < settings::rows ? s.setting_value[row] : ~0u; }

namespace {
// m4 pressed where holding it undoes or uninstalls: the band from the next pass (hold_step).
Action hold_begin(State& s) {
    s.hold = true;
    s.hold_timed = false;
    s.hold_fill = 0;
    return Action::redraw;
}
// the Settings pages. Their columns: the section (Settings only), the setting, its value; knob n turns column n
// from the page's first. A list's knob moves its selection (clamped) and its click goes into the selected item; a
// value's knob sets the value at once (a turn: the next or previous, clamped; a click: the next, wrapping). m1 back;
// -, +, PLAY and STOP do nothing. The Uninstall page (About's last row, knob 2's push there; knob 1's on a
// section's page): holding m4 to the end of its band uninstalls (hold_step); m1 back.
Action settings_key(State& s, uint32_t k) {
    if (k == key_track1) { // m1: back
        s.settings_note = 0;
        s.screen = s.screen == Screen::settings ? home(s) :
                   s.screen == Screen::section  ? Screen::settings :
                                                  s.setting_back; // a setting's page, Uninstall's
        return Action::redraw;
    }
    if (s.screen == Screen::uninstall) {
        if (k != key_track1 + 3 || s.shift_held || !s.can_uninstall()) return Action::none;
        s.settings_note = 0;
        return hold_begin(s);
    }
    const bool turn = (k & key_turn) != 0, forward = (k & ~(key_turn | knob_bits)) == key_plus;
    const uint32_t knob = turn ? turn_knob(k) : k - key_knob1 + 1;
    if (!turn && k - key_knob1 >= knobs) return Action::none;
    const uint32_t column = knob - 1 + (s.screen == Screen::settings ? 0u : s.screen == Screen::section ? 1u : 2u);
    const uint32_t section = s.settings_section, n = settings::section_rows(section);
    uint8_t& at = s.settings_rows[section];
    const uint32_t row = settings::section_row(section, at);
    if (column == 0 || column == 1) {
        if (turn) {
            const uint32_t from = column ? uint32_t(at) : section, last = column ? n - 1 : settings::sections - 1;
            const uint32_t to = forward ? (from < last ? from + 1 : last) : (from ? from - 1 : 0);
            if (to == from) return Action::none;
            if (column) at = uint8_t(to);
            else s.settings_section = to;
            s.settings_note = 0;
            return Action::redraw;
        }
        if (column == 1 && row >= settings::rows && row != settings::row_uninstall)
            return Action::none; // About's facts: nothing inside
        s.setting_back = s.screen;
        s.screen = !column ? Screen::section : row == settings::row_uninstall ? Screen::uninstall : Screen::setting;
        s.settings_note = 0;
        return Action::redraw;
    }
    if (column != 2 || row >= settings::rows) return Action::none;
    const uint32_t count = settings::option_counts[row], now = setting_value(s, row);
    uint32_t to = now >= count ? 0 : now;
    if (!turn) to = now >= count || now + 1 == count ? 0 : now + 1;
    else if (now < count) to = forward ? (now + 1 < count ? now + 1 : now) : (now ? now - 1 : 0);
    if (to == now) return Action::none;
    s.setting_value[row] = uint8_t(to);
    s.settings_picked |= 1u << row;
    s.settings_note = 0;
    return Action::set_setting;
}
// A list's knob 1 turn (clamped): at moved, last its last row; redraw when it moved.
Action clamp_turn(uint32_t& at, uint32_t last, uint32_t k) {
    const bool forward = (k & ~(key_turn | knob_bits)) == key_plus;
    const uint32_t to = forward ? (at < last ? at + 1 : last) : (at ? at - 1 : 0);
    if (to == at) return Action::none;
    at = to;
    return Action::redraw;
}
bool knob1_turn(uint32_t k) { return (k & key_turn) && turn_knob(k) == 1; }
// Changes (change . new value): knob 1 turns the list (clamped); m4 undoes the selected row (a press, as on
// Content; a row that can't be undone here: m4's press says why); m1 back. Rows have no page: -, +, PLAY, STOP and the
// other knobs do nothing.
Action changes_key(State& s, uint32_t k) {
    if (k == key_track1) {
        s.screen = home(s);
        s.changes_note = 0;
        return Action::redraw;
    }
    const uint32_t at = s.changes_selected;
    if (k == key_track1 + 3 && !s.shift_held && at < s.changes_shown) {
        s.changes_note = 0;
        s.entry = at;
        return Action::undo_change;
    }
    if (!knob1_turn(k) || !s.changes_shown) return Action::none;
    s.changes_note = 0;
    return clamp_turn(s.changes_selected, s.changes_shown - 1, k);
}
// Library entry i is the startup base from this click on (State's picks).
Action pick(State& s, uint32_t i) {
    s.firmware = &s.catalog->items[i];
    for (uint32_t k = 0; k != sizeof(s.picked); ++k) s.picked[k] = s.firmware->id[k];
    return Action::pick_startup;
}
// Firmware (the bases, a check mark beside the startup one): knob 1 turns the list (clamped). Knob 1's push, or knob 2
// (turned or pushed), on a row that can boot picks it as the startup base (pick_startup; m4 then boots it, its
// content put
// back). m4 marks the selected firmware for deletion, or takes the mark away (mark_base: the caller saves it, as a
// pack's on Content; a firmware that stays says why). A marked firmware is not picked. m1 back; -, +, PLAY, STOP and
// the other knobs do nothing.
Action firmware_key(State& s, uint32_t k) {
    if (k == key_track1) {
        s.screen = home(s);
        return Action::redraw;
    }
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows);
    if (s.base_selected < n && k == key_track1 + 3 && !s.shift_held) {
        s.entry = rows[s.base_selected];
        return Action::mark_base;
    }
    if (s.base_selected < n && (k == key_knob1 || k == key_knob1 + 1 || ((k & key_turn) && turn_knob(k) == 2)) &&
        (s.catalog->items[rows[s.base_selected]].flags & (catalog::flag_usable | catalog::flag_content_missing))) {
        if (s.base_marks >> rows[s.base_selected] & 1u) {
            s.base_note = "Deleted at the next boot: m4 undoes it.";
            return Action::redraw;
        }
        return pick(s, rows[s.base_selected]);
    }
    if (!knob1_turn(k)) return Action::none;
    return n ? clamp_turn(s.base_selected, n - 1, k) : Action::none;
}
// a pack's on/off (knob 2) saved by the caller, or why not.
Action pack_toggle(State& s) {
    const uint8_t f = s.pack_flags[s.pack_selected];
    if (f & pf_marked) s.pack_result = "Deleted at the next boot: m4 undoes it.";
    else if (!(f & pf_on) && (f & pf_unavailable)) s.pack_result = "Not made for this firmware.";
    else {
        s.pack_op = pack_op_toggle;
        s.pack_result = 0;
    }
    return Action::redraw;
}
// the Content page (pack . on/off) and a pack's own page (fact . value): knob 1 turns the list
// (clamped), its push opens the pack's page (from the list); knob 2 sets the on/off (clockwise on), its push steps it
// (on a pack's page only while on/off is the selected fact). m1 back; SHIFT + m3 every pack on, or off when all are on;
// m4 on the list marks the selected pack for deletion (as every change, the next boot does it), or takes the mark
// away again. -, +, PLAY and STOP do nothing.
Action content_key(State& s, uint32_t k) {
    const uint32_t m3 = key_track1 + 2, m4 = key_track1 + 3;
    const bool list = s.screen == Screen::content;
    if (k == key_track1) {
        s.screen = list ? home(s) : Screen::content;
        s.pack_result = 0;
        return Action::redraw;
    }
    if (s.pack_op || !s.pack_ready || !s.pack_count) return Action::none; // the last one not saved yet
    if (list && k == m3 && s.shift_held) {
        s.pack_op = pack_op_all;
        s.pack_result = 0;
        return Action::redraw;
    }
    if (list && k == m4 && !s.shift_held && pack_deletable(s)) {
        s.pack_op = s.pack_flags[s.pack_selected] & pf_marked ? pack_op_keep : pack_op_delete;
        s.pack_result = 0;
        return Action::redraw;
    }
    const bool turn = (k & key_turn) != 0, forward = (k & ~(key_turn | knob_bits)) == key_plus;
    if (!turn && k - key_knob1 >= knobs) return Action::none;
    const uint32_t knob = turn ? turn_knob(k) : k - key_knob1 + 1;
    if (knob == 1 && turn) {
        const Action a = list ? clamp_turn(s.pack_selected, s.pack_count - 1, k) :
                                clamp_turn(s.pack_fact, pack_facts_count, k); // a pack's page: on/off, then its facts
        if (a != Action::none) s.pack_result = 0;
        return a;
    }
    if (knob == 1) { // into the pack's page
        if (!list) return Action::none;
        s.screen = Screen::pack;
        s.pack_fact = 0;
        s.pack_result = 0;
        return Action::redraw;
    }
    if (knob != 2 || (!list && s.pack_fact)) return Action::none;
    const uint8_t f = s.pack_flags[s.pack_selected];
    if (turn && !(f & pf_marked) && forward == ((f & pf_on) != 0)) return Action::none; // already so
    return pack_toggle(s);
}
}

namespace {
// The first row's PLAY before the redesign, m4 since: converge to what is saved, then boot; with SHIFT held only the
// first, when there is something to do.
Action boot(State& s) {
    if (s.shift_held && !applies(s)) return Action::none;
    if (s.undo_offer) return Action::undo; // the status line's offer comes first
    if (!s.shift_held && !s.pending) return Action::continue_boot;
    s.note = s.refusal_disk; // refused up front, nothing starts
    return s.note ? Action::redraw : s.shift_held ? Action::apply_stay : Action::apply;
}
const char* storage_refusal(const State& s) {
    return s.storage == storage_unavailable ? "Storage unavailable: the firmware library can't be read." :
                                              "Storage is still starting.";
}
// knob 2 turned on home's firmware row: the next (or previous) base that can boot and isn't marked for deletion,
// clamped, picked as the Firmware page's knob 2 picks one (pick_startup).
Action startup_step(State& s, bool down) {
    uint32_t rows[max_bases];
    const int n = int(bases(s, rows)), step = down ? 1 : -1;
    int at = down ? -1 : n;
    for (int i = 0; i != n; ++i)
        if (s.firmware == &s.catalog->items[rows[i]]) at = i;
    for (int i = at + step; i >= 0 && i < n; i += step)
        if ((s.catalog->items[rows[i]].flags & (catalog::flag_usable | catalog::flag_content_missing)) &&
            !(s.base_marks >> rows[i] & 1u))
            return pick(s, rows[i]);
    return Action::none;
}
// Home: knob 1 turns the rows, its click goes into the selected one; m4 boots, SHIFT + m4 applies and
// stays (boot). Values are read-only here but the firmware row's (knob 2 turns it, startup_step); PLAY, STOP, - / + and
// the other knobs do nothing.
Action home_key(State& s, uint32_t k) {
    uint32_t rows[main_items];
    const uint32_t n = home_rows(s, rows), at = home_index(s, rows, n);
    if (k & key_turn) {
        const bool down = (k & ~(key_turn | knob_bits)) == key_plus;
        if (turn_knob(k) == 2 && rows[at] == item_firmware && !storage_down(s)) return startup_step(s, down);
        if (turn_knob(k) != 1) return Action::none;
        const uint32_t to = down ? (at + 1 < n ? at + 1 : at) : (at ? at - 1 : 0);
        if (rows[to] == s.main_selected) return Action::none;
        s.main_selected = rows[to];
        s.note = 0;
        return Action::redraw;
    }
    if (k == key_track1 + 3) { // m4
        if (s.no_firmware) {
            s.note = "No firmware to boot yet.";
            return Action::redraw;
        }
        if (storage_down(s)) {
            s.note = storage_refusal(s);
            return Action::redraw;
        }
        s.note = 0;
        return boot(s);
    }
    if (k != key_knob1) return Action::none;
    const uint32_t row = rows[at];
    s.main_selected = row;
    if (needs_storage(s, row)) { // refused with the reason (Settings still opens)
        s.note = storage_refusal(s);
        return Action::redraw;
    }
    s.note = 0;
    switch (row) {
    case item_content: // read again on every opening
        s.screen = Screen::content;
        s.pack_reload = true;
        s.pack_ready = s.hold = false;
        s.pack_selected = s.pack_count = 0;
        s.pack_op = pack_op_none;
        s.pack_result = 0;
        return Action::redraw;
    case item_changes:
        s.screen = Screen::changes;
        s.changes_selected = 0;
        s.changes_note = 0;
        return Action::redraw;
    case item_firmware: { // the bases, the startup one selected
        uint32_t rows[max_bases];
        const uint32_t n = bases(s, rows);
        s.base_selected = 0;
        for (uint32_t i = 0; i != n; ++i)
            if (s.firmware == &s.catalog->items[rows[i]]) s.base_selected = i;
        s.screen = Screen::firmware;
        return Action::redraw;
    }
    case item_settings:
        s.screen = Screen::settings;
        s.settings_note = 0;
        return Action::redraw;
    default: return Action::none;
    }
}
}

Action key(State& s, uint32_t k, bool pressed) {
    if (k == key_shift) {
        // home labels m1-m4 with what SHIFT does, so its press and release show at once
        const bool shown = s.shift_held != pressed && (s.screen == Screen::main || s.screen == Screen::home_empty ||
                                                       s.screen == Screen::content || s.screen == Screen::pack);
        s.shift_held = pressed;
        return shown ? Action::redraw : Action::none;
    }
    if (s.hold) { // the band has the keys: only m4's release counts (let go before the end: nothing happens)
        if (k != key_track1 + 3 || pressed) return Action::none;
        s.hold = false;
        return Action::redraw;
    }
    if (!pressed) return Action::none;
    s.pressed = true; // a failure's line stays until a key: the caller's home line, the pages' own here
    s.settings_note = 0;
    s.pack_result = s.changes_note = s.base_note = 0;
    if (s.screen == Screen::main || s.screen == Screen::home_empty) return home_key(s, k);
    if (in_settings(s.screen)) return settings_key(s, k);
    if (s.screen == Screen::content || s.screen == Screen::pack) return content_key(s, k);
    if (s.screen == Screen::changes) return changes_key(s, k);
    if (s.screen == Screen::firmware) return firmware_key(s, k);
    return Action::none;
}
void pass_line(State& s, const char* line) {
    s.passing = line;
    s.passing_timed = false;
}
const char* passing_step(State& s, uint32_t now_ms) {
    if (!s.passing) return 0;
    if (!s.passing_timed) { // drawn from this pass
        s.passing_timed = true;
        s.passing_since = now_ms;
        return 0;
    }
    if (now_ms - s.passing_since < passing_ms) return 0;
    const char* gone = s.passing;
    s.passing = 0;
    return gone;
}
uint32_t passing_due(const State& s) { return s.passing && s.passing_timed ? s.passing_since + passing_ms : 0; }
namespace {
const uint32_t hold_step_ms = hold_ms / hold_steps;
}
Action hold_step(State& s, uint32_t now_ms) {
    if (!s.hold) return Action::none;
    if (!s.hold_timed) { // the band is on screen from this pass
        s.hold_timed = true;
        s.hold_since = now_ms;
        return Action::none;
    }
    const uint32_t held = now_ms - s.hold_since;
    if (held >= hold_ms) {
        s.hold = false;
        return s.screen == Screen::uninstall ? Action::uninstall : Action::redraw; // the caller starts it
    }
    uint32_t fill = 0;
    while ((fill + 1) * hold_step_ms <= held) ++fill;
    if (fill == s.hold_fill) return Action::none;
    s.hold_fill = fill;
    return Action::redraw;
}
uint32_t hold_due(const State& s) {
    if (!s.hold || !s.hold_timed) return 0;
    return s.hold_since + (s.hold_fill + 1) * hold_step_ms;
}
}}
