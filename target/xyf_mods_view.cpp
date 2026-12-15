#include "xyf_mods_view.hpp"
#include "ui_gfx.hpp"
#include "ui_frame.hpp"
#include "ui_pages.hpp"
// Device: initialized data, not BSS (the cold link has no zero-initialization).
#if defined(__bfin__)
#define XYF_DATA __attribute__((section(".data")))
#else
#define XYF_DATA
#endif
namespace xyf { namespace mods {
namespace {
using namespace gfx;
// The progress screen (#418, the "A · Sample" design: one layout for every plan, the uninstall's too): the frame's
// header (what runs; "step n of N" right when the plan has more than one step), the task's waveform across the screen
// (a drum loop seeded by its title: what is done lit, an orange playhead at the edge), under it at the right the
// step's count ("120 of 400", "1.4 of 2.7 MiB"; "0 of ..." until its total is known), at the left the bottom line (a
// note: "stopping"), m1 "stop".
const int wave_x = 10, wave_w = 460, wave_mid = 100, wave_h = 62, head_y = 32, head_h = 136, count_y = 184, line_x = 10,
          right_x = 470;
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
    char* at = x.step;
    const char* end = x.step + sizeof(x.step) - 1;
    if (p.plan_steps > 1 && p.plan_now) {
        put(at, end, "step ");
        put_number(at, end, p.plan_now);
        put(at, end, " of ");
        put_number(at, end, p.plan_steps);
    }
    *at = 0;
    count_text(p, x.count, sizeof(x.count));
    // #291: STOP (or m1) stops the running step and the next start goes on from there; in a step that goes on to the
    // end, the plan finishes first (stop_later's note)
    x.line = p.note[0] ? p.note : p.cancel ? "stopping" : 0;
    x.stop = !p.cancel && !p.fixed;
}
// #418: the design's waveform (its wave() and seedOf(), in fixed point: B has no FPU): a 32-step drum loop over
// wave_w columns, kicks on 1 and 5, snares on 3 and 7, ghost notes at random, hats on the off-steps, each hit an
// exponential decay; a column's height above and below the middle, 1..wave_h px, from the envelope and the generator.
uint8_t wave_top[wave_w] XYF_DATA = {}, wave_bot[wave_w] XYF_DATA = {};
uint32_t wave_seed XYF_DATA = 0, wave_made XYF_DATA = 0;
struct Rng { // mulberry32, as the design's rnd()
    uint32_t a;
    uint32_t next() {
        a += 0x6D2B79F5u;
        uint32_t t = (a ^ (a >> 15)) * (1u | a);
        t = (t + (t ^ (t >> 7)) * (61u | t)) ^ t;
        return t ^ (t >> 14);
    }
};
// exp(-1 / d) and exp(-k / 8d) (k 0..7) for the decays d 14, 8, 5 and 2.5 px; 1 - exp(-1.6 e) at e = i / 32 (Q16).
const uint16_t decay_step[4] = {61018, 57835, 53656, 43930};
const uint16_t decay_part[4][8] = {{65535, 64953, 64376, 63804, 63237, 62675, 62118, 61565},
                                   {65535, 64520, 63520, 62535, 61565, 60611, 59671, 58746},
                                   {65535, 63918, 62340, 60801, 59299, 57835, 56407, 55015},
                                   {65535, 62340, 59299, 56407, 53656, 51039, 48550, 46182}};
const uint16_t level[129] = {0,     3196,  6236,  9129,  11879, 14496, 16985, 19353, 21606, 23748, 25786, 27725, 29569,
                             31323, 32991, 34578, 36088, 37524, 38890, 40190, 41426, 42602, 43720, 44784, 45796, 46759,
                             47675, 48546, 49374, 50162, 50912, 51625, 52304, 52949, 53563, 54147, 54702, 55230, 55733,
                             56211, 56666, 57098, 57510, 57901, 58274, 58628, 58965, 59285, 59590, 59880, 60156, 60418,
                             60667, 60905, 61131, 61345, 61550, 61744, 61929, 62105, 62272, 62431, 62583, 62727, 62864,
                             62994, 63118, 63236, 63348, 63455, 63556, 63653, 63744, 63832, 63915, 63994, 64069, 64140,
                             64208, 64273, 64335, 64393, 64449, 64502, 64552, 64600, 64646, 64689, 64730, 64770, 64807,
                             64842, 64876, 64908, 64939, 64968, 64996, 65022, 65047, 65071, 65093, 65115, 65135, 65155,
                             65173, 65191, 65208, 65224, 65239, 65253, 65267, 65280, 65293, 65304, 65316, 65326, 65337,
                             65346, 65355, 65364, 65373, 65380, 65388, 65395, 65402, 65408, 65415, 65421, 65426};
uint32_t seed_of(const char* s) { // FNV-1a, as the design's seedOf()
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; s && s[i] && i != 96; ++i) h = (h ^ uint8_t(s[i])) * 16777619u;
    return h;
}
uint32_t height(Rng& r, uint32_t g) { // max(1, round(g (0.45 + 0.55 rnd) wave_h)), g Q16
    const uint32_t m = 29491u + ((36045u * (r.next() >> 16)) >> 16);
    const uint32_t v = (((g >> 1) * (m >> 1)) >> 14) * uint32_t(wave_h);
    const uint32_t h = (v + 32768u) >> 16;
    return h ? h : 1u;
}
void make_wave(uint32_t seed) {
    struct Hit {
        uint32_t at8, amp, decay, v; // where (in 1/8 px), Q16 amplitude, which decay, its value now (Q16)
    };
    Hit hits[48];
    uint32_t n = 0;
    Rng r = {seed};
    for (uint32_t s = 0; s != 32; ++s) { // a step is 460 / 32 = 14.375 px: 115 / 8
        const uint32_t at8 = s * 115u;
        if (s % 8 == 0) hits[n++] = {at8, 65536u, 0, 0};
        else if (s % 8 == 4) hits[n++] = {at8, 49152u, 1, 0};
        else if (r.next() < 1288490189u) hits[n++] = {at8, 29491u, 2, 0}; // rnd() < 0.3
        if (s % 2 == 1) hits[n++] = {at8, 14418u, 3, 0};
    }
    for (uint32_t x = 0; x != uint32_t(wave_w); ++x) {
        uint32_t e = 3932u; // 0.06
        for (uint32_t i = 0; i != n; ++i) {
            Hit& h = hits[i];
            if (x * 8u < h.at8) continue;
            if (x * 8u - h.at8 < 8u) h.v = (h.amp * decay_part[h.decay][x * 8u - h.at8]) >> 16; // its first column
            else h.v = (h.v * decay_step[h.decay]) >> 16;
            e += h.v;
        }
        const uint32_t at = e >> 11, frac = e & 2047u; // e * 32
        const uint32_t g = at >= 128 ? level[128] : level[at] + (((level[at + 1] - level[at]) * frac) >> 11);
        wave_top[x] = uint8_t(height(r, g));
        wave_bot[x] = uint8_t(height(r, g));
    }
}
void column(uint16_t* fb, int i, bool lit) { // column i over the black of the wave's area
    const int x = wave_x + i;
    fill(fb, x, head_y, 1, head_h, black);
    fill(fb, x, wave_mid - wave_top[i], 1, wave_top[i] + wave_bot[i], lit ? ui::tone::fg : ui::tone::dark);
}
void playhead(uint16_t* fb, int done) { // at the edge of what is done: 2 x head_h, its 8 x 6 tab on top
    fill(fb, wave_x + done - 1, head_y, 2, head_h, ui::tone::accent);
    fill(fb, wave_x + done - 4, head_y, 8, 6, ui::tone::accent);
}
void building(uint16_t* fb, const Progress& p, const ui::Chrome* chrome, Frame& f) {
    Texts x;
    texts(p, x);
    const uint32_t usb = (chrome && chrome->usb ? 1u : 0u) | (chrome && chrome->mtp ? 2u : 0u); // 188: both marks
    const char* activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    const uint32_t head = sum(sum(sum(sum(usb, x.title), x.step), x.line), activity) ^ (x.stop ? 1u : 0u);
    const uint32_t detail = sum(0, x.count);
    const uint32_t seed = seed_of(x.title);
    if (!wave_made || wave_seed != seed) {
        make_wave(seed);
        wave_seed = seed;
        wave_made = 1;
        f.drawn = 0;
    }
    const int done = int(ui::scale(uint32_t(wave_w), plan_bar(p), bar_full));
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
        frame.chrome = chrome;
        frame.list_keep = 0;
        ui::draw_frame(fb, frame);
        fill(fb, 0, 26, width, 1, black); // (no divider: the playhead's tab is the screen's top edge)
        for (int i = 0; i != wave_w; ++i) column(fb, i, i < done);
        playhead(fb, done);
        if (x.line) {
            char said[80];
            ui::font::draw(fb, line_x, count_y, ui::plain(said, sizeof(said), x.line), ui::font::small,
                           ui::tone::accent, black, right_x - line_x - 120);
        }
        f.drawn = 1;
        f.job = p.job;
        f.title = head;
        f.step = ~detail;
        f.done = uint32_t(done);
    }
    if (f.done != uint32_t(done)) { // only the columns the playhead crossed, and where it was and is
        const int was = int(f.done), from = (was < done ? was : done) - 4, to = (was < done ? done : was) + 4;
        fill(fb, wave_x + was - 4, head_y, 8, 6, black);
        for (int i = from < 0 ? 0 : from; i < to && i < wave_w; ++i) column(fb, i, i < done);
        if (from < 0) fill(fb, wave_x + from, head_y, -from, head_h, black); // the playhead left of the first column
        playhead(fb, done);
        f.done = uint32_t(done);
    }
    if (f.step != detail) { // the count, over its own background: its done in white, the rest grey
        const int w = ui::font::width(x.count, ui::font::small);
        fill(fb, right_x - 120, count_y - 13, 120, 17, black);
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
