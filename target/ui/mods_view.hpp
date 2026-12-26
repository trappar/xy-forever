#ifndef XYF_MODS_VIEW_HPP
#define XYF_MODS_VIEW_HPP
#include "ui/mods.hpp"
#include "ui/pages.hpp"
// draw_progress: the progress screen (the converge sequence's, key_ui shows it in place of any page; one
// layout, the "E · Dots" design): what runs as the
// heading, a grid of 400 dots for the whole plan (plan_bar: lit up to the position, the dot
// at it orange, blinking), under it the step's count at the right, "step n of N" at the left, a note (orange) in the middle, m1 "stop".
// Frame remembers what the framebuffer holds: while it holds this job's screen with the same texts, a frame draws
// only the dots that changed (the position's move, the blink) and a changed count over its own background. The caller clears frame.drawn
// whenever it draws anything else.
// chrome: the marks, top right as on every page; its activity stands in the note's place when there is none.
namespace xyf { namespace mods {
struct Frame {
    uint32_t drawn, job, title, step, done, blink, moved; // what the framebuffer holds: the job's screen, its texts,
    // its count, the dots' position, the blinking dot's phase
    // (moved: the ms the position last moved)
};
// Returns false if the framebuffer already shows this frame.
bool draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Frame& frame);
// the step's count as the progress screen shows it into out (bytes): "120 of 400" (files), "1.4 of 2.7 MiB" (bytes:
// tenths under 10 MiB), "0 of ..." until its total is known; "" in a moment between counts.
const char* count_text(const Progress& progress, char* out, uint32_t bytes);
}}
#endif
