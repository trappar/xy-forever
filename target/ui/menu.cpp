#include "ui/menu.hpp"
#include "../../native/text.hpp"
#include "records/settings.hpp"
#include "records/store.hpp"
namespace xyf { namespace menu {
const char note_hold[] = "Hold m2 to uninstall.", note_import[] = "To cancel, delete it under firmware.",
           note_marked[] = "Deleted at the next boot: m2 undoes it.", note_kept[] = "OP-XY 1.2.1 is kept for recovery.",
           note_stays[] = "This firmware can't be deleted.",
           note_marked_first[] = "It's marked for deletion: undo that first.",
           note_applies[] = "Nothing to undo: the next boot applies it.", note_no_guide[] = "This mod has no guide.",
           note_packs_unread[] = "The sound packs are not read yet.";
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
static const char note_bluetooth_hold[] = "Hold the button until the bar is full.",
                  note_bluetooth_later[] = "You can install it later under device.",
                  note_bluetooth_first[] = "Install Bluetooth again before you boot.";
#endif

const char* firmware_name(char* out, uint32_t bytes, const char* name, const char* version, uint32_t kind) {
    uint32_t at = 0;
    while (*name && at + 1 < bytes) out[at++] = *name++;
    if (kind != store::kind_custom && *version) {
        if (at + 1 < bytes) out[at++] = ' ';
        while (*version && at + 1 < bytes) out[at++] = *version++;
    }
    out[at] = 0;
    return out;
}
const char* firmware_name(char* out, uint32_t bytes, const catalog::Item& f) {
    return firmware_name(out, bytes, f.name, f.version, f.kind);
}

namespace {
// The firmware selected now, by its id (base_id).
void hold_base(State& s) {
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows);
    s.base_id[0] = 0;
    if (s.base_selected < n)
        for (uint32_t k = 0; k != sizeof(s.base_id); ++k) s.base_id[k] = s.catalog->items[rows[s.base_selected]].id[k];
}
}

void start(State& s, const catalog::Catalog* catalog) {
    for (uint32_t i = 0; i != sizeof(s); ++i)
        reinterpret_cast<char*>(&s)[i] = 0; // Screen::main, storage unknown (the caller sets it)
    s.catalog = catalog;
}

void rescan(State& s, const catalog::Catalog* catalog) {
    s.catalog = catalog;
    s.firmware = 0; // it points into the catalog: the caller's menu_state sets it again
    s.note = 0;
    // read again (a rescan can follow any change on the device), the last reading shown meanwhile
    if (s.screen == Screen::content) s.pack_reload = true;
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows);
    for (uint32_t i = 0; i != n; ++i)
        if (xyf_core::text::same(s.catalog->items[rows[i]].id, s.base_id)) s.base_selected = i;
    if (s.base_selected >= n) s.base_selected = n ? n - 1 : 0;
    hold_base(s);
}

bool still_marks(State& s) {
    for (uint32_t i = 0; s.catalog && i != s.catalog->count; ++i)
        if (xyf_core::text::same(s.catalog->items[i].id, s.mark_id)) {
            s.entry = i;
            return base_marked(s, i) == s.mark_was;
        }
    return false;
}

const char* boot_label(const State& s) {
    // while storage starts or is unavailable the row says so (product), never a fallback name.
    if (s.storage == storage_waiting) return "";
    if (s.storage == storage_unavailable) return "Storage unavailable";
    if (storage_down(s)) return "Starting storage...";
    if (s.continue_label) return s.continue_label;
    if (s.catalog && s.catalog->default_index < s.catalog->count)
        return s.catalog->items[s.catalog->default_index].name;
    return "Continue (no startup firmware set)";
}

const char* main_label(const State&, uint32_t item) {
    static const char* const names[main_items] = {"firmware", "sound packs", "mods", "settings", "device"};
    return item < main_items ? names[item] : "";
}

uint32_t home_rows(const State& s, uint32_t* rows) {
    uint32_t n = 0;
    rows[n++] = item_firmware;
    rows[n++] = item_content;
    if (loads_mods(next_startup(s), s.mods)) rows[n++] = item_mods; // only while what starts next can load them
    rows[n++] = item_device;
    rows[n++] = item_settings;
    return n;
}

