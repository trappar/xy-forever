#ifndef XYF_MODS_VIEW_HPP
#define XYF_MODS_VIEW_HPP
#include "ui/gfx.hpp"
#include "ui/mods.hpp"
#include "ui/motion.hpp"
#include "ui/pages.hpp"
// draw_progress: the progress screen (the converge sequence's, key_ui shows it in place of any page; one
// layout, the "E · Dots" design): what runs as the
// heading, a grid of 400 dots for the whole plan (plan_bar: lit up to the position, the dot
// at it orange, its light pulsing slowly), under it the step's count at the right, "step n of N" at the left, a note (orange) in the middle, m1 "stop".
// A new position is reached softly (motion.hpp Glide): the orange dot turns white while the next one lights up, never past
// what is done; at the plan's end every dot is lit at once.
// Frame remembers what one framebuffer holds: while it holds this job's screen with the same texts, a frame draws
// only the dots that changed (the position's move, the pulse) and a changed count over its own background. The caller clears
// frame.drawn whenever it draws anything else into that buffer, and Way::on when it shows another screen.
// chrome: the marks, top right as on every page; its activity stands in the note's place when there is none.
namespace xyf { namespace mods {
struct Frame {
    uint32_t drawn, job, title, step, place,
        lamp; // what the framebuffer holds: the job's screen, its texts, its count,
    // the position (1/256 of a dot), the colour of the dot at it
};
inline bool same(const Frame& a, const Frame& b) {
    return a.drawn == b.drawn && a.job == b.job && a.title == b.title && a.step == b.step && a.place == b.place &&
           a.lamp == b.lamp;
}
// Where the position is on its way, for every framebuffer the same.
typedef motion::Glide Way;
// The columns a frame drew, from..to (from > to: none; the framebuffer already holds this frame).
gfx::Span draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Way& way, Frame& frame);
// the step's count as the progress screen shows it into out (bytes): "120 of 400" (files), "1.4 of 2.7 MiB" (bytes:
// tenths under 10 MiB), "0 of ..." until its total is known; "" in a moment between counts.
const char* count_text(const Progress& progress, char* out, uint32_t bytes);
}}
#endif
