#include "xyf_mods_view.hpp"
#include "ui_gfx.hpp"
#include "ui_frame.hpp"
#include "ui_pages.hpp"
namespace xyf { namespace mods {
namespace {
using namespace gfx;
// The progress screen (#187: the prototype's applying screen): the caption (the sequence, its step n of N), the
// spinner, the label (what runs), the detail (how far it is in that: its phase, its percent and count), the striped bar,
// the 16 segments of the whole plan (the step keys' look), the bottom line, the activity, m1 "stop".
const int left = 8, bar_y = 110, bar_w = 464, bar_h = 8, seg_y = 132, spin_x = 464, spin_y = 54;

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
// Text as one word (FNV-1a), to tell what the framebuffer holds from what a frame would draw.
uint32_t sum(uint32_t h, const char* t) {
    for (uint32_t i = 0; t && t[i] && i != 96; ++i) h = (h ^ uint8_t(t[i])) * 16777619u;
    return (h ^ 0xffu) * 16777619u;
}
struct Texts {
    char caption[64], label[48], detail[48], count[32];
    const char* line;   // the bottom line
    bool line_accent, stop;
};
void texts(const Progress& p, Texts& x) {
    char* at = x.caption;
    const char* end = x.caption + sizeof(x.caption) - 1;
    char word[48];
    put(at, end, ui::lower_first(word, sizeof(word), p.head ? p.head : p.title ? p.title : "applying changes"));
    if (p.plan_steps) {
        put(at, end, ", step ");
        put_number(at, end, p.plan_now);
        put(at, end, " of ");
        put_number(at, end, p.plan_steps);
    }
    *at = 0;
    if (p.save || p.steps) ui::lower_first(x.label, sizeof(x.label), p.title ? p.title : "");
    else { // a build alone (the Mods page's)
        at = x.label;
        put(at, x.label + sizeof(x.label) - 1, "building ");
        put(at, x.label + sizeof(x.label) - 1, p.job_name);
        *at = 0;
    }
    const bool cancelling = p.cancel != 0;
    const uint32_t phase = p.job_phase > 7 ? 7 : p.job_phase;
    const char* what = p.reading                        ? "once, before the first build" :
                       p.steps || p.save_stage          ? "" :
                       p.save && !(p.save & save_build) ? "checking" :
                       p.job_commit                     ? "adding to the library" :
                                                          phase_text(phase);
    ui::lower_first(x.detail, sizeof(x.detail), what);
    at = x.count;
    end = x.count + sizeof(x.count) - 1;
    put_number(at, end, ui::scale(100, p.bar, bar_full));
    put(at, end, "%");
    if (p.job_total) {
        put(at, end, "   ");
        const bool mb = p.reading || p.mb; // the content read, a large file: MiB
        put_grouped(at, end, mb ? p.job_done >> 20 : p.job_done);
        put(at, end, " of ");
        put_grouped(at, end, mb ? (p.job_total + 0xfffffu) >> 20 : p.job_total);
        if (mb) put(at, end, " mb");
    }
    *at = 0;
    // #291: STOP (or m1) stops the running step and the next start goes on from there; the commit and the steps after
    // it go on to the end: STOP there gets the note (stop_later).
    x.line_accent = p.note[0] || cancelling;
    x.line = p.note[0]                    ? p.note :
             cancelling                   ? "stopping..." :
             p.fixed                      ? "" :
             p.job_commit || p.save_stage ? "almost done: stop waits for the end." :
                                            "a power cut resumes here.";
    x.stop = !cancelling && !p.fixed;
}
// The plan's 16 segments: those done white, the current one blinking orange, the rest dark.
void segments(uint16_t* fb, const Progress& p) {
    const uint32_t steps = p.plan_steps ? p.plan_steps : 1u, now = p.plan_steps && p.plan_now ? p.plan_now - 1u : 0u;
    const uint32_t lit = ui::scale(16, now * bar_full + p.bar, steps * bar_full), phase = p.ms >> 8;
    for (uint32_t k = 0; k != 16; ++k)
        fill(fb, left + int(k) * 29 + int(k >> 2), seg_y, 25, 4,
             k < lit  ? ui::tone::fg :
             k == lit ? (phase & 1u ? ui::tone::accent : Color(0x59c0)) :
                        ui::tone::track);
}
void building(uint16_t* fb, const Progress& p, const ui::Chrome* chrome, Frame& f) {
    Texts x;
    texts(p, x);
    const uint32_t usb = (chrome && chrome->usb ? 1u : 0u) | (chrome && chrome->mtp ? 2u : 0u); // 188: both marks
    const char* activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    const uint32_t head = sum(sum(sum(sum(usb, x.caption), x.label), x.line), activity) ^ (x.stop ? 1u : 0u);
    const uint32_t detail = sum(sum(0, x.detail), x.count);
    const uint32_t phase = (p.ms * 41u) >> 13; // about one step every 200 ms
    if (!f.drawn || f.job != p.job || f.title != head) {
        clear(fb, black);
        ui::font::draw(fb, left, 20, x.caption, ui::font::tiny, ui::tone::dim, black, 440);
        ui::font::draw(fb, left, 66, x.label, ui::font::body, ui::tone::fg, black, 440);
        if (usb) ui::usb_mark(fb, 476, 8, usb & 1u, usb & 2u);
        ui::font::draw(fb, left, 166, x.line, x.line_accent ? ui::font::body : ui::font::small,
                       x.line_accent ? ui::tone::accent : ui::tone::dim, black, 464);
        if (activity) ui::font::draw(fb, left, 186, activity, ui::font::small, ui::tone::accent, black, 464);
        if (x.stop)
            ui::font::draw(fb, 49 - (ui::font::width("stop", ui::font::body) >> 1), 210, "stop", ui::font::body,
                           ui::tone::fg, black);
        f.drawn = 1;
        f.job = p.job;
        f.title = head;
        f.step = ~detail;
    }
    if (f.step != detail) { // the detail line, over its own background
        fill(fb, 0, 80, width, 19, black);
        ui::font::draw(fb, left, 94, x.detail, ui::font::small, ui::tone::dim, black, 300);
        ui::font::draw(fb, left + bar_w - ui::font::width(x.count, ui::font::small), 94, x.count, ui::font::small,
                       ui::tone::dim, black);
        f.step = detail;
    }
    ui::spinner(fb, spin_x, spin_y, phase);
    // #416: the stripes at 15 px a second, a pixel at a time (each frame: key_ui's frame_ms)
    ui::stripes(fb, left, bar_y, bar_w, bar_h, int(ui::scale(uint32_t(bar_w), p.bar, bar_full)), (p.ms * 123u) >> 13);
    segments(fb, p);
}
}

void draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Frame& frame) {
    building(fb, progress, chrome, frame);
}

void uninstall_progress(Progress& p, const char* line, uint32_t step, uint32_t steps, uint32_t part, uint32_t parts,
                        uint32_t done, uint32_t total, uint32_t t, uint32_t ms) {
    using ui::scale;
    if (p.plan_now != step) p.bar = 0; // each step's own bar
    const uint32_t width = scale(bar_full, 1, parts);
    const uint32_t bar = scale(bar_full, part, parts) + (part >= parts ? 0u :
                                                         total ? scale(width, done < total ? done : total, total) :
                                                                 scale(width, t, t + plan_step_ms));
    if (bar > p.bar) p.bar = bar < bar_full ? bar : bar_full;
    p.job = 0x30000u;
    p.head = "uninstalling xy forever";
    p.title = line;
    p.plan_now = step;
    p.plan_steps = steps;
    p.steps = 1; // the label is the line
    p.job_done = done;
    p.job_total = total;
    p.mb = p.fixed = 1;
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
              !p.shown                ? "no mod packages on this op-xy" :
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
