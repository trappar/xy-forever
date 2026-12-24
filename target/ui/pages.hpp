#ifndef XYF_PAGES_HPP
#define XYF_PAGES_HPP
#include <stdint.h>
// What every page shares (the pages themselves are frame's): the Chrome and the USB and MTP marks every page
// draws, and scale(). No stock calls, no division helpers.
namespace xyf { namespace ui {
// What every page shows besides its own content. usb: a host is talking serial frames (the USB mark,
// top right); mtp: an MTP command within 5 s or a transfer running (the MTP mark, left of the USB
// mark's place); activity: what a host command, a job started over USB or MTP is doing ("USB: installing
// XY Forever", "USB: saving changes"; null: nothing), on the home page right-aligned under the marks, on the other pages
// in place of the hint line; version: the release version ("v0.1.0"), on the home page only; image: the
// running image ("image f458e3cc"), on the Info page. A null Chrome: none.
struct Chrome {
    const char* version;
    bool usb;
    const char* activity;
    bool mtp;
    const char* image;
    bool hollow; // the USB mark hollow (usb_pulse.hpp)
    bool mtp_hollow; // the MTP mark hollow: a transfer runs (the same pulse)
    uint32_t battery; // the battery mark (BatteryMark; 0: not known, not drawn), right of the USB mark
    const char* power; // the bottom line of every page that has nothing more urgent to say there (battery.hpp warning)
};
// The battery mark: how full (1 to battery_steps), whether it charges, whether it is low (battery.hpp mark).
enum BatteryMark : uint32_t { battery_steps = 6, battery_level = 7, battery_charging = 8, battery_low = 16 };
// The marks: "MTP" and "USB" in black on accent boxes, then the battery, whose right edge is at right; as tall as the shift
// mark. Each has its fixed place: a mark that is off is not drawn and nothing moves (USB and MTP are always available, lit
// only while active). marks_w: the width all three take.
static const int mark_w = 30, battery_w = 28, mark_h = 14, mark_gap = 4,
                 marks_w = 2 * mark_w + battery_w + 2 * mark_gap;
void marks(uint16_t* fb, int right, int y, const Chrome& chrome);
// floor(a * b / c) without a hardware/library divide; c == 0 -> 0.
uint32_t scale(uint32_t a, uint32_t b, uint32_t c);
}}
#endif
