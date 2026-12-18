#include "xyf_mods_view.hpp"
#include "ui_gfx.hpp"
#include "ui_frame.hpp"
#include "ui_pages.hpp"
#include "xyf_step_times.hpp"
namespace xyf { namespace mods {
namespace {
using namespace gfx;
// The progress screen (#418, the "E · Dots" design: one layout for every plan, the uninstall's too): the frame's
// header (what runs; "step n of N" right when the plan has more than one step), a grid of dots for the whole plan
// (plan_bar: the dots before its position lit, the one at it orange and blinking, so a frozen screen shows), under it
// at the right the step's count ("120 of 400", "1.4 of 2.7 MiB"; "0 of ..." until its total is known), at the left
// the bottom line (a note: "stopping", else the USB activity), m1 "stop", the USB marks at the bottom right (where
// m4's label would be).
const int dots_x = 23, dots_y = 44, dot_pitch = 11, dots_across = 40, dots = 400, count_y = 180, line_x = 23,
          right_x = 458, marks_y = 199;
void put(char*& at, const char* end, const char* s) {
    while (*s && at < end) *at++ = *s++;
}
void put_number(char*& at, const char* end, uint32_t v) {
    char d[12];
    decimal(d, v);
    put(at, end, d);
}
// v with a space between thousands ("1 644"), as the prototype's budget.
void put_grouped(char*& at, const char* end, uint32_t v) {
    char d[12];
    const uint32_t n = decimal(d, v);
    for (uint32_t i = 0; i != n && at < end; ++i) {
        if (i && (n - i == 3 || n - i == 6 || n - i == 9) && at + 1 < end) *at++ = ' ';
        *at++ = d[i];
    }
}
// #418: bytes in MiB, tenths when the total is under 10 MiB (up: the total, else down).
void put_mib(char*& at, const char* end, uint32_t bytes, bool tenths, bool up) {
    const uint32_t mib = 1u << 20;
    if (!tenths) return put_grouped(at, end, (bytes >> 20) + (up && (bytes & (mib - 1u)) ? 1u : 0u));
    uint32_t t = ui::scale(10, bytes, mib);
    if (up && ui::scale(mib, t, 10) < bytes) ++t;
    uint32_t whole = 0;
    while (t >= 10) t -= 10, ++whole;
    put_number(at, end, whole);
    if (at < end) *at++ = '.';
    put_number(at, end, t);
}
// Text as one word (FNV-1a), to tell what the framebuffer holds from what a frame would draw.
uint32_t sum(uint32_t h, const char* t) {
    for (uint32_t i = 0; t && t[i] && i != 96; ++i) h = (h ^ uint8_t(t[i])) * 16777619u;
    return (h ^ 0xffu) * 16777619u;
}
void step_text(char* out, uint32_t bytes, uint32_t now, uint32_t steps) { // "step n of N" (one step: "")
    char* at = out;
    const char* end = out + bytes - 1;
    if (steps > 1 && now) {
        put(at, end, "step ");
        put_number(at, end, now);
        put(at, end, " of ");
        put_number(at, end, steps);
    }
    *at = 0;
}
struct Texts {
    char title[48], step[24], count[32];
    const char* line; // the bottom line
    bool stop;
};
void texts(const Progress& p, Texts& x) {
    if (p.save || p.steps || p.reading || p.mb) // what runs: the plan's step, else the sequence
        ui::lower_first(x.title, sizeof(x.title), p.title ? p.title : p.head ? p.head : "applying changes");
    else { // a build alone (the Mods page's)
        char* at = x.title;
        put(at, x.title + sizeof(x.title) - 1, "building ");
        put(at, x.title + sizeof(x.title) - 1, p.job_name);
        *at = 0;
    }
    step_text(x.step, sizeof(x.step), p.plan_now, p.plan_steps);
    count_text(p, x.count, sizeof(x.count));
    // #291: STOP (or m1) stops the running step and the next start goes on from there; in a step that goes on to the
    // end, the plan finishes first (stop_later's note)
    x.line = p.note[0] ? p.note : p.cancel ? "stopping" : 0;
    x.stop = !p.cancel && !p.fixed;
}
// Dot i of the grid (row by row, 40 across), round (6 x 6 px, its corners cut), in c.
void draw_dot(uint16_t* fb, uint32_t i, Color c) {
    uint32_t row = 0;
    while (i >= uint32_t(dots_across)) i -= dots_across, ++row; // (no division: B links no libgcc)
    ui::dot(fb, dots_x + int(i) * dot_pitch, dots_y + int(row) * dot_pitch, c);
}
// Dot i's colour with the plan's position at at (0..dots) and the blink's phase.
Color dot_tone(uint32_t i, uint32_t at, uint32_t blink) {
    return i < at ? ui::tone::fg : i > at ? ui::tone::dark : blink ? ui::tone::dim_accent : ui::tone::accent;
}
void building(uint16_t* fb, const Progress& p, const ui::Chrome* chrome, Frame& f) {
    Texts x;
    texts(p, x);
    const uint32_t usb = (chrome && chrome->usb ? 1u : 0u) | (chrome && chrome->mtp ? 2u : 0u) |
                         (chrome && chrome->hollow ? 4u : 0u) |
                         (chrome && chrome->mtp_hollow ? 8u : 0u); // 188: both marks
    const char* activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    const uint32_t head = sum(sum(sum(sum(usb, x.title), x.step), x.line), activity) ^ (x.stop ? 1u : 0u);
    const uint32_t detail = sum(0, x.count);
    const uint32_t at = ui::scale(uint32_t(dots), plan_bar(p), bar_full);
    if (!f.drawn || f.job != p.job || f.title != head || f.done != at) f.moved = p.ms; // lit when it moves, then blinks
    const uint32_t blink = p.ms > f.moved ? ((p.ms - f.moved) >> 9) & 1u : 0u; // about every 0.5 s
    if (!f.drawn || f.job != p.job || f.title != head) {
        ui::Frame frame; // field by field: no memset in the cold build
        frame.title = x.title;
        frame.detail = x.step;
        frame.meter_used = frame.meter_total = 0;
        frame.detail_bad = frame.shift = false;
        frame.columns = 0;
        frame.column_count = 0;
        frame.empty = frame.foot = 0;
        frame.line = 0;
        frame.labels[0] = x.stop ? "stop" : "";
        frame.labels[1] = frame.labels[2] = frame.labels[3] = "";
        frame.lit = 1;
        // #418: the marks and the activity in this screen's own places (the heading's right is the step's): the
        // marks bottom right, in the keys' row (no m4 here), the activity as the bottom line when there is no note
        ui::Chrome bare = {0, false, 0, false, 0, false, false};
        if (chrome) bare.version = chrome->version, bare.image = chrome->image;
        frame.chrome = chrome ? &bare : 0;
        frame.list_keep = 0;
        ui::draw_frame(fb, frame);
        fill(fb, 0, 26, width, 1, black); // (no divider)
        for (uint32_t i = 0; i != uint32_t(dots); ++i) draw_dot(fb, i, dot_tone(i, at, blink));
        if (const char* line = x.line ? x.line : activity) {
            char said[80];
            ui::font::draw(fb, line_x, count_y, ui::plain(said, sizeof(said), line), ui::font::small, ui::tone::accent,
                           black, right_x - line_x - 130);
        }
        if (usb) ui::usb_mark(fb, right_x, marks_y, (usb & 1u) != 0, (usb & 2u) != 0, (usb & 4u) != 0, (usb & 8u) != 0);
        f.drawn = 1;
        f.job = p.job;
        f.title = head;
        f.step = ~detail;
        f.done = at;
        f.blink = blink;
    }
    if (f.done != at) { // only the dots between the old position and the new one (both included)
        const uint32_t from = f.done < at ? f.done : at, to = f.done < at ? at : f.done;
        for (uint32_t i = from; i <= to && i != uint32_t(dots); ++i) draw_dot(fb, i, dot_tone(i, at, blink));
        f.done = at;
        f.blink = blink;
    }
    if (f.blink != blink) { // the blink: the one dot
        if (at != uint32_t(dots)) draw_dot(fb, at, dot_tone(at, at, blink));
        f.blink = blink;
    }
    if (f.step != detail) { // the count, over its own background: its done in white, the rest grey
        const int w = ui::font::width(x.count, ui::font::small);
        fill(fb, right_x - 130, count_y - 13, 130, 17, black);
        uint32_t split = 0;
        while (x.count[split] && x.count[split] != ' ') ++split;
        const char rest = x.count[split];
        x.count[split] = 0;
        const int end = ui::font::draw(fb, right_x - w, count_y, x.count, ui::font::small, ui::tone::fg, black);
        x.count[split] = rest;
        ui::font::draw(fb, end, count_y, x.count + split, ui::font::small, ui::tone::label, black);
        f.step = detail;
    }
}
}

const char* count_text(const Progress& p, char* out, uint32_t bytes) {
    char* at = out;
    const char* end = out + bytes - 1;
    if (measure(p) == measure_count && !p.job_total) { // its total not known yet: the count waits for it
        if (p.counted || p.mb || p.reading) put(at, end, "0 of \x7f");
    } else if (measure(p) == measure_count) {
        const bool mib = p.reading || p.mb, tenths = p.job_total < (10u << 20);
        const uint32_t done = p.job_done < p.job_total ? p.job_done : p.job_total;
        if (mib) put_mib(at, end, done, tenths, false);
        else put_grouped(at, end, done);
        put(at, end, " of ");
        if (mib) put_mib(at, end, p.job_total, tenths, true);
        else put_grouped(at, end, p.job_total);
        if (mib) put(at, end, " MiB");
    }
    *at = 0;
    return out;
}

void draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Frame& frame) {
    building(fb, progress, chrome, frame);
}

void uninstall_progress(Progress& p, const char* line, uint32_t step, uint32_t steps, uint32_t part, uint32_t parts,
                        uint32_t done, uint32_t total, uint32_t unit, uint32_t ms) {
    using ui::scale;
    if (p.plan_now != step) p.bar = 0; // each step's own bar
    const uint32_t width = scale(bar_full, 1, parts);
    const uint32_t bar = scale(bar_full, part, parts) + // a part with nothing to count: the bar holds
                         (part >= parts || !total ? 0u : scale(width, done < total ? done : total, total));
    if (bar > p.bar) p.bar = bar < bar_full ? bar : bar_full;
    p.job = 0x30000u;
    p.head = "uninstalling XY Forever";
    p.title = line;
    p.plan_now = step;
    p.plan_steps = steps;
    if (steps == 5) { // #418: each step's share its expected time's
        p.plan_before = step_times::before(step_times::uninstall_ms, step - 1, 5);
        p.plan_weight = step_times::uninstall_ms[step - 1 < 5 ? step - 1 : 4];
        p.plan_total = step_times::before(step_times::uninstall_ms, 5, 5);
    }
    p.steps = 1; // the label is the line
    p.job_done = done;
    p.job_total = unit ? total : 0;
    p.counted = unit ? 1u : 0u;
    p.mb = unit == 2 ? 1u : 0u;
    p.fixed = 1;
    p.ms = ms;
}

const char* bottom_line(const Page& p) {
    if (p.line != line_none && p.text[0]) return p.text;
    return p.view == View::list && !(p.detail && p.selected < p.count) ? save_refusal(p) : 0;
}

// #187: in the redesigned frame (ui_frame). Mods: kind . mod . on/off, the RAM budget right-aligned in the header (or
// "safe mode"); a kind's page: mod . on/off; a mod's page: its facts as one list (on/off, RAM, runs on, version, by),
// only on/off turnable. Orange dots: a mod the next boot turns on or off (flag_changes), its kind, its page's on/off.
// The bottom line: a result or the reading line, else why the toggles cannot be built.
void draw(uint16_t* fb, const Page& p, const ui::Chrome* chrome, Frame& frame) {
    frame.drawn = 0;
    ui::Cell lists[max_packages], values[max_packages]; // (on the stack: assigned one by one, no memset)
    ui::Cell kinds[filter_on + 1];
    ui::Column columns[3];
    ui::Frame f;
    char budget[40], ram[16];
    const bool detail = p.detail && p.selected < p.count;
    uint32_t c = 0;
    f.title = "mods";
    f.detail = 0;
    f.detail_bad = false;
    f.meter_used = f.meter_total = 0;
    f.empty = p.view == View::reading ? "reading" :
              !p.shown                ? "no mod packages on this OP-XY" :
              p.filter == filter_on   ? "no mods are on" :
                                        "no mods of this kind";
    if (detail) {
        const Package& m = p.packages[p.selected];
        const bool here = available(p, m), on = (m.flags & flag_on) != 0;
        char* at = ram;
        put_number(at, ram + sizeof(ram) - 1, (m.bytes + 1023u) >> 10);
        put(at, ram + sizeof(ram) - 1, " KiB");
        *at = 0;
        static const char* const names[facts] = {"on/off", "ram", "runs on", "version", "by"};
        const char* const runs = runs_on(p, m);
        const char* const text[facts] = {on   ? "on" :
                                         here ? "off" :
                                                "-",
                                         ram, runs[0] ? runs : "unknown", m.version ? text_at(p, m.version) : "-",
                                         m.author ? text_at(p, m.author) : "-"};
        for (uint32_t i = 0; i != facts; ++i) {
            lists[i].text = names[i];
            lists[i].flags = !i && (m.flags & flag_changes) ? ui::cell_dot : 0u;
            lists[i].count = values[i].count = 0;
            values[i].text = text[i];
            values[i].flags = 0;
        }
        values[0].flags = on || here ? ui::cell_turnable : ui::cell_dim;
        values[2].flags = here ? 0u : ui::cell_accent;
        columns[0].cells = lists;
        columns[0].count = facts;
        columns[0].selected = p.fact;
        columns[0].list = true;
        c = 1;
        f.title = text_at(p, m.name);
    } else {
        if (!p.kind_page) { // the kinds, each with a dot when the next boot changes one of its mods
            for (uint32_t k = 0; k != filter_on + 1; ++k) {
                kinds[k].text = filter_name(k);
                kinds[k].flags = kinds[k].count = 0;
                for (uint32_t r = 0; r != p.shown; ++r) {
                    const Package& m = p.packages[p.sorted[r]];
                    if ((m.flags & flag_changes) && (k == filter_all || k == filter_on || m.kind + 1u == k))
                        kinds[k].flags = ui::cell_dot;
                }
            }
            columns[0].cells = kinds;
            columns[0].count = filter_on + 1;
            columns[0].selected = p.filter;
            columns[0].list = true;
            c = 1;
        } else f.title = filter_name(p.filter);
        for (uint32_t r = 0; r != p.listed; ++r) {
            const Package& m = p.packages[p.list[r]];
            const bool here = available(p, m), on = (m.flags & flag_on) != 0;
            lists[r].text = text_at(p, m.name);
            lists[r].flags = (m.flags & flag_changes ? ui::cell_dot : 0u) | (here ? 0u : ui::cell_dim);
            lists[r].count = values[r].count = 0;
            values[r].text = on ? "on" : here ? "off" : "-";
            values[r].flags = on || here ? ui::cell_turnable : ui::cell_dim;
        }
        columns[c].cells = lists;
        columns[c].count = p.listed;
        columns[c].selected = position(p);
        columns[c].list = true;
        ++c;
        // The RAM budget (the estimate for the toggles against the mods region of the pending Mod memory layout)
        const uint32_t used_bytes = used(p), limit = memory_limit(p);
        if (p.safe) {
            f.detail = "safe mode";
            f.detail_bad = true;
        } else if (limit && p.view == View::list) {
            char* at = budget;
            const char* end = budget + sizeof(budget) - 1;
            put_grouped(at, end, (used_bytes + 1023u) >> 10);
            put(at, end, " / ");
            put_grouped(at, end, limit >> 10);
            put(at, end, " KiB");
            *at = 0;
            f.detail = budget;
            f.detail_bad = used_bytes > limit;
            f.meter_used = used_bytes;
            f.meter_total = limit;
        }
    }
    columns[c].cells = values;
    columns[c].count = columns[c - 1].count;
    columns[c].selected = columns[c - 1].selected;
    columns[c].list = false;
    f.shift = p.shift;
    f.columns = columns;
    f.column_count = c + 1;
    f.line = bottom_line(p);
    f.foot = 0;
    const bool all = !detail && p.listed;
    f.labels[0] = p.shift ? "" : "back";
    f.labels[1] = f.labels[3] = "";
    f.labels[2] = p.shift && all ? (all_on(p) ? "all off" : "all on") : "";
    f.lit = p.shift ? 15u : 0u;
    f.chrome = chrome;
    f.list_keep = 0;
    ui::draw_frame(fb, f);
}
}}
