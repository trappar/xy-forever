#ifndef XYF_PAGES_HPP
#define XYF_PAGES_HPP
#include <stdint.h>
// What every page shares (the pages themselves are frame's): the Chrome and the USB and MTP marks every page
// draws, and scale(). No stock calls, no division helpers.
namespace xyf { namespace ui {
// What every page shows besides its own content. usb: a host is talking serial frames (the USB mark,
// top right); mtp: an MTP command within 5 s or a transfer running (the MTP mark, left of the USB
// mark); activity: what a host command, a job started over USB or MTP is doing ("USB: installing
// XY Forever", "USB: saving changes"; null: nothing), in the status box when nothing nearer has it; version: the release
// version ("v0.1.0") and image: the running image ("image f458e3cc"), on About. A null Chrome: none.
struct Chrome {
    const char* version;
    bool usb;
    const char* activity;
    bool mtp;
    const char* image;
    bool hollow; // the USB mark hollow (usb_pulse.hpp)
    bool mtp_hollow; // the MTP mark hollow: a transfer runs (the same pulse)
    uint32_t battery; // the battery mark (BatteryMark; 0: not known, not drawn), right of the USB mark
    const char* power; // the status box of every page that has nothing nearer to say there (battery.hpp warning)
    bool alarm; // the activity is one not to miss (a change that must be repeated, USB stuck): before all else
    bool tutorial; // the page is a practice copy (tutorial.hpp): its mark left of the battery
};
// The battery mark: how full (1 to battery_steps), whether it charges, whether it is low (battery.hpp mark).
enum BatteryMark : uint32_t { battery_steps = 6, battery_level = 7, battery_charging = 8, battery_low = 16 };
// The marks' sizes (frame.hpp head): the battery, USB and MTP (filled, or outlined in turn while they work), SHIFT.
static const int mark_w = 30, shift_w = 40, mark_h = 14, mark_gap = 4;
// floor(a * b / c) without a hardware/library divide; c == 0 -> 0.
uint32_t scale(uint32_t a, uint32_t b, uint32_t c);
}}
#endif
