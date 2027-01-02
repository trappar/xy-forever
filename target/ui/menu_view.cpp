#include "ui/menu_view.hpp"
#include "../../native/text.hpp"
#include "platform/decimal.hpp"
#include "content/pack_plan.hpp"
#include "platform/hw.hpp"
#include "ui/frame.hpp"
#include "ui/pages.hpp"
#include "records/settings.hpp"
#include "records/store.hpp"
// The menu's pages (docs/guide/menu.md), each drawn whole from the state. One look: a selected row is outlined (knob 1's)
// or filled (knob 2's), amber is what the next boot changes, red what it deletes or what is wrong.
namespace xyf { namespace menu {
namespace {
using gfx::Color;
namespace tone = ui::tone;
namespace font = ui::font;
using font::body;
using font::small;
using font::tiny;
const int step = 23, first_y = 30, row_h = 22; // a list's rows
struct Text { // a text put together (cut at its room)
    char text[80];
    uint32_t n;
    Text() : n(0) { text[0] = 0; }
    __attribute__((noinline)) Text& add(const char* s) {
        while (s && *s && n + 1 < sizeof(text)) text[n++] = *s++;
        text[n] = 0;
        return *this;
    }
    Text& add(uint32_t v) {
        char digits[11];
        decimal_text(digits, v);
        return add(digits);
    }
};
uint32_t change_count(const State& s) { return s.changes ? changes::total(*s.changes) : 0u; }

// ---- the status box --------------------------------------------------------------------------------------------------
struct Said {
    const char* text; // 0: no box
    ui::Says kind;
};
const char* storage_text(uint32_t storage) {
    switch (storage) {
    case storage_repairing: return "Repairing storage, one moment.";
    case storage_retrying: return "Can't open storage, trying again.";
    default: return "Checking storage, one moment.";
    }
}
// What is wrong with the selected firmware, pack or mod, then with its page.
Said page_says(const State& s, char* room) {
    const Said nothing = {0, ui::says_wrong};
    if (s.screen == Screen::firmware) {
        uint32_t rows[max_bases];
        const uint32_t n = bases(s, rows);
        if (s.base_selected >= n || base_marked(s, rows[s.base_selected])) return nothing;
        const bool ready =
            s.catalog->items[rows[s.base_selected]].flags & (catalog::flag_usable | catalog::flag_content_missing);
        return {ready ? 0 :
                s.base_deletable >> rows[s.base_selected] & 1u ?
                        "Can't boot this firmware: delete it, then add it again." :
                        "Can't boot this firmware: add its .tfw again.", // (OP-XY 1.2.1: its .tfw replaces it)
                ui::says_wrong};
    }
    if (s.screen == Screen::content) {
        if (!s.pack_ready) return {"Reading the sound packs, one moment.", ui::says_busy};
        if (s.pack_note) return {s.pack_note, ui::says_wrong};
        const uint8_t f = s.pack_selected < s.pack_count ? s.pack_flags[s.pack_selected] : uint8_t(0);
        return {(f & pf_unavailable) && !(f & pf_marked) ? pack_unusable :
                s.pack_more                              ? "Too many packs: delete some to see the rest." :
                                                           0,
                ui::says_wrong};
    }
    if (s.screen == Screen::uninstall) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
        if (bluetooth_first(s) != Bluetooth::App::none) return nothing;
#endif
        const uint32_t at = s.uninstall_os;
        if (at < 2) return {"Checking the files to restore, one moment.", ui::says_busy};
        return {at == 6            ? "Some factory files may not be original." :
                at == 3 || at == 5 ? "OP-XY 1.2.1's files are missing or damaged." :
                                     0,
                at == 6 ? ui::says_info : ui::says_wrong};
    }
    const open_xy::Table* const t = s.mods;
    if (s.screen != Screen::mods) return nothing;
    if (!t) return {"Reading the mods, one moment.", ui::says_busy};
    const bool held = t->held && t->files;
    if (const open_xy::Row* const r = selected_mod(s))
        if (!open_xy::gone(*r) && (r->problem || !held))
            if (const char* const why = open_xy::problem(*t, t->list[s.mods_selected], open_xy::unchanged(*t), room))
                return {why, ui::says_wrong};
    if (held) return {open_xy::held_line(*t), ui::says_wrong};
    if (open_xy::fixed(*t)) return {mods_fixed_line(*t), ui::says_wrong};
    if (t->settings == open_xy::s_damaged) return {"Open-XY's settings are damaged: every mod is off.", ui::says_wrong};
    return {t->more ? "Too many mod files: some are not shown." : 0, ui::says_wrong};
}
ui::Says says(const char* line) { return informs(line) ? ui::says_info : waits(line) ? ui::says_busy : ui::says_wrong; }
// There is one box, so the nearest goes first: what must not be missed, storage, the answer to a press, what is wrong
// with the selection, the page, the next boot, then the cable and what a computer is doing. A passing line only reports what
// is over: it gives way to what a computer is doing.
Said said(const State& s, const char* line, const ui::Chrome* chrome, char* room) {
    const bool home = s.screen == Screen::main;
    const char* const activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    if (activity && chrome->alarm) return {activity, ui::says_wrong};
    if (line && (!*line || (line[0] == ' ' && !line[1]))) line = 0;
    if (s.storage == storage_unavailable)
        return {line && home ? line : "Storage not available: turn the OP-XY off and on.", ui::says_wrong};
    if (storage_waits(s.storage)) return {storage_text(s.storage), ui::says_busy};
    if (const char* const note = page_note(s)) return {note, says(note)};
    if (activity && s.passing == line) line = 0;
    if (home && line) return {line, s.line_runs ? ui::says_busy : s.passing == line ? ui::says_info : says(line)};
    if (home && s.packs_wait) return {storage_text(storage_checking), ui::says_busy};
    const Said page = page_says(s, room);
    if (page.text) return page;
    uint32_t rows[max_bases];
    if (home || s.screen == Screen::content || s.screen == Screen::changes ||
        (s.screen == Screen::firmware && bases(s, rows))) {
        if (home && s.continue_note) return {s.continue_note, ui::says_wrong};
        if (const char* const why = cannot_boot(s)) return {why, ui::says_wrong};
    }
    if (chrome && chrome->power) return {chrome->power, ui::says_wrong};
    return {activity, ui::says_busy};
}

// ---- the parts the pages share ---------------------------------------------------------------------------------------
// m1 back, m2 and m3 as given (0: none), m4 boot, boot once or resume; SHIFT held: only what it changes (all: m3's).
void labels(uint16_t* fb, const State& s, const char* two, Color two_c, const char* three, Color three_c,
            const char* all = 0) {
    const uint32_t once = once_entry(s);
    const bool wait = change_count(s) != 0,
               cant = s.undo_offer || (once != ~0u ? once_blocked(s, once) : cannot_boot(s) != 0);
    const Color boot = cant ? tone::dim : wait ? tone::amber : tone::fg;
    if (s.shift_held) {
        ui::label(fb, 2, all);
        if (applies(s)) ui::label(fb, 3, "apply", s.refusal_disk ? tone::dim : tone::amber);
        return;
    }
    ui::label(fb, 0, "back");
    ui::label(fb, 1, two, two_c);
    ui::label(fb, 2, three, three_c);
    if (resumes(s)) ui::label(fb, 3, "resume");
    else ui::label(fb, 3, once != ~0u ? "boot once" : "boot", boot);
}
// The first of n rows shown when k fit: it moves only as far as the selected one needs, a row from the edge while there
// are more.
enum List : uint32_t { list_firmware = 0, list_packs, list_mods, list_filters, list_changes, list_settings, lists };
uint32_t tops[lists] XYF_DATA = {};
// apart: how many of the n at the end are no rows of the list itself; its last row needs none of them in sight.
uint32_t top(List list, uint32_t n, uint32_t selected, uint32_t k, uint32_t apart = 0) {
    uint32_t t = tops[list];
    const uint32_t below = selected + 1 + apart == n ? selected + 1 : selected + 2;
    if (below > t + k) t = below - k;
    if (t + 1 > selected) t = selected ? selected - 1 : 0;
    const uint32_t last = n > k ? n - k : 0;
    return tops[list] = t < last ? t : last;
}
void rail(uint16_t* fb, int x, int y, int h, uint32_t n, uint32_t at, uint32_t k) {
    if (n <= k) return;
    int part = int(ui::scale(uint32_t(h), k, n));
    if (part < 10) part = 10;
    gfx::fill(fb, x, y, 2, h, tone::line);
    gfx::fill(fb, x, y + int(ui::scale(uint32_t(h - part), at, n - k)), 2, part, tone::grey);
}
int struck(uint16_t* fb, int x, int y, const char* text, int max, Color bg = gfx::black) {
    const int end = font::draw(fb, x, y, text, body, tone::red, bg, max);
    gfx::fill(fb, x - 2, y - 6, end - x + 4, 1, tone::red);
    return end;
}
// A row's state (its mark), its name, and a fact at the right (0: none).
// (absent: no file here; chip: the Bluetooth row's.)
enum Mark : uint32_t { off = 0, on, absent, chip, gone, bad, bad_on };
struct Row {
    const char* name;
    Mark mark;
    bool changes, pale; // the next boot changes it; its mark in grey
    const char* side;
    Color side_c;
    Row(const char* n, Mark m, bool c, bool p, const char* s) // (field by field: a brace list would call memset)
        : name(n), mark(m), changes(c), pale(p), side(s), side_c(tone::grey) {}
};
void draw_row(uint16_t* fb, const Row& r, int x, int y, int w, bool selected, bool fills, bool ring) {
    const Color c = r.mark >= gone   ? tone::red :
                    r.changes        ? tone::amber :
                    r.mark == absent ? tone::grey :
                                       tone::fg,
                bg = selected && fills ? tone::fill : gfx::black;
    if (selected) {
        if (fills) ui::round(fb, x, y, w, row_h, tone::fill);
        else ui::outline(fb, x, y, w, row_h, tone::fg);
    }
    const int at = r.mark == chip; // (its picture is larger)
    static const uint8_t shapes[7][2] = {
        {ui::shape_box, ui::shape_ring},     {ui::shape_box_on, ui::shape_ring_on},
        {ui::shape_ring, ui::shape_ring},    {ui::shape_bluetooth, ui::shape_bluetooth},
        {ui::shape_x, ui::shape_x},          {ui::shape_bad, ui::shape_bad_ring},
        {ui::shape_bad_on, ui::shape_bad_on}};
    ui::shape(fb, ui::Shape(shapes[r.mark][ring ? 1 : 0]), x + 7 - at, y + 4 - at,
              r.mark == absent                                             ? tone::dim :
              c == tone::fg && (r.mark == off || r.mark == chip || r.pale) ? tone::grey :
                                                                             c);
    const bool side = r.side && *r.side;
    const int side_width = side ? font::width(r.side, small) : 0, room = w - 40 - (side ? side_width + 12 : 0);
    if (r.mark == gone) struck(fb, x + 31, y + 17, r.name, room, bg);
    else font::draw(fb, x + 31, y + 17, r.name, body, c, bg, room);
    if (side) font::draw(fb, x + w - 9 - side_width, y + 16, r.side, small, r.side_c, bg);
}

// ---- the pages -------------------------------------------------------------------------------------------------------
// boxed, of a page: whether the status box takes its last row (1).
// Home: the logo, the sections with their values, amber where the next boot changes something. Dimmed while storage is
// not there.
void draw_home(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    const bool blank = storage_down(s), locked = blank && s.storage != storage_waiting;
    ui::home_head(fb, chrome, s.shift_held, locked);
    uint32_t rows[main_items];
    const uint32_t n = home_rows(s, rows), at = home_index(s, rows, n);
    for (uint32_t i = 0; i != n; ++i) {
        const uint32_t row = rows[i];
        const int y = 46 + int(i) * 30;
        const bool selected = i == at && !locked;
        static const uint8_t icons[main_items] = {ui::shape_firmware, ui::shape_packs, ui::shape_mods,
                                                  ui::shape_settings};
        if (selected) ui::outline(fb, 3, y, 158, 26, tone::fg);
        ui::shape(fb, ui::Shape(icons[row]), 11, y + 5, locked ? tone::dim : selected ? tone::fg : tone::grey);
        font::draw(fb, 37, y + 19, main_label(s, row), body, locked ? tone::dim : tone::fg);
        if (blank) continue;
        Color c = s.home_marks >> row & 1u ? tone::amber : selected ? tone::fg : tone::grey;
        char name[64], fitted[font::text_bytes];
        Text counted;
        const char* value = 0;
        uint32_t of = 0, are_on = 0;
        if (row == item_firmware) {
            uint32_t listed[max_bases];
            if (const catalog::Item* const f = next_startup(s))
                value = font::fit(fitted, firmware_name(name, sizeof(name), *f), body, 260);
            else if (s.catalog) {
                value = bases(s, listed) ? "choose one" : "none yet";
                c = tone::red;
            }
            if (value && selected) ui::round(fb, 171, y, font::width(value, body) + 14, 26, tone::fill);
        } else if (row == item_content && s.pack_failed) {
            value = "can't read";
            c = tone::red;
        } else if (row == item_content && s.pack_more) {
            value = "too many";
            c = tone::red;
        } else if (row == item_content && s.pack_ready && s.pack_flags) {
            for (uint32_t p = 0; p != s.pack_count; ++p) {
                of += s.pack_flags[p] & pf_marked ? 0u : 1u;
                are_on += s.pack_flags[p] & pf_on && !(s.pack_flags[p] & pf_marked) ? 1u : 0u;
            }
            value = s.pack_count ? "" : "none yet";
        } else if (row == item_mods && s.mods && !open_xy::fixed(*s.mods)) {
            of = open_xy::count(*s.mods);
            are_on = open_xy::count_on(*s.mods);
            value = s.mods->files ? "" : "none yet";
            if (s.mods->held && are_on) {
                value = "paused";
                c = tone::red;
            }
        }
        if (!value) continue;
        if (!*value) value = counted.add(are_on).add(" of ").add(of).add(" on").text;
        const bool filled = row == item_firmware && selected;
        font::draw(fb, 178, y + 19, value, body, c, filled ? tone::fill : gfx::black);
    }
    if (blank) return;
    const uint32_t count = change_count(s);
    const bool cant = cannot_boot(s) || s.undo_offer;
    if (s.shift_held) {
        if (applies(s)) ui::label(fb, 3, "apply", s.refusal_disk ? tone::dim : tone::amber);
        return;
    }
    if (count) ui::label(fb, 0, "review", tone::amber, count);
    if (s.undo_offer) ui::label(fb, 1, "undo");
    ui::label(fb, 3, "boot", cant ? tone::dim : count ? tone::amber : tone::fg);
}
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The Bluetooth chip under the list: its version, and the newer one until the page was opened.
__attribute__((cold)) void draw_bluetooth_row(uint16_t* fb, const State& s, int y, bool selected) {
    const Bluetooth& b = s.bluetooth;
    Text name, side;
    name.add("Bluetooth");
    // (No version without an application, nor one whose install did not finish: nobody saw it start.)
    const bool again = b.unfinished != Bluetooth::App::none;
    if (!again && b.now != Bluetooth::App::none) name.add(" ").add(xyf_core::ble::release(b.now).name);
    Row r(name.text, chip, false, false, side.text);
    if (again) {
        side.add("install it again");
        r.side_c = tone::red;
    } else if (!b.seen && b.now == Bluetooth::App::v101 && b.have[uint32_t(Bluetooth::App::v102)])
        side.add("1.0.2 is available");
    gfx::fill(fb, 3, y - 7, 472, 1, tone::line);
    draw_row(fb, r, 3, y, 472, selected, false, true);
}
#endif
// Firmware: a filled ring at the one the OP-XY starts, the image's size at the right.
void draw_firmware(uint16_t* fb, const State& s, uint32_t boxed, const ui::Chrome* chrome) {
    uint32_t rows[max_bases];
    const uint32_t n = bases(s, rows), k = 7 - boxed;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    const bool row = bluetooth_row(s), on_row = row && s.base_selected == n;
    const uint32_t more = row ? 2 : 0; // it takes the room of two
#else
    const bool row = false, on_row = false;
    const uint32_t more = 0;
#endif
    ui::head(fb, "firmware", 0, false, chrome, s.shift_held);
    if (!n && !row) {
        ui::empty_page(fb, ui::picture_firmware, "no firmware yet", "Add one on your computer at", ui::website,
                       boxed != 0);
        return labels(fb, s, 0, 0, 0, 0);
    }
    const catalog::Item *const next = next_startup(s), *was = 0; // was: what the last boot started, when it is listed
    for (uint32_t i = 0; i != n; ++i)
        if (rows[i] == s.catalog->default_index) was = &s.catalog->items[rows[i]];
    // The row comes once the list is drawn: the last firmware needs no room below it, so the list stays where it is.
    const uint32_t from = top(list_firmware, n + more, on_row ? n + 1 : s.base_selected, k, more);
    for (uint32_t i = from; i != n && i != from + k; ++i) {
        const catalog::Item& b = s.catalog->items[rows[i]];
        const bool install = (b.flags & catalog::flag_pending) != 0;
        char name[64], size[16];
        size[0] = 0;
        if (b.image_kib) xyf::size_text(size, b.image_kib);
        Row r(firmware_name(name, sizeof(name), b),
              base_marked(s, rows[i])                                             ? gone :
              !(b.flags & (catalog::flag_usable | catalog::flag_content_missing)) ? bad :
              &b == next                                                          ? on :
                                                                                    off,
              install || (&b == next && was && was != next), false, size);
        if (install && r.mark != gone) {
            r.side_c = tone::amber;
            r.side = "installs at the next boot";
        }
        draw_row(fb, r, 3, first_y + int(i - from) * step, 472, i == s.base_selected, false, true);
    }
    rail(fb, 477, 31, int(k) * step - 3, n + more, from, k);
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (row && n + 2 <= from + k) draw_bluetooth_row(fb, s, first_y + int(n - from) * step + 12, on_row);
#endif
    if (on_row || !n) return labels(fb, s, 0, 0, on_row ? "open" : 0, tone::fg);
    const uint32_t entry = rows[s.base_selected < n ? s.base_selected : 0];
    const catalog::Item& b = s.catalog->items[entry];
    const bool marked = base_marked(s, entry), kept = !marked && !(s.base_deletable >> entry & 1u);
    labels(fb, s, marked ? "undo" : "delete",
           marked ? tone::fg :
           kept   ? tone::dim :
                    tone::red,
           "make startup",
           marked || &b == next || !(b.flags & (catalog::flag_usable | catalog::flag_content_missing)) ? tone::dim :
                                                                                                         tone::fg);
}
// m2 and m3 on the lists of what is on or off.
void switch_labels(uint16_t* fb, const State& s, bool marked, bool is_on, bool can, bool deletes, const char* all) {
    labels(fb, s,
           !deletes ? 0 :
           marked   ? "undo" :
                      "delete",
           marked ? tone::fg : tone::red, is_on ? "turn off" : "turn on", can && !marked ? tone::fg : tone::dim, all);
}
// The sound packs: a check where one is on, its size at the right; the disk free after the next boot in the top bar.
void draw_content(uint16_t* fb, const State& s, uint32_t boxed, const ui::Chrome* chrome) {
    const uint32_t n = s.pack_ready && s.pack_flags ? s.pack_count : 0, k = 7 - boxed;
    ui::head(fb, "sound packs", s.disk_text, s.disk_short, chrome, s.shift_held);
    if (!n) {
        if (s.pack_ready && !s.pack_failed)
            ui::empty_page(fb, ui::picture_packs, "no sound packs yet", "Add them on your computer at", ui::website,
                           boxed != 0);
        return labels(fb, s, 0, 0, 0, 0);
    }
    const uint32_t from = top(list_packs, n, s.pack_selected, k);
    bool all = true; // every pack that can be on is: SHIFT + m3 turns them off
    for (uint32_t i = 0; i != n; ++i) {
        const uint8_t f = s.pack_flags[i];
        if (!(f & (pf_on | pf_unavailable | pf_marked))) all = false;
        if (i < from || i >= from + k) continue;
        char size[16];
        size[0] = 0;
        if (s.pack_kib && s.pack_kib[i]) xyf::size_text(size, s.pack_kib[i]);
        const Row r(s.pack_names[i],
                    f & pf_marked      ? gone :
                    f & pf_unavailable ? (f & pf_on ? bad_on : bad) :
                    f & pf_on          ? on :
                                         off,
                    (f & pf_changes) != 0, false, size);
        draw_row(fb, r, 3, first_y + int(i - from) * step, 472, i == s.pack_selected, false, false);
    }
    rail(fb, 477, 31, int(k) * step - 3, n, from, k);
    const uint8_t f = s.pack_flags[s.pack_selected < n ? s.pack_selected : 0];
    switch_labels(fb, s, (f & pf_marked) != 0, (f & pf_on) != 0, (f & pf_on) || !(f & pf_unavailable), true,
                  all ? "all off" : "all on");
}
// Mods: knob 1's filters, knob 2's list of what the chosen one shows, and the selected mod's facts.
void draw_mods(uint16_t* fb, const State& s, uint32_t boxed, const ui::Chrome* chrome) {
    const open_xy::Table* const t = s.mods;
    const uint32_t k = 7 - boxed;
    const char* const about = selected_about(s);
    const char* const guide = selected_guide(s);
    if (guide && s.guide_open) {
        ui::head(fb, selected_mod(s)->name, "guide", false, chrome, s.shift_held);
        font::paragraph(fb, 10, 52, guide, 460, 9u - 2 * boxed, tone::fg);
        return labels(fb, s, 0, 0, 0, 0);
    }
    Text detail;
    if (t && t->files) detail.add(open_xy::count_on(*t)).add(" of ").add(open_xy::count(*t)).add(" on");
    ui::head(fb, "mods", detail.text, false, chrome, s.shift_held);
    if (!t || !t->files) {
        if (t) ui::empty_page(fb, ui::picture_mods, "no mods yet", "Install them from", ui::mods_website, boxed != 0);
        return labels(fb, s, 0, 0, 0, 0);
    }
    const int h = int(k) * step - 3;
    uint32_t from = top(list_filters, open_xy::filters, t->filter, k);
    for (uint32_t i = from; i != open_xy::filters && i != from + k; ++i) {
        const int y = first_y + int(i - from) * step;
        if (i == t->filter) ui::outline(fb, 3, y, 108, row_h, tone::fg);
        font::draw(fb, 9, y + 17, open_xy::filter_names[i], body, tone::fg);
    }
    rail(fb, 114, 31, h, open_xy::filters, from, k);
    gfx::fill(fb, 307, 31, 2, h, tone::line);
    const open_xy::Row* const mod = selected_mod(s);
    if (!mod) {
        font::draw(fb, 128, 47, "no mods here", body, tone::grey);
        return labels(fb, s, 0, 0, 0, 0);
    }
    const bool same = open_xy::unchanged(*t), loads = loads_mods(next_startup(s), t);
    from = top(list_mods, t->shown, s.mods_selected, k);
    for (uint32_t i = from; i != t->shown && i != from + k; ++i) {
        const open_xy::Row& m = t->rows[t->list[i]];
        char why[open_xy::problem_bytes];
        const bool is_on = open_xy::on(m);
        const bool deleted = open_xy::gone(m),
                   wrong = m.problem || (!t->held && open_xy::problem(*t, t->list[i], same, why));
        const Row r(m.name,
                    deleted ? gone :
                    wrong   ? (is_on ? bad_on : bad) :
                    is_on   ? on :
                              off,
                    loads && open_xy::edited(m), t->held, 0);
        draw_row(fb, r, 120, first_y + int(i - from) * step, 182, i == s.mods_selected, true, false);
    }
    rail(fb, 307, 31, h, t->shown, from, k);
    // the third column
    char size[16];
    xyf::size_text(size, packs::kib(mod->size));
    Text facts, whole;
    facts.add(mod->kind);
    if (open_xy::has_version(*mod)) {
        if (facts.n) facts.add(" ").add(ui::middle_dot).add(" ");
        facts.add(mod->version);
    }
    whole.add(facts.text);
    if (whole.n) whole.add(" ").add(ui::middle_dot).add(" ");
    const bool two = font::width(whole.add(size).text, tiny) > 158;
    font::draw(fb, 315, 43, two ? facts.text : whole.text, tiny, tone::grey, gfx::black, 158);
    if (two) font::draw(fb, 315, 57, size, tiny, tone::grey);
    // Leave the guide prompt at the foot of the third column, above any status box.
    const uint32_t lines = guide ? 7u - boxed : 9u - 2 * boxed;
    font::paragraph(fb, 315, two ? 76 : 62, about, 157, lines - (two ? 1u : 0u), tone::fg);
    if (guide) {
        const int y = boxed ? 163 : 185;
        gfx::fill(fb, 315, y - 16, 157, 1, tone::line);
        font::draw(fb, 315, y, "push knob 3 for guide", small, tone::fg);
    }
    const AllMods all = all_mods(s);
    switch_labels(fb, s, open_xy::gone(*mod), open_xy::on(*mod),
                  !open_xy::fixed(*t) && (open_xy::on(*mod) || !mod->problem), !open_xy::fixed(*t),
                  all == AllMods::on  ? "all on" :
                  all == AllMods::off ? "all off" :
                                        0);
}
// Review: every change the next boot makes, from what is to what will be. It stays open once the last one is undone.
void draw_changes(uint16_t* fb, const State& s, uint32_t boxed, const ui::Chrome* chrome) {
    const uint32_t n = s.changes ? s.changes->count : 0, k = 6 - boxed, total = change_count(s);
    Text detail;
    if (n) detail.add(total).add(total == 1 ? " change" : " changes");
    ui::head(fb, "review", detail.text, false, chrome, s.shift_held);
    if (!n) ui::empty_page(fb, ui::picture_same, "nothing changes at the next boot", 0, 0, boxed);
    const uint32_t from = top(list_changes, n, s.changes_selected, k);
    for (uint32_t i = from; i < n && i != from + k; ++i) {
        const changes::Row& c = s.changes->rows[i];
        const int y = 31 + int(i - from) * 26, base = y + 18, right = 465;
        if (i == s.changes_selected) ui::outline(fb, 3, y, 472, 24, tone::fg);
        const bool startup = c.kind == changes::k_startup;
        ui::shape(fb,
                  c.kind == changes::k_mod || c.kind == changes::k_mod_delete ? ui::shape_mods :
                  c.kind == changes::k_pack || c.kind == changes::k_delete    ? ui::shape_packs :
                  c.kind == changes::k_setup                                  ? ui::shape_settings :
                                                                                ui::shape_firmware,
                  12, y + 4, tone::grey);
        const char* const name = startup ? "startup" : changes::title(c);
        if (c.kind == changes::k_delete || c.kind == changes::k_base_delete || c.kind == changes::k_mod_delete) {
            struck(fb, 40, base, name, 350);
            font::right(fb, right, base, "delete", body, tone::red);
            continue;
        }
        if (c.kind == changes::k_setup || c.kind == changes::k_base_import) {
            font::draw(fb, 40, base, name, body, tone::fg, gfx::black, 350);
            font::right(fb, right, base, changes::value(c), body, tone::amber);
            continue;
        }
        char was[64];
        const char* const before = !startup     ? (c.on ? "off" : "on") :
                                   s.change_was ? firmware_name(was, sizeof(was), *s.change_was) :
                                                  "none";
        int x = font::right(fb, right, base, change_value(s, c), body, tone::amber, gfx::black, 175) - 22;
        ui::shape(fb, ui::shape_arrow, x - 1, base - 11, tone::grey);
        const int room = startup ? x - 60 - font::width(name, body) : 130; // (a firmware's name can be long)
        x = font::right(fb, x - 8, base, before, body, tone::grey, gfx::black, room);
        font::draw(fb, 40, base, name, body, tone::fg, gfx::black, x - 52);
    }
    rail(fb, 477, 31, int(k) * 26 - 3, n, from, k);
    const bool fixed = s.changes_selected < n && !changes::keep(s.changes->rows[s.changes_selected]);
    labels(fb, s, n ? "undo" : 0, fixed ? tone::dim : tone::fg, n ? "undo all" : 0, tone::fg);
}
// Settings: knob 1's rows, knob 2's value beside them, and in a column of its own what the selected value does.
void draw_settings(uint16_t* fb, const State& s, uint32_t boxed, const ui::Chrome* chrome) {
    namespace st = settings;
    ui::head(fb, "settings", 0, false, chrome, s.shift_held);
    const uint32_t at = s.settings_selected, k = 7 - boxed, from = top(list_settings, st::page_rows, at, k);
    for (uint32_t i = from; i != st::page_rows && i != from + k; ++i) {
        const int y = first_y + int(i - from) * step;
        const bool selected = i == at;
        if (selected) ui::outline(fb, 3, y, 166, row_h, tone::fg);
        const int end =
            font::draw(fb, 9, y + 17, st::row_names[i], body, i == st::row_uninstall ? tone::red : tone::fg);
        if (i >= st::rows) {
            ui::shape(fb, ui::shape_chevron, end + 8, y + 6, selected ? tone::fg : tone::grey);
            continue;
        }
        const char* const value = st::option_text(i, setting_value(s, i));
        if (selected) ui::round(fb, 176, y, font::width(value, body) + 14, row_h, tone::fill);
        font::draw(fb, 183, y + 17, value, body, selected ? tone::fg : tone::grey, selected ? tone::fill : gfx::black);
    }
    const int h = int(k) * step - 3;
    gfx::fill(fb, 307, 31, 2, h, tone::line);
    rail(fb, 307, 31, h, st::page_rows, from, k);
    const uint32_t value = setting_value(s, at);
    font::paragraph(fb, 315, first_y + 17, st::effect(at, value), 157, k, tone::fg, body);
    labels(fb, s, 0, 0,
           at >= st::rows     ? "open" :
           !st::is_switch(at) ? "change" :
           value              ? "turn off" :
                                "turn on",
           tone::fg);
}
void draw_about(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    ui::head(fb, "about", 0, false, chrome, s.shift_held);
    ui::big_logo(fb, 62);
    Text version;
    if (chrome && chrome->version) version.add("version ").add(chrome->version + (chrome->version[0] == 'v' ? 1 : 0));
    font::middle(fb, 240, 134, version.text, body, tone::fg);
    if (chrome && chrome->image) font::middle(fb, 240, 157, chrome->image, small, tone::grey);
    labels(fb, s, 0, 0, 0, 0);
}
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The versions: a filled ring at the chip's own, and where each one comes from.
__attribute__((cold)) void draw_versions(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
    const Bluetooth& b = s.bluetooth;
    ui::head(fb, "bluetooth", 0, false, chrome, s.shift_held);
    for (uint32_t i = 0; i != 2; ++i) {
        const Bluetooth::App app = bluetooth_version(i);
        const xyf_core::ble::Release& r = xyf_core::ble::release(app);
        const bool now = app == b.now, none = !now && !b.have[uint32_t(app)];
        const int y = first_y + int(i) * step;
        Text side;
        if (now) side.add("installed");
        else if (none) side.add("Add ").add(r.os).add(" on the website.");
        else side.add("from ").add(r.os);
        draw_row(fb,
                 Row(r.name,
                     now  ? on :
                     none ? absent :
                            off,
                     false, false, side.text),
                 3, y, 472, i == b.selected, false, true);
    }
    labels(fb, s, 0, 0, "install", bluetooth_installs(s, bluetooth_version(b.selected)) ? tone::fg : tone::dim);
}
// One version's install, one page from the hold to the end: the picture, the title, the line and the bar stay where they
// are. The waves move only while the page waits for a hold: nothing but the bar is drawn while the chip is written.
// first: Uninstall's step before it, in the same places, while the chip has another version than a stock OP-XY with
// OP-XY 1.2.1.
__attribute__((cold)) void draw_bluetooth(uint16_t* fb, const State& s, Bluetooth::App first,
                                          const ui::Chrome* chrome) {
    const Bluetooth& b = s.bluetooth;
    const bool step = first != Bluetooth::App::none, again = b.unfinished != Bluetooth::App::none,
               ready = !step && b.phase == Bluetooth::ready, runs = !step && b.phase == Bluetooth::runs,
               before = ready || (!step && b.phase == Bluetooth::looks), can = bluetooth_installs(s, first);
    const xyf_core::ble::Release& r = xyf_core::ble::release(step ? first : b.target);
    const char *what = b.title, *line = b.line, *more = 0;
    ui::Picture picture = ui::picture_radio_still;
    Text title, text;
    if (step || before || runs) {
        what = runs ? "Installing Bluetooth " : "Install Bluetooth ";
        more = b.cable ? "Keep the USB cable connected." : "Keep your OP-XY on.";
        line = runs ? "" : again ? "Install it again before you boot. " : "This takes about 15 seconds. ";
        if (before) picture = ready ? ui::picture_radio : ui::picture_radio_first;
    }
    if (again && (step || before)) what = "The Bluetooth installation did not finish";
    title.add(what);
    if (step || before || runs) {
        if (runs || !again) title.add(r.name).add(step ? " first" : 0);
    } else if (b.phase == Bluetooth::done && b.uninstalls) line = "You can uninstall XY Forever now.";
    if (again && !runs) picture = ui::picture_radio_wrong;
    Color line_c = tone::grey;
    if (before && b.low) {
        line = "Connect USB power, or charge the battery to more than 50%.";
        more = 0;
        line_c = tone::red;
    }
    if (step && again) {
        line = "Install it again before you uninstall.";
        more = 0;
    } else if (step) {
        text.add(can ? "Stock " : "To get it, add ");
        line = r.os;
        more = can ? " has this version." : " on the website.";
    }
    ui::head(fb, step ? "uninstall" : "bluetooth", 0, false, chrome, s.shift_held);
    ui::picture(fb, picture, 32);
    font::middle(fb, 240, 140, title.text, body, tone::fg, gfx::black, 464);
    font::middle(fb, 240, 161, text.add(line).add(more).text, small, line_c, gfx::black, 464);
    if (s.hold || runs) {
        ui::Hold h = {};
        draw_hold(fb, s, h);
    }
    if (runs || s.shift_held) return; // no button does anything then
    const bool done = !step && b.phase == Bluetooth::done;
    ui::label(fb, 0, "back");
    if (!done)
        ui::label(fb, 1,
                  step   ? "continue" :
                  before ? "hold to install" :
                           "check again",
                  (step ? can : !before || (ready && b.powered)) ? tone::fg : tone::dim);
    if (done || (again && !step)) ui::label(fb, 3, "boot", again ? tone::dim : tone::fg);
}
#endif
// the OS the uninstall restores, as its own check found it (State::uninstall_os); not known: as the library's
// entries say, OS 1.2.1 when the library has it (or no previous entry either: upgrade/'s copy may still be there), else
// the previous entry ("Open-XY 0.0.8").
const char* restores_text(char* out, uint32_t bytes, const State& s) {
    if (s.uninstall_os == 1) return "...";
    if (s.uninstall_os == 2 || s.uninstall_os == 6) return "OP-XY 1.2.1";
    const catalog::Item *previous = 0, *upgrade = 0;
    bool stock = false;
    for (uint32_t i = 0; s.catalog && i != s.catalog->count; ++i) {
        const catalog::Item& item = s.catalog->items[i];
        stock = stock || (item.kind == store::kind_official && store::is_121(item.version));
        if (xyf_core::text::same(item.id, "previous")) previous = &item;
        if (xyf_core::text::same(item.id, "upgrade")) upgrade = &item;
    }
    if (s.uninstall_os == 5) return upgrade ? firmware_name(out, bytes, *upgrade) : "OS in the upgrade folder";
    if (s.uninstall_os == 3) return previous ? firmware_name(out, bytes, *previous) : "OS before XY Forever";
    return previous && !stock ? firmware_name(out, bytes, *previous) : "OP-XY 1.2.1";
}
// Uninstall: what stays (first the OS it goes back to) and what goes; m2 held uninstalls. When it can't: only what is
// wrong and what to do. Until the OS is known, its row says "..." and the lists are a full restore's, the usual ones.
void draw_uninstall(uint16_t* fb, const State& s, const ui::Chrome* chrome) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    const Bluetooth::App first = bluetooth_first(s);
    if (first != Bluetooth::App::none) return draw_bluetooth(fb, s, first, chrome);
#endif
    const uint32_t at = s.uninstall_os;
    if (at == 4 || at == 7 || at == 8) {
        ui::head(fb, "uninstall", 0, false, chrome, s.shift_held);
        if (at != 7)
            ui::message(fb, ui::picture_wrong, "can't uninstall yet",
                        at == 8 ? "OP-XY 1.2.1's factory files are missing." : "There is no OS to restore.",
                        at == 8 ? "Add its .tfw at" : "Add OP-XY 1.2.1's .tfw at", ui::website);
        else
            ui::message(fb, ui::picture_wrong, "can't uninstall yet",
                        s.uninstall_why ? s.uninstall_why : "Can't check the files to restore.",
                        s.uninstall_why ? s.uninstall_next : "Open this page again to check again.");
        ui::label(fb, 0, "back");
        return;
    }
    char os[96];
    ui::head(fb, "uninstall", 0, false, chrome, s.shift_held);
    const bool full = at <= 2, other = at == 3 || at == 5;
    const char* const keeps[3] = {restores_text(os, sizeof(os), s), "projects", "packs that are on"};
    const char* const loses[5] = {ui::product_name, "other firmware", other ? "parked workspaces" : "mods",
                                  "packs that are off",
                                  full  ? "OS logs, dev menu" :
                                  other ? 0 :
                                          "OS logs"};
    font::draw(fb, 9, 47, "you keep", small, tone::grey);
    font::draw(fb, 249, 47, "you lose", small, tone::grey);
    for (int i = 0; i != 5; ++i) {
        const int y = 70 + i * step;
        if (i < 3) {
            ui::shape(fb, ui::shape_check, 9, y - 13, tone::fg);
            font::draw(fb, 33, y, keeps[i], body, tone::fg, gfx::black, 205);
        }
        if (!loses[i]) continue;
        ui::shape(fb, ui::shape_x, 249, y - 13, tone::red);
        font::draw(fb, 273, y, loses[i], body, tone::fg);
    }
    if (s.hold) {
        ui::Hold h;
        h.on = 0;
        draw_hold(fb, s, h);
    }
    if (!s.shift_held) ui::label(fb, 0, "back");
    if (s.can_uninstall() && !s.shift_held) ui::label(fb, 1, "uninstall", tone::red);
}
}