uint32_t home_index(const State& s, const uint32_t* rows, uint32_t n) {
    uint32_t at = 0; // a row gone (mods, another firmware picked): the one before it
    for (uint32_t i = 0; i != n; ++i)
        if (rows[i] <= s.main_selected && rows[at] != s.main_selected) at = i; // (settings comes after device)
    return at;
}

uint32_t bases(const State& s, uint32_t* rows) { // every firmware that boots alone (not a mod set)
    uint32_t n = 0;
    for (uint32_t i = 0; s.catalog && i != s.catalog->count && n != max_bases; ++i)
        if (!(s.catalog->items[i].flags & (catalog::flag_mod_set | catalog::flag_invalid_record))) rows[n++] = i;
    return n;
}

bool base_marked(const State& s, uint32_t entry) { return entry < 32 && (s.base_marks >> entry & 1u); }

const catalog::Item* next_startup(const State& s) {
    const catalog::Item* const f = saved_startup(s);
    for (uint32_t i = 0; f && s.base_marks && s.catalog && i != s.catalog->count; ++i)
        if (f == &s.catalog->items[i] && base_marked(s, i)) return 0;
    return f;
}

const char* cannot_boot(const State& s) {
    if (storage_down(s) || !s.catalog) return 0; // (Home says what storage does)
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (s.bluetooth.unfinished != Bluetooth::App::none) return note_bluetooth_first;
#endif
    if (!next_startup(s)) {
        uint32_t rows[max_bases];
        return bases(s, rows) ? "Choose a startup firmware." : "Nothing to boot yet: add a firmware.";
    }
    return s.refusal_disk;
}

#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
bool bluetooth_installs(const State& s, Bluetooth::App app) {
    const Bluetooth& b = s.bluetooth;
    return app == b.unfinished ? app != Bluetooth::App::none : app != b.now && b.have[uint32_t(app)];
}
Bluetooth::App bluetooth_first(const State& s) {
    const Bluetooth& b = s.bluetooth;
    if (b.unfinished != Bluetooth::App::none && !b.either) return b.unfinished;
    return b.now == Bluetooth::App::v102 || b.either ? Bluetooth::App::v101 : Bluetooth::App::none;
}
__attribute__((cold)) Action bluetooth_open(State& s, Bluetooth::App app) {
    Bluetooth& b = s.bluetooth;
    if (s.screen != Screen::bluetooth) {
        b.uninstalls = s.screen == Screen::uninstall;
        b.leads = false;
        b.starts = Bluetooth::no_start;
    }
    b.offers = false;
    b.target = app;
    b.phase = Bluetooth::looks;
    b.title = b.line = 0;
    s.screen = Screen::bluetooth;
    return Action::bluetooth_check;
}
__attribute__((cold)) Action bluetooth_offer(State& s, Bluetooth::App app, Bluetooth::Start starts) {
    Bluetooth& b = s.bluetooth;
    b.origin = s.screen;
    const Action look = bluetooth_open(s, app);
    b.offers = b.leads = true;
    b.starts = starts;
    return look;
}
__attribute__((cold)) Action bluetooth_back(State& s, bool said) {
    Bluetooth& b = s.bluetooth;
    const bool offered = b.offers;
    b.offers = false;
    // (asks: XY Forever opened here by itself, and what the versions show is not known yet.)
    s.screen = b.unfinished != Bluetooth::App::none ? Screen::main :
               b.leads                              ? b.origin :
               b.uninstalls                         ? Screen::uninstall :
               b.asks                               ? Screen::main :
                                                      Screen::versions;
    if (!offered) return Action::redraw;
    if (b.starts != Bluetooth::no_start) // what would have started without the question
        return b.starts == Bluetooth::start_once ? Action::boot_applied : Action::continue_boot;
    if (said) s.note = note_bluetooth_later;
    return Action::redraw;
}
#endif
namespace {
bool startable(const State& s, uint32_t entry) {
    return (s.catalog->items[entry].flags & (catalog::flag_usable | catalog::flag_content_missing)) != 0;
}
}
uint32_t once_entry(const State& s) {
    uint32_t rows[max_bases];
    if (s.screen != Screen::firmware || s.base_selected >= bases(s, rows)) return ~0u;
    const uint32_t entry = rows[s.base_selected];
    return next_startup(s) == &s.catalog->items[entry] ? ~0u : entry;
}
bool once_blocked(const State& s, uint32_t entry) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (s.bluetooth.unfinished != Bluetooth::App::none) return true;
#endif
    return base_marked(s, entry) || !startable(s, entry) || s.refusal_disk;
}

