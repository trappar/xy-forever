#include "ui/mods.hpp"
#include "ui/menu.hpp"
#include "ui/pages.hpp"
#include "ui/step_times.hpp"
// The progress screen's pure part (mods.hpp). Every loop is bounded by its input or a fixed size.
namespace xyf { namespace mods {
namespace {
using namespace xyf::menu;
void put(char*& at, const char* end, const char* s) {
    while (*s && at < end) *at++ = *s++;
}
}

uint32_t decimal(char* out, uint32_t v) {
    static const uint32_t tens[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
                                      10000u,      1000u,      100u,      10u,      1u};
    uint32_t n = 0;
    for (uint32_t k = 0; k != 10; ++k) {
        char d = '0';
        while (v >= tens[k]) {
            v -= tens[k];
            ++d;
        }
        if (d != '0' || n || k == 9) out[n++] = d;
    }
    out[n] = 0;
    return n;
}

Effect progress_key(Progress& r, uint32_t k, bool pressed) {
    if (!pressed || (as_play(k & ~key_turn) != key_stop && k != key_track1) || r.cancel || r.setup)
        return effect_none; // only STOP or m1, once: the running step stops, what is done stays done
    r.cancel = 1;
    if (r.save_stage) stop_later(r); // installing content, saving: to the end
    return effect_redraw;
}

void stop_later(Progress& r) {
    r.cancel = 1;
    char* at = r.note;
    put(at, r.note + sizeof(r.note) - 1, "Stopping after the changes.");
    *at = 0;
}

uint32_t plan_bar(const Progress& p) {
    if (p.plan_total) {
        const uint32_t bar = p.bar < bar_full ? p.bar : bar_full;
        // the step's start and end on the bar, then its own bar between them: a share of 1 in 2 moves too
        const uint32_t after = p.plan_before + p.plan_weight;
        const uint32_t from =
            p.plan_before < p.plan_total ? ui::scale(bar_full, p.plan_before, p.plan_total) : bar_full;
        const uint32_t to = after < p.plan_total ? ui::scale(bar_full, after, p.plan_total) : bar_full;
        return from + ui::scale(to - from, bar, bar_full);
    }
    const uint32_t steps = p.plan_steps > 1000 ? 1000u : p.plan_steps;
    if (steps < 2 || !p.plan_now) return p.bar;
    const uint32_t now = p.plan_now > steps ? steps : p.plan_now;
    return ui::scale(bar_full, (now - 1) * bar_full + p.bar, steps * bar_full);
}

void plan_complete(Progress& p) {
    p.plan_now = p.bar_of = p.plan_steps;
    p.bar = bar_full;
    p.plan_before = p.plan_total;
    p.plan_weight = 0;
}

uint32_t progress(Progress& p, uint32_t ms) {
    p.ms = ms;
    if (p.bar_of != p.plan_now) { // a new plan step, its own bar from 0
        p.bar_of = p.plan_now;
        p.bar = 0;
        p.pass_from = 0;
    }
    if (!p.job_total) return p.bar; // its count not known yet: the bar waits for it, never ahead
    const uint32_t total = p.job_total, done = p.job_done > total ? total : p.job_done;
    uint32_t value;
    const uint32_t phase = p.job_phase < 31 ? p.job_phase : 31;
    if (!(p.passes >> phase & 1)) value = ui::scale(bar_full, done, total); // one pass: exactly the count shown
    else {
        // a job of several passes over one file: each its share of the step's bar, from the first one the step
        // saw (the setup checks the OS in one step and copies it in the next), so the bar never goes back
        if (!p.pass_from) p.pass_from = phase;
        const uint32_t ahead = p.passes & ~((1u << p.pass_from) - 1u), before = ahead & ((1u << phase) - 1u);
        if (!(ahead >> phase & 1)) return p.bar; // a pass of a job after the step's first one: the bar holds
        uint32_t n_before = 0, n_ahead = 0; // (no popcount: B links no libgcc)
        for (uint32_t bits = ahead; bits; bits &= bits - 1u) ++n_ahead;
        for (uint32_t bits = before; bits; bits &= bits - 1u) ++n_before;
        value = ui::scale(bar_full, n_before * total + done, n_ahead * total);
    }
    if (value > p.bar) p.bar = value > bar_full ? bar_full : value;
    return p.bar;
}

void uninstall_progress(Progress& p, const char* line, uint32_t stage, uint32_t done, uint32_t total, uint32_t unit,
                        uint32_t ms) {
    namespace st = step_times;
    if (p.bar_of != stage) p.bar = 0; // each stage's own bar
    p.bar_of = stage;
    const uint32_t bar = total ? ui::scale(bar_full, done < total ? done : total, total) : 0u;
    if (bar > p.bar) p.bar = bar;
    p.job = 0x30000u;
    p.head = "uninstalling XY Forever";
    p.title = line;
    p.plan_now = st::uninstall_step[stage - 1];
    p.plan_steps = st::uninstall_steps;
    p.plan_before = st::before(st::uninstall_ms, stage - 1, st::uninstall_stages); // by time
    p.plan_weight = st::uninstall_ms[stage - 1];
    p.plan_total = st::before(st::uninstall_ms, st::uninstall_stages, st::uninstall_stages);
    p.steps = 1; // the label is the line
    p.job_done = done;
    p.job_total = unit ? total : 0;
    p.counted = unit ? 1u : 0u;
    p.mb = unit == 2 ? 1u : 0u;
    p.fixed = 1;
    p.ms = ms;
}
}}
