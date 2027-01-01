#include "ui/mods_view.hpp"
#include "platform/decimal.hpp"
#include "ui/gfx.hpp"
#include "ui/frame.hpp"
#include "ui/pages.hpp"
namespace xyf { namespace mods {
namespace {
using namespace gfx;
// (The progress screen's layout: mods_view.hpp.)
const int dots_x = 23, dots_y = 44, dot_pitch = 11, dots_across = 40, dots = 400, count_y = 180, line_x = 23,
          right_x = 458, count_x = right_x - 130, line_gap = 14; // count_x: the count's room; line_gap: after the step
void put(char*& at, const char* end, const char* s) {
    while (*s && at < end) *at++ = *s++;
}
void put_number(char*& at, const char* end, uint32_t v) {
    char d[12];
    decimal_text(d, v);
    put(at, end, d);
}
// v with a comma between thousands ("1,644").
void put_grouped(char*& at, const char* end, uint32_t v) {
    char d[12];
    const uint32_t n = decimal_digits(d, v);
    for (uint32_t i = 0; i != n && at < end; ++i) {
        if (i && (n - i == 3 || n - i == 6 || n - i == 9) && at + 1 < end) *at++ = ',';
        *at++ = d[i];
    }
}
// bytes in MiB, tenths when the total is under 10 MiB (up: the total, else down).
void put_mib(char*& at, const char* end, uint32_t bytes, bool tenths, bool up) {
    const uint32_t mib = 1u << 20;
    if (!tenths) return put_grouped(at, end, (bytes >> 20) + (up && (bytes & (mib - 1u)) ? 1u : 0u));
    // Both counts are below 10 MiB here, so multiplying by ten and rounding up fit in 32 bits.
    uint32_t t = (10u * bytes + (up ? mib - 1u : 0u)) >> 20;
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
// "step n of N" (one step: ""), and what it does.
void step_text(char* out, uint32_t bytes, uint32_t now, uint32_t steps, const char* what) {
    char* at = out;
    const char* end = out + bytes - 1;
    if (steps > 1 && now) {
        put(at, end, "step ");
        put_number(at, end, now);
        put(at, end, " of ");
        put_number(at, end, steps);
        char said[48];
        if (what) {
            put(at, end, ": ");
            put(at, end, ui::plain(said, sizeof(said), what));
        }
    }
    *at = 0;
}
struct Texts {
    char title[48], step[80], count[32];
    const char* line; // the note between the step and the count
    bool stop;
};
void texts(const Progress& p, Texts& x) {
    // what runs: the plan's step, else the sequence
    ui::plain(x.title, sizeof(x.title),
              p.setup ? ui::setup_title :
              p.title ? p.title :
              p.head  ? p.head :
                        "applying changes");
    step_text(x.step, sizeof(x.step), p.plan_now, p.plan_steps, p.setup ? p.title : 0);
    count_text(p, x.count, sizeof(x.count));
    // STOP (or m1) stops the running step and the next start goes on from there; in a step that goes on to the
    // end, the plan finishes first (stop_later's note)
    x.line = p.note[0] ? p.note : p.cancel ? "stopping" : 0;
    x.stop = !p.cancel && !p.fixed && !p.setup;
}
// The dots from..to of the grid (row by row, 40 across), round (6 x 6 px, their corners cut), with the position at place
// (1/256 of a dot): the ones before it lit, the one at it in lamp, on its way to white as the next one lights up.
Span draw_dots(uint16_t* fb, uint32_t from, uint32_t to, uint32_t place, Color lamp) {
    const uint32_t at = place >> 8, on = place & 255u;
    // Start in the first changed row. Keep its column bounds for the display update (no division on B).
    int left = int(from), y = dots_y;
    while (left >= dots_across) {
        left -= dots_across;
        y += dot_pitch;
    }
    int col = left;
    for (uint32_t i = from; i <= to && i < uint32_t(dots); ++i) {
        const Color c = i < at      ? ui::tone::fg :
                        i == at     ? ui::mixed(lamp, ui::tone::fg, on) :
                        i == at + 1 ? ui::mixed(ui::tone::unlit, lamp, on) :
                                      ui::tone::unlit;
        ui::dot(fb, dots_x + col * dot_pitch, y, c);
        if (++col == dots_across) col = 0, y += dot_pitch;
    }
    int right = left + int(to - from);
    if (right >= dots_across) left = 0, right = dots_across - 1; // more than one row
    return Span{dots_x + left * dot_pitch, dots_x + right * dot_pitch + ui::dot_px - 1, {0, 0}};
}
}

gfx::Span draw_progress(uint16_t* fb, const Progress& p, const ui::Chrome* chrome, Way& way, Frame& f) {
    Texts x;
    texts(p, x);
    const uint32_t usb = (chrome && chrome->usb ? 1u : 0u) | (chrome && chrome->mtp ? 2u : 0u) |
                         (chrome && chrome->hollow ? 4u : 0u) | (chrome && chrome->mtp_hollow ? 8u : 0u) |
                         (chrome ? chrome->battery << 4 : 0u); // the marks
    const char* activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    const uint32_t head = sum(sum(sum(sum(usb, x.title), x.step), x.line), activity) ^ (x.stop ? 1u : 0u);
    const uint32_t detail = sum(0, x.count);
    const uint32_t at = ui::scale(uint32_t(dots), plan_bar(p), bar_full);
    motion::head_for(way, at << 8, p.ms, at == uint32_t(dots)); // (the last frame before a boot shows it all)
    const uint32_t place = motion::place(way, p.ms), since = p.ms - way.since;
    const Color lamp =
        ui::mixed(ui::tone::amber, ui::tone::dim_amber,
                  since < motion::glide_ms ? 0 : motion::pulse(since - motion::glide_ms)); // lit while it moves
    const bool all = !f.drawn || f.job != p.job || f.title != head;
    Span span = nothing;
    if (all) {
        ui::page_start(fb);
        ui::head(fb, x.title, 0, false, chrome, false);
        fill(fb, 0, 27, width, 1, black); // (no divider)
        if (x.stop) ui::label(fb, 0, "stop");
        int left = ui::font::draw(fb, line_x, count_y, x.step, ui::font::small, ui::tone::grey, black);
        if (left != line_x) left += line_gap;
        if (const char* line = x.line ? x.line : activity) { // a long one from the step on, cut before the count
            char said[80];
            ui::plain(said, sizeof(said), line);
            const int w = ui::font::width(said, ui::font::small), centred = (dots_x + right_x - w) >> 1;
            if (centred >= left && centred + w <= count_x) left = centred;
            ui::font::draw(fb, left, count_y, said, ui::font::small, ui::tone::fg, black, count_x - left);
        }
        f.drawn = 1;
        f.job = p.job;
        f.title = head;
        f.step = ~detail;
    }
    if (all || f.place != place || f.lamp != lamp) { // only the dots from the old position to the new one, and the next
        const bool on = f.place < place;
        const uint32_t from = all ? 0u : (on ? f.place : place) >> 8,
                       to = all ? uint32_t(dots) : ((on ? place : f.place) >> 8) + 1;
        span = draw_dots(fb, from, to, place, lamp);
        if (all) span = whole;
        f.place = place;
        f.lamp = lamp;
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
        ui::font::draw(fb, end, count_y, x.count + split, ui::font::small, ui::tone::grey, black);
        f.step = detail;
        if (span.from > count_x) span.from = count_x;
        if (span.to < right_x) span.to = right_x;
    }
    return span;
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