const char* page_note(const State& s) {
    switch (s.screen) {
    case Screen::content: return s.note ? s.note : s.pack_result;
    case Screen::mods: return s.note ? s.note : s.mods_line ? s.mods_line : s.mods_note;
    case Screen::changes: return s.note ? s.note : s.changes_note;
    case Screen::firmware: return s.note ? s.note : s.base_note;
    case Screen::main: return s.note;
    default: return s.note ? s.note : s.settings_note;
    }
}
namespace {
bool begins(const char* line, const char* with) {
    while (*with && *line == *with) ++line, ++with;
    return !*with;
}
bool one_of(const char* line, const char* const* lines, uint32_t n) {
    for (uint32_t i = 0; i != n; ++i)
        if (begins(line, lines[i])) return true;
    return false;
}
}
bool informs(const char* line) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (line == note_bluetooth_hold || line == note_bluetooth_later) return true;
#endif
    static const char* const lines[] = {note_hold,  note_import,       note_marked,  note_kept,
                                        note_stays, note_marked_first, note_applies, note_no_guide};
    return one_of(line, lines, sizeof(lines) / sizeof(lines[0]));
}
bool waits(const char* line) {
    static const char* const lines[] = {"Busy: ", settings::note_loading, note_packs_unread,
                                        "Checking the files to restore", "Installing content"};
    return one_of(line, lines, sizeof(lines) / sizeof(lines[0]));
}

AllMods all_mods(const State& s) {
    if (!s.mods || open_xy::fixed(*s.mods)) return AllMods::none;
    bool any = false;
    for (uint32_t i = 0; i != s.mods->shown; ++i) {
        const open_xy::Row& r = s.mods->rows[s.mods->list[i]];
        if (open_xy::gone(r)) continue;
        if (open_xy::on(r)) any = true;
        else if (!r.problem) return AllMods::on;
    }
    return any ? AllMods::off : AllMods::none;
}

bool guide_step(State& s) {
    if (!s.guide_pending || !selected_about(s)) return false;
    s.guide_pending = false;
    s.guide_open = selected_guide(s) != 0;
    if (!s.guide_open) {
        s.mods_line = note_no_guide;
        pass_line(s, s.mods_line);
    }
    return true;
}

void show_mods(State& s, uint32_t filter) {
    s.guide_open = s.guide_pending = false;
    open_xy::Table& t = *s.mods;
    s.mods_rows[t.filter] = uint16_t(s.mods_selected);
    open_xy::show(t, filter, true);
    const uint32_t row = s.mods_rows[filter];
    s.mods_selected = row < t.shown ? row : t.shown ? t.shown - 1 : 0;
}

uint32_t setting_value(const State& s, uint32_t row) { return row < settings::rows ? s.setting_value[row] : ~0u; }

