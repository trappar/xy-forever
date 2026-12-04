#include "xyf_mods_view.hpp"
#include "ui_gfx.hpp"
#include "ui_frame.hpp"
#include "ui_pages.hpp"
namespace xyf { namespace mods {
namespace {
using namespace gfx;
// The progress screen (until #187's slice 6): the compact title bar (ui_pages), the bar, the step, the footer.
const int margin = 16, hint_y = height - 11, bar_y = ui::compact_top + 10, bar_h = 16, step_y = bar_y + bar_h + 8,
          detail_y = step_y + 22, footer_y = height - 30, bar_w = width - 2 * margin;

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
// The progress screen. full: everything (the title bar clears the screen); else only the parts whose
// inputs differ from what frame says is drawn, each over its own background in the same framebuffer.
// The title's text as one word (#375: a new title, a pack step's label in the same buffer, is drawn whole).
uint32_t title_sum(const char* t) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; t && t[i] && i != 64; ++i) h = (h ^ uint8_t(t[i])) * 16777619u;
    return h;
}
void building(uint16_t* fb, const Progress& p, const ui::Chrome* chrome, Frame& f) {
    const uint32_t title = title_sum(p.save ? p.title : p.job_name);
    const bool full = !f.drawn || f.job != p.job || f.title != title;
    char line[64];
    char* at = line;
    const char* end = line + sizeof(line) - 1;
    if (full) {
        if (p.save) put(at, end, p.title ? p.title : "Saving changes");   // the converge sequence
        else {
            put(at, end, "Building ");
            put(at, end, p.job_name);
        }
        *at = 0;
        ui::compact_header(fb, line, "", chrome);
        fill(fb, margin, bar_y, bar_w, bar_h, dark);
        f.drawn = 1;
        f.job = p.job;
        f.title = title;
        f.bar_px = 0;
    }
    const uint32_t px = ui::scale(uint32_t(bar_w), p.bar, bar_full);
    if (px > f.bar_px) {
        fill(fb, margin + int(f.bar_px), bar_y, int(px - f.bar_px), bar_h, accent);
        f.bar_px = px;
    }
    // The step (step 8 is B's commit into the library).
    const bool cancelling = p.cancel != 0;
    const uint32_t phase = p.job_phase > 7 ? 7 : p.job_phase;
    const uint32_t step = cancelling             ? 0xffffu :
                          p.reading              ? 0xfffeu :
                          p.steps                ? 0x10000u | p.step_now :
                          p.save && p.save_stage ? 8u + p.save_stage :
                          p.job_commit           ? 8u :
                          phase                  ? phase :
                                                   1u;
    if (full || step != f.step) {
        at = line;
        if (cancelling) put(at, end, "Cancelling...");
        else if (p.reading) put(at, end, "Once, before the first build");
        else if (p.steps) { // #375: a plan's pack step (its label the title)
            put(at, end, "Step ");
            put_number(at, end, p.step_now);
            put(at, end, " of ");
            put_number(at, end, p.steps);
        } else if (p.save && p.save_stage) put(at, end, p.save_stage == 1 ? "Installing content" : "Saving settings");
        else if (p.save && !(p.save & save_build)) put(at, end, "Checking");
        else if (p.save) {
            put(at, end, "Building: ");
            put(at, end, p.job_commit ? "Adding to the library" : phase_text(phase));
        } else {
            put(at, end, "Step ");
            put_number(at, end, step);
            put(at, end, " of 8: ");
            put(at, end, p.job_commit ? "Adding to the library" : phase_text(phase));
        }
        *at = 0;
        fill(fb, margin, step_y, bar_w, 16, black);
        text(fb, margin, step_y, line, white, 2);
        f.step = step;
    }
    const uint32_t percent = ui::scale(100, p.bar, bar_full);
    if (full || percent != f.percent || p.job_done != f.done || p.job_total != f.total) {
        fill(fb, margin, detail_y, bar_w, 8, black);
        at = line;
        put_number(at, end, percent);
        put(at, end, "%");
        *at = 0;
        text(fb, margin, detail_y, line, grey, 1);
        if (p.job_total) {
            at = line;
            put_number(at, end, p.reading ? p.job_done >> 20 : p.job_done);   // the content read: MiB
            put(at, end, p.reading ? " of " : " / ");
            put_number(at, end, p.reading ? (p.job_total + 0xfffffu) >> 20 : p.job_total);
            if (p.reading) put(at, end, " MB");
            *at = 0;
            text(fb, width - margin - text_width(line, 1), detail_y, line, grey, 1);
        }
        f.percent = percent;
        f.done = p.job_done;
        f.total = p.job_total;
    }
    // #291: STOP stops the running step and the next start goes on from there; the commit and the steps after it go
    // on to the end: its footer says so, and STOP there gets the line (stop_later).
    const bool said = p.note[0] != 0;
    const uint32_t footer = said ? 1u : p.job_commit || p.save_stage ? 2u : 3u;
    if (full || footer != f.footer) {
        fill(fb, margin, footer_y, width - 2 * margin, 8, black);
        text(fb, margin, footer_y,
             said                         ? p.note :
             p.job_commit || p.save_stage ? "Almost done: STOP stops at the end.      Keep the OP-XY powered." :
                                            "STOP  stop (the next start goes on)      Keep the OP-XY powered.",
             accent, 1);
        f.footer = footer;
    }
    // The USB mark and the activity line (below the footer), each over its own background.
    const uint32_t usb = (chrome && chrome->usb ? 1u : 0u) | (chrome && chrome->mtp ? 2u : 0u);   // 188: both marks
    const char* activity = chrome && chrome->activity && *chrome->activity ? chrome->activity : 0;
    if (!full && usb != f.usb) {
        fill(fb, width - margin - ui::marks_w, ui::compact_mark_y, ui::marks_w, ui::mark_h, black);
        ui::usb_mark(fb, width - margin, ui::compact_mark_y, usb & 1u, usb & 2u);
    }
    if (full || activity != f.activity) {
        fill(fb, margin, hint_y, bar_w, 8, black);
        ui::footer_line(fb, hint_y, "", chrome);
    }
    f.usb = usb;
    f.activity = activity;
}
}

void draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Frame& frame) {
    building(fb, progress, chrome, frame);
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
    ui::draw_frame(fb, f);
}
}}
