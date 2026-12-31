#ifndef XYF_MENU_VIEW_HPP
#define XYF_MENU_VIEW_HPP
#include "ui/frame.hpp"
#include "ui/menu.hpp"
#include "ui/pages.hpp"
// Draws the page a menu state shows (full repaint). status: Home's
// line (link state, last result); may be null. chrome: the marks, the
// activity line and the build (pages.hpp); may be null.
namespace xyf { namespace menu {
void draw(uint16_t* fb, const State& state, const char* status, const ui::Chrome* chrome);
// The Uninstall page's bar alone, over the page (m2 held).
gfx::Span draw_hold(uint16_t* fb, const State& state, ui::Hold& h);
// What the status box says (0: no box); room: open_xy::problem_bytes.
const char* status_line(const State& state, const char* status, const ui::Chrome* chrome, char* room);
// the OS the Uninstall page says the uninstall restores (out: room for a library entry's name and version).
const char* uninstall_restores(char* out, uint32_t bytes, const State& state);
}}
#endif