namespace {
const uint32_t m1 = key_track1, m2 = m1 + 1, m3 = m1 + 2, m4 = m1 + 3;
// A knob's turn: which one (1..4, 0: no turn), and how far a list goes: a row, six with SHIFT.
uint32_t turned(uint32_t k) { return k & key_turn ? turn_knob(k) : 0u; }
bool forward(uint32_t k) { return (k & ~(key_turn | knob_bits)) == key_plus; }
// at moved among count, clamped.
uint32_t moved(uint32_t at, uint32_t count, bool down, uint32_t step) {
    if (!count) return 0;
    return down ? (at + step < count ? at + step : count - 1) : at > step ? at - step : 0u;
}
Action browse(const State& s, uint32_t& at, uint32_t count, uint32_t k) {
    const uint32_t to = moved(at, count, forward(k), s.shift_held ? 6u : 1u);
    if (to == at) return Action::none;
    at = to;
    return Action::redraw;
}

// What m3 opens on a row of Device: the Bluetooth versions (the install page after an install that did not finish, if a file
// says which), the tutorial, About, Uninstall.
Action device_open(State& s, uint32_t row) {
    if (row == settings::row_tutorial) return Action::tutorial;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (row == settings::row_bluetooth) {
        if (s.bluetooth.unfinished != Bluetooth::App::none && !s.bluetooth.either)
            return bluetooth_open(s, s.bluetooth.unfinished);
        s.bluetooth.selected = !bluetooth_installs(s, Bluetooth::App::v102); // one that it doesn't have
        s.screen = Screen::versions;
        return Action::redraw;
    }
#endif
    s.screen = row == settings::row_about ? Screen::about : Screen::uninstall;
    return Action::redraw;
}
// Settings: knob 1 the row, knob 2 its value (clamped); m3 or either knob's push the next value (wrapping). Device: the
// same keys, and its rows open something.
Action settings_key(State& s, uint32_t k) {
    const Part p = part(s);
    uint32_t& selected = p.first ? s.device_selected : s.settings_selected;
    const uint32_t knob = turned(k), at = p.first + selected;
    if (knob == 1) return browse(s, selected, p.n, k);
    if (knob ? knob != 2 : (k != m3 || s.shift_held) && k != key_knob1 && k != key_knob1 + 1) return Action::none;
    if (p.first) return knob ? Action::none : device_open(s, at);
    const uint32_t count = settings::option_counts[at], now = setting_value(s, at);
    const uint32_t to = now >= count ? 0 : knob ? moved(now, count, forward(k), 1) : now + 1 == count ? 0 : now + 1;
    if (to == now) return Action::none;
    s.setting_value[at] = uint8_t(to);
    s.settings_picked |= 1u << at;
    return Action::set_setting;
}
Action begin_hold(State& s) {
    s.hold = true;
    s.hold_timed = false;
    s.hold_for = 0;
    return Action::redraw;
}
// Uninstall: m2 held to the end of its bar (hold_step).
Action uninstall_key(State& s, uint32_t k) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    const Bluetooth::App first = bluetooth_first(s);
    if (first != Bluetooth::App::none) // m2: that install, with its own hold
        return k == m2 && !s.shift_held && bluetooth_installs(s, first) ? bluetooth_open(s, first) : Action::none;
    if (s.bluetooth.asks) return Action::none;
#endif
    if (k != m2 || s.shift_held || !s.can_uninstall()) return Action::none;
    return begin_hold(s);
}
// Review: m2 undoes the selected row, m3 every one (rows that can't be undone here stay: m2 says why).
Action changes_key(State& s, uint32_t k) {
    const uint32_t count = s.changes ? s.changes->count : 0;
    if (turned(k) == 1) return browse(s, s.changes_selected, count, k);
    if (s.shift_held || !count || (k != m2 && k != m3)) return Action::none;
    s.entry = s.changes_selected;
    return k == m2 ? Action::undo_change : Action::undo_all;
}
// Library entry i is the startup base from this click on (State's picks).
Action pick(State& s, uint32_t i) {
    s.firmware = &s.catalog->items[i];
    for (uint32_t k = 0; k != sizeof(s.picked); ++k) s.picked[k] = s.firmware->id[k];
    return Action::pick_startup;
}
// Firmware: m3 or knob 1's push makes the selected one the startup base (m4 then boots it, its content put back); m2
// marks it for deletion, or takes the mark away (mark_base: the caller saves it; a firmware that stays says why). A
// marked firmware is not picked.
Action firmware_key(State& s, uint32_t k) {
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows);
    if (turned(k) == 1) return browse(s, s.base_selected, n, k);
    if (s.base_selected >= n) return Action::none;
    const uint32_t entry = rows[s.base_selected];
    if (k == m2 && !s.shift_held) {
        s.entry = entry;
        for (uint32_t i = 0; i != sizeof(s.mark_id); ++i) s.mark_id[i] = s.catalog->items[entry].id[i];
        s.mark_was = base_marked(s, entry);
        if (!s.mark_was) s.unlisted = true;
        return Action::mark_base;
    }
    if (((k != m3 || s.shift_held) && k != key_knob1) || !startable(s, entry)) return Action::none;
    if (base_marked(s, entry)) {
        s.base_note = note_marked;
        return Action::redraw;
    }
    return next_startup(s) == &s.catalog->items[entry] ? Action::none : pick(s, entry);
}
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The Bluetooth versions: knob 1 the row, m3 or its push opens the install page.
__attribute__((cold)) Action versions_key(State& s, uint32_t k) {
    if (turned(k) == 1) return browse(s, s.bluetooth.selected, 2, k);
    const Bluetooth::App app = bluetooth_version(s.bluetooth.selected);
    if (((k != m3 || s.shift_held) && k != key_knob1) || !bluetooth_installs(s, app)) return Action::none;
    return bluetooth_open(s, app);
}
#endif
// The sound packs: m3 or knob 1's push turns the selected one on or off; SHIFT + m3 every one on, or off when all are
// on; m2 marks it for deletion (as every change, the next boot does it), or takes the mark away.
Action content_key(State& s, uint32_t k) {
    if (s.pack_op || !s.pack_ready || !s.pack_count || !s.pack_flags) return Action::none; // the last one not saved yet
    if (turned(k) == 1) return browse(s, s.pack_selected, s.pack_count, k);
    const uint8_t f = s.pack_flags[s.pack_selected];
    if (k == m3 && s.shift_held) s.pack_op = pack_op_all;
    else if (k == m2 && !s.shift_held) s.pack_op = f & pf_marked ? pack_op_keep : pack_op_delete;
    else if (k != m3 && k != key_knob1) return Action::none;
    else if (f & pf_marked) s.pack_result = note_marked;
    else if (!(f & pf_on) && (f & pf_unavailable)) return Action::none; // (the status box says why)
    else s.pack_op = pack_op_toggle;
    return Action::redraw;
}
// Mods: knob 1 the filter, knob 2 the mod; m3 or knob 2's push turns it on or off, or says why not (its file's own
// problem stops turning it on only); m2 marks its file for deletion, or takes the mark away; SHIFT + m3 every mod listed on, or off when all are on.
Action mods_key(State& s, uint32_t k) {
    if (!s.mods || !s.mods->files) return Action::none;
    if (turned(k) == 1) {
        const uint32_t to = moved(s.mods->filter, open_xy::filters, forward(k), 1);
        if (to == s.mods->filter) return Action::none;
        show_mods(s, to);
        return Action::redraw;
    }
    if (turned(k) == 2) return browse(s, s.mods_selected, s.mods->shown, k);
    if (k == m3 && s.shift_held) {
        const AllMods all = all_mods(s);
        if (all == AllMods::none) return Action::none;
        for (uint32_t i = 0; i != s.mods->shown; ++i) {
            open_xy::Row& r = s.mods->rows[s.mods->list[i]];
            if (!open_xy::gone(r) && (all == AllMods::off || !r.problem)) open_xy::turn(r, all == AllMods::on);
        }
        s.mods_edited = true;
        return Action::redraw;
    }
    open_xy::Row* const r = selected_mod(s);
    if (r && k == key_knob1 + 2) {
        s.guide_pending = true;
        return guide_step(s) ? Action::redraw : Action::none;
    }
    const bool mark = k == m2 && !s.shift_held;
    if (!r || (!mark && k != m3 && k != key_knob1 + 1)) return Action::none;
    const bool to = !open_xy::on(*r);
    if (open_xy::fixed(*s.mods)) s.mods_line = mods_fixed_line(*s.mods);
    else if (mark && !open_xy::gone(*r) && !r->print) s.mods_line = "Can't delete it: the file can't be read.";
    else if (mark) {
        if (open_xy::gone(*r)) open_xy::unmark(*r);
        else open_xy::mark(*r);
        s.mods_edited = true;
    } else if (open_xy::gone(*r)) s.mods_line = note_marked;
    else if (to && r->problem)
        s.mods_line = open_xy::problem(*s.mods, s.mods->list[s.mods_selected], false, s.mods_text);
    else {
        open_xy::turn(*r, to);
        s.mods_edited = true;
    }
    return Action::redraw;
}
// m4 on every page: converge to what is saved, then boot (Firmware: the selected one, once); with SHIFT held only the
// first, when there is something to do. A boot that can't happen says why. Paused mods: m4 resumes them.
Action boot(State& s) {
    if (storage_down(s) || (s.shift_held && !applies(s))) return Action::none;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (s.bluetooth.unfinished != Bluetooth::App::none) {
        s.note = note_bluetooth_first;
        return Action::redraw;
    }
    if (s.screen == Screen::bluetooth && s.bluetooth.starts == Bluetooth::start_once && !s.shift_held)
        return Action::boot_applied; // the start that waited for the question
#endif
    if (!s.shift_held && resumes(s)) {
        s.mods_resume = true;
        return Action::redraw;
    }
    if (s.undo_offer) { // Home's line offers to undo a change that can't end: that first
        s.screen = Screen::main;
        return Action::redraw;
    }
    const uint32_t once = s.shift_held ? ~0u : once_entry(s);
    if (once != ~0u) {
        if (once_blocked(s, once)) {
            s.note = base_marked(s, once) ? note_marked :
                     startable(s, once)   ? s.refusal_disk :
                                            0; // (broken: its box says so)
            return s.note ? Action::redraw : Action::none;
        }
        for (uint32_t k = 0; k != sizeof(s.once); ++k) s.once[k] = s.catalog->items[once].id[k];
        return Action::boot_once;
    }
    // refused up front, nothing starts (the changes alone need no startup firmware)
    if (const char* const why = s.shift_held ? s.refusal_disk : cannot_boot(s)) {
        s.note = why;
        return Action::redraw;
    }
    if (s.shift_held) return Action::apply_stay;
    return s.pending || s.mods_edited || s.pack_op ? Action::apply : Action::continue_boot;
}
// knob 2 turned on home's firmware row: the next (or previous) base that can boot and isn't marked for deletion,
// clamped, picked as Firmware's m3 picks one (pick_startup).
Action startup_step(State& s, bool down) {
    uint32_t rows[max_bases];
    const int n = int(bases(s, rows)), step = down ? 1 : -1;
    int at = down ? -1 : n;
    for (int i = 0; i != n; ++i)
        if (next_startup(s) == &s.catalog->items[rows[i]]) at = i;
    for (int i = at + step; i >= 0 && i < n; i += step)
        if (startable(s, rows[i]) && !base_marked(s, rows[i])) return pick(s, rows[i]);
    return Action::none;
}
// Home: knob 1 turns the rows, its push opens the selected one; knob 2 turns the firmware row's value. Nothing while
// storage is not there.
Action home_key(State& s, uint32_t k) {
    uint32_t rows[main_items];
    const uint32_t n = home_rows(s, rows);
    uint32_t at = home_index(s, rows, n);
    if (storage_down(s)) return Action::none;
    if (turned(k) == 2 && rows[at] == item_firmware) return startup_step(s, forward(k));
    if (turned(k) == 1) {
        const Action a = browse(s, at, n, k);
        s.main_selected = rows[at];
        return a;
    }
    if (k == m2 && s.undo_offer && !s.shift_held) return Action::undo;
    if (k != key_knob1) return Action::none;
    s.main_selected = rows[at];
    switch (rows[at]) {
    case item_content: // read again on every opening
        s.screen = Screen::content;
        s.pack_reload = true;
        if (s.pack_op) break; // a change not saved yet: its rows stay until it is
        s.pack_ready = false;
        s.pack_selected = s.pack_count = 0;
        break;
    case item_mods: // (read in the background since the menu started)
        s.screen = Screen::mods;
        s.mods_selected = 0;
        for (uint32_t i = 0; i != open_xy::filters; ++i) s.mods_rows[i] = 0;
        if (s.mods) show_mods(s, s.mods->filter); // the filter stays as left
        break;
    case item_firmware: { // the startup one selected
        uint32_t entries[max_bases];
        const uint32_t count = bases(s, entries);
        s.base_selected = 0;
        for (uint32_t i = 0; i != count; ++i)
            if (saved_startup(s) == &s.catalog->items[entries[i]]) s.base_selected = i;
        s.screen = Screen::firmware;
        break;
    }
    case item_device: s.screen = Screen::device; break;
    default: s.screen = Screen::settings; break;
    }
    return Action::redraw;
}
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The install page: m2 held to the end installs; after a stop m2 looks again.
__attribute__((cold)) Action bluetooth_key(State& s, uint32_t k) {
    Bluetooth& b = s.bluetooth;
    if (s.shift_held) return Action::none;
    if (k != m2) return Action::none;
    if (b.phase == Bluetooth::stopped) return bluetooth_open(s, b.target);
    if (b.phase != Bluetooth::ready || !b.powered) return Action::none;
    return begin_hold(s);
}
#endif
// m1: Review from Home, while the next boot changes something; else back.
Action back(State& s) {
    if (s.screen == Screen::main) {
        if (storage_down(s) || s.shift_held || !reviews(s)) return Action::none;
        s.screen = Screen::changes;
        s.changes_selected = 0;
        return Action::redraw;
    }
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (s.screen == Screen::versions)
        s.device_selected = 0; // (also where XY Forever opened the install page by itself)
    if (s.screen == Screen::bluetooth) return bluetooth_back(s, true);
#endif
    s.screen = s.screen == Screen::about || s.screen == Screen::uninstall
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
                       || s.screen == Screen::versions
#endif
                   ?
                   Screen::device :
                   Screen::main;
    return Action::redraw;
}
}

