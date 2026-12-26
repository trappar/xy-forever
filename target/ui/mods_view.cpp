#include "ui/mods_view.hpp"
#include "ui/gfx.hpp"
#include "ui/frame.hpp"
#include "ui/pages.hpp"
namespace xyf { namespace mods {
namespace {
using namespace gfx;
// The progress screen (the "E · Dots" design: one layout for every plan, the uninstall's too): the frame's
// header (what runs, the marks at the top right as on every page), a grid of dots for the whole plan
// (plan_bar: the dots before its position lit, the one at it orange and blinking, so a frozen screen shows), under it
// at the right the step's count ("120 of 400", "1.4 of 2.7 MiB"; "0 of ..." or
// "12 of ..." until its total is known), at the left "step n of N" (when the plan has more than one step), in the
// middle the line (a note: "stopping", else the USB activity), m1 "stop".
const int dots_x = 23, dots_y = 44, dot_pitch = 11, dots_across = 40, dots = 400, count_y = 180, line_x = 23,
          right_x = 458, count_x = right_x - 130, line_gap = 14; // count_x: the count's room; line_gap: after the step
void put(char*& at, const char* end, const char* s) {
    while (*s && at < end) *at++ = *s++;
}
void put_number(char*& at, const char* end, uint32_t v) {
    char d[12];
    decimal(d, v);
    put(at, end, d);
}
// v with a comma between thousands ("1,644").
void put_grouped(char*& at, const char* end, uint32_t v) {
    char d[12];
    const uint32_t n = decimal(d, v);
    for (uint32_t i = 0; i != n && at < end; ++i) {
        if (i && (n - i == 3 || n - i == 6 || n - i == 9) && at + 1 < end) *at++ = ',';
        *at++ = d[i];
    }
}
// bytes in MiB, tenths when the total is under 10 MiB (up: the total, else down).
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
    const char* line; // the note between the step and the count
    bool stop;
};
void texts(const Progress& p, Texts& x) {
    // what runs: the plan's step, else the sequence
    ui::plain(x.title, sizeof(x.title), p.title ? p.title : p.head ? p.head : "applying changes");
    step_text(x.step, sizeof(x.step), p.plan_now, p.plan_steps);
    count_text(p, x.count, sizeof(x.count));
    // STOP (or m1) stops the running step and the next start goes on from there; in a step that goes on to the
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
}

bool draw_progress(uint16_t* fb, const Progress& p, const ui::Chrome* chrome, Frame& f) {
    Texts x;
    texts(p, x);
    const uint32_t usb = (chrome && chrome->usb ? 1u : 0u) | (chrome && chrome->mtp ? 2u : 0u) |
                         (chrome && chrome->hollow ? 4u : 0u) | (chrome && chrome->mtp_hollow ? 8u : 0u) |
                         (chrome ? chrome->battery << 4 : 0u); // the marks
    const char* activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    const uint32_t head = sum(sum(sum(sum(usb, x.title), x.step), x.line), activity) ^ (x.stop ? 1u : 0u);
    const uint32_t detail = sum(0, x.count);
    const uint32_t at = ui::scale(uint32_t(dots), plan_bar(p), bar_full);
    if (!f.drawn || f.job != p.job || f.title != head || f.done != at) f.moved = p.ms; // lit when it moves, then blinks
    const uint32_t blink = p.ms > f.moved ? ((p.ms - f.moved) >> 9) & 1u : 0u; // about every 0.5 s
    if (f.drawn && f.job == p.job && f.title == head && f.done == at && f.blink == blink && f.step == detail)
        return false;
    if (!f.drawn || f.job != p.job || f.title != head) {
        // the frame draws the marks; the activity stands under the dots when there is no note, so not in its bottom line
        ui::Chrome marks;
        if (chrome) {
            marks = *chrome;
            marks.activity = marks.power = 0;
        }
        ui::Frame frame;
        ui::blank_frame(frame, x.title, chrome ? &marks : 0);
        if (x.stop) frame.labels[0] = "stop";
        frame.lit = 1;
        ui::draw_frame(fb, frame);
        fill(fb, 0, 26, width, 1, black); // (no divider)
        for (uint32_t i = 0; i != uint32_t(dots); ++i) draw_dot(fb, i, dot_tone(i, at, blink));
        int left = ui::font::draw(fb, line_x, count_y, x.step, ui::font::small, ui::tone::label, black);
        if (left != line_x) left += line_gap;
        if (const char* line = x.line ? x.line : activity) { // a long one from the step on, cut before the count
            char said[80];
            ui::plain(said, sizeof(said), line);
            const int w = ui::font::width(said, ui::font::small), centred = (dots_x + right_x - w) >> 1;
            if (centred >= left && centred + w <= count_x) left = centred;
            ui::font::draw(fb, left, count_y, said, ui::font::small, ui::tone::accent, black, count_x - left);
        }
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
        fill(fb, count_x, count_y - 13, right_x - count_x, 17, black);
        uint32_t split = 0;
        while (x.count[split] && x.count[split] != ' ') ++split;
        const char rest = x.count[split];
        x.count[split] = 0;
        const int end = ui::font::draw(fb, right_x - w, count_y, x.count, ui::font::small, ui::tone::fg, black);
        x.count[split] = rest;
        ui::font::draw(fb, end, count_y, x.count + split, ui::font::small, ui::tone::label, black);
        f.step = detail;
    }
    return true;
}

const char* count_text(const Progress& p, char* out, uint32_t bytes) {
    char* at = out;
    const char* end = out + bytes - 1;
    if (p.save_stage == 2 || (p.job_total == 1 && !p.mb && !p.reading)) { // one write, one file: no count, the dots
    } else if (!p.job_total) { // its total not known yet: the count waits for it
        if (p.counted && !p.mb && !p.reading && p.job_done) { // (what is done moves on without one)
            put_grouped(at, end, p.job_done);
            put(at, end, " of \x7f");
        } else if (p.counted || p.mb || p.reading) put(at, end, "0 of \x7f");
    } else {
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
}}
