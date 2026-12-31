#ifndef XYF_MODS_VIEW_HPP
#define XYF_MODS_VIEW_HPP
#include "ui/gfx.hpp"
#include "ui/mods.hpp"
#include "ui/motion.hpp"
#include "ui/pages.hpp"
// draw_progress: the progress screen, one layout for every plan and the uninstall (the "E · Dots" design). The header says
// what runs, with the marks at the right as on every page. A grid of 400 dots is the whole plan (plan_bar): lit up to the
// position, the dot at it orange and pulsing slowly, so a frozen screen shows. Under it "step n of N" (more than one
// step), a note or the USB activity, the step's count, and m1 "stop".
// A new position is reached softly (motion.hpp Glide): the orange dot turns white while the next one lights up, never past
// what is done; at the plan's end every dot is lit at once.
namespace xyf { namespace mods {
// What one framebuffer holds: while it is this job's screen with the same texts, a picture draws only the dots and the count
// that changed. The caller clears drawn whenever it draws anything else there, and Way::on when it shows another screen.
struct Frame {
    uint32_t drawn, job, title, step; // the job's screen, its texts, its count
    uint32_t place, lamp; // the position (1/256 of a dot), the colour of the dot at it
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