Action key(State& s, uint32_t k, bool pressed) {
    if (k == key_shift) {
        // every page has the SHIFT mark and labels m1-m4 with what SHIFT does: its press and release show at once
        const bool shown = s.shift_held != pressed;
        s.shift_held = pressed;
        return shown ? Action::redraw : Action::none;
    }
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (bluetooth_runs(s)) return Action::none; // no key does anything then
#endif
    if (s.hold) { // the bar has the keys: only m2's release counts (let go before the end: how to do it)
        if (k != m2 || pressed) return Action::none;
        s.hold = false;
        s.settings_note = note_hold;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
        if (s.screen == Screen::bluetooth) s.settings_note = note_bluetooth_hold;
#endif
        return Action::redraw;
    }
    if (!pressed) return Action::none;
    s.guide_pending = false; // a later key or turn cancels a press waiting for the file
    if (s.screen == Screen::mods && s.guide_open) {
        if (k == key_knob1 + 2 || k == m1) {
            s.guide_open = false;
            return Action::redraw;
        }
        if (k != m4) return Action::none;
    }
    s.pressed = true; // a failure's line stays until a key: the caller's home line, the pages' own here
    const bool said = page_note(s) != 0;
    s.note = s.settings_note = s.pack_result = s.changes_note = s.base_note = s.mods_line = s.mods_note = 0;
    bool boots = k == m4 && s.screen != Screen::uninstall;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (s.screen == Screen::bluetooth && s.bluetooth.phase != Bluetooth::done &&
        s.bluetooth.unfinished == Bluetooth::App::none)
        boots = false; // (once it is installed, or to say why not)
#endif
    const Action a = k == m1 ? back(s) :
                     boots   ? boot(s) :
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
                     s.screen == Screen::bluetooth ? bluetooth_key(s, k) :
                     s.screen == Screen::versions  ? versions_key(s, k) :
#endif
                     s.screen == Screen::main                                   ? home_key(s, k) :
                     s.screen == Screen::settings || s.screen == Screen::device ? settings_key(s, k) :
                     s.screen == Screen::uninstall                              ? uninstall_key(s, k) :
                     s.screen == Screen::content                                ? content_key(s, k) :
                     s.screen == Screen::mods                                   ? mods_key(s, k) :
                     s.screen == Screen::changes                                ? changes_key(s, k) :
                     s.screen == Screen::firmware                               ? firmware_key(s, k) :
                                                                                  Action::none;
    if (s.screen == Screen::firmware) hold_base(s);
    return a == Action::none && said ? Action::redraw : a; // its line goes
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
    if (s.mods_line == gone) s.mods_line = 0;
    return gone;
}
uint32_t passing_due(const State& s) { return s.passing && s.passing_timed ? s.passing_since + passing_ms : 0; }
void hold_time(State& s, uint32_t now_ms) {
    if (!s.hold || !s.hold_timed) return;
    const uint32_t held = now_ms - s.hold_since;
    s.hold_for = held < hold_ms ? held : hold_ms;
}
Action hold_step(State& s, uint32_t now_ms) {
    if (!s.hold) return Action::none;
    if (!s.hold_timed) { // the bar is on screen from this pass
        s.hold_timed = true;
        s.hold_since = now_ms;
        return Action::none;
    }
    hold_time(s, now_ms);
    if (s.hold_for != hold_ms) return Action::none;
    s.hold = false;
#if defined(XYF_FRAME_LOG) // the bar is measured on a real OP-XY: its end must do nothing
    return Action::redraw;
#else
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (s.screen == Screen::bluetooth) return s.shift_held ? Action::redraw : Action::bluetooth_confirm;
#endif
    return s.screen == Screen::uninstall ? Action::uninstall : Action::redraw; // the caller starts it
#endif
}
uint32_t hold_due(const State& s) { return s.hold && s.hold_timed ? s.hold_since + hold_ms : 0; }
}}
