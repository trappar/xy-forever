#ifndef XYF_MODS_VIEW_HPP
#define XYF_MODS_VIEW_HPP
#include "xyf_mods.hpp"
#include "ui_pages.hpp"
// Draws the Mods page (#187: the redesigned frame, ui_frame; a full repaint): kind . mod . on/off with the RAM budget in
// the header, a kind's page, a mod's page (xyf_mods.hpp key). draw_progress: the progress screen (#197: the
// converge sequence's, key_ui shows it in place of any page): one bar for the whole sequence (progress()), the
// step under it, the percentage, the footer. Frame remembers what the
// framebuffer holds; while it holds this job's progress screen only the parts that changed are drawn (the
// bar's new part, a changed text line over its own background), never a full-screen or full-bar repaint.
// The caller clears frame.drawn whenever it draws anything else. chrome: the USB mark in the title bar and
// the activity line in place of the hint line (on the progress screen: the line below the footer), both
// redrawn alone when only they changed; the build is not shown here.
namespace xyf { namespace mods {
struct Frame {
    uint32_t drawn, job, title, bar_px, step, percent, done, total, footer, usb;
    const char* activity;
};
void draw(uint16_t* fb, const Page& page, const ui::Chrome* chrome, Frame& frame);
// The page's bottom line (0: none): a result or the reading line, else on the list why the toggles cannot be built.
const char* bottom_line(const Page& page);
void draw_progress(uint16_t* fb, const Progress& progress, const ui::Chrome* chrome, Frame& frame);
}}
#endif
