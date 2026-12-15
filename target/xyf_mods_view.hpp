#ifndef XYF_MODS_VIEW_HPP
#define XYF_MODS_VIEW_HPP
#include "xyf_mods.hpp"
#include "ui_pages.hpp"
// Draws the Mods page (#187: the redesigned frame, ui_frame; a full repaint): kind . mod . on/off with the RAM budget in
// the header, a kind's page, a mod's page (xyf_mods.hpp key). draw_progress: the progress screen (#197: the converge
// sequence's, key_ui shows it in place of any page; #187: the prototype's applying screen): the sequence and its step n
// of N, the label of what runs, its detail (phase, percent, count), one striped bar (progress()), the plan's 16
// segments, the bottom line, m1 "stop". Frame remembers what the framebuffer holds: while it holds this job's screen
// with the same texts, a frame draws only the spinner, the bar, the segments (they move every frame: a frozen B shows)
// and a changed detail line over its own background. The caller clears frame.drawn whenever it draws anything else.
// chrome: the USB marks top right, the activity under the bottom line.
namespace xyf { namespace mods {
struct Frame {
    uint32_t drawn, job, title, step; // what the framebuffer holds: the job's screen, its texts, its detail line
};
void draw(uint16_t* fb, const Page& page, const ui::Chrome* chrome, Frame& frame);
// The page's bottom line (0: none): a result or the reading line, else on the list why the toggles cannot be built.
const char* bottom_line(const Page& page);
void draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Frame& frame);
// #418: the uninstall's progress screen in this layout (key_ui draws it): "uninstalling xy forever, step n of N", the
// running part's line, its MB while it reads or writes the OS file (done of total bytes), no stop. The bar is the
// step's: part of parts done before the running one, then its bytes, else (total 0) t / (t + plan_step_ms) of it, t
// the ms since the part began; never lower within a step. ms: the screen's motion.
void uninstall_progress(Progress& p, const char* line, uint32_t step, uint32_t steps, uint32_t part, uint32_t parts,
                        uint32_t done, uint32_t total, uint32_t t, uint32_t ms);
}}
#endif