const char* uninstall_restores(char* out, uint32_t bytes, const State& s) { return restores_text(out, bytes, s); }
const char* status_line(const State& s, const char* status, const ui::Chrome* chrome, char* room) {
    return said(s, status, chrome, room).text;
}
gfx::Span draw_hold(uint16_t* fb, const State& s, ui::Hold& h) {
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    if (bluetooth_runs(s)) { // the same bar: how far the install is. Its text changes with it, so it is drawn whole
        const uint16_t shown = uint16_t(s.bluetooth.percent + 2u);
        if (h.on == shown) return gfx::nothing;
        h.on = 0;
        Text percent;
        const gfx::Span span =
            ui::hold_bar(fb, percent.add(s.bluetooth.percent).add("%").text, s.bluetooth.percent, 100, h, tone::band);
        h.on = shown;
        return span;
    }
    if (s.screen == Screen::bluetooth) return ui::hold_bar(fb, "keep holding", s.hold_for, hold_ms, h, tone::band);
#endif
    return ui::hold_bar(fb, "uninstall XY Forever? keep holding", s.hold_for, hold_ms, h);
}
void draw(uint16_t* fb, const State& s, const char* status, const ui::Chrome* chrome) {
    char room[open_xy::problem_bytes];
    const Said now = said(s, status, chrome, room);
    const uint32_t check = s.uninstall_os;
    const bool alarm = chrome && chrome->alarm && chrome->activity;
    const uint32_t boxed = now.text && !s.hold &&
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
                           !bluetooth_runs(s) && // (its bar is there)
#endif
                           (alarm || s.screen != Screen::uninstall || (check != 4 && check != 7 && check != 8));
    ui::page_start(fb);
    switch (s.screen) {
    case Screen::main: draw_home(fb, s, chrome); break;
    case Screen::settings: draw_settings(fb, s, boxed, chrome); break;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
    case Screen::bluetooth: draw_bluetooth(fb, s, Bluetooth::App::none, chrome); break;
    case Screen::versions: draw_versions(fb, s, chrome); break;
#endif
    case Screen::about: draw_about(fb, s, chrome); break;
    case Screen::uninstall: draw_uninstall(fb, s, chrome); break;
    case Screen::content: draw_content(fb, s, boxed, chrome); break;
    case Screen::mods: draw_mods(fb, s, boxed, chrome); break;
    case Screen::changes: draw_changes(fb, s, boxed, chrome); break;
    case Screen::firmware: draw_firmware(fb, s, boxed, chrome); break;
    }
    if (boxed) ui::notice(fb, now.text, now.kind);
}
}}
