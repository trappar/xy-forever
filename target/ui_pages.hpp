#ifndef XYF_UI_PAGES_HPP
#define XYF_UI_PAGES_HPP
#include <stdint.h>
// What every page shares (the pages themselves are ui_frame's, #187): the Chrome and the USB and MTP marks every page
// draws, and scale(). No stock calls, no division helpers.
namespace xyf { namespace ui {
// What every page shows besides its own content. usb: a host is talking serial frames (the USB mark,
// top right); mtp (188): an MTP command within 5 s or a transfer running (the MTP mark, left of the USB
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
    bool hollow; // the USB mark hollow (xyf_usb_pulse.hpp)
    bool mtp_hollow; // the MTP mark hollow: a transfer runs (the same pulse)
};
// The marks (188): "MTP" and "USB" in black on accent boxes, mark_w x mark_h each, mark_gap apart, the USB
// box's right edge at right, each at a fixed place; a mark that is off is not drawn (both are always
// available; lit only while active). marks_w: the width both take.
static const int mark_w = 23, mark_h = 11, mark_gap = 3, marks_w = 2 * mark_w + mark_gap;
void usb_mark(uint16_t* fb, int right, int y, bool usb, bool mtp, bool hollow = false, bool mtp_hollow = false);
// floor(a * b / c) without a hardware/library divide; c == 0 -> 0.
uint32_t scale(uint32_t a, uint32_t b, uint32_t c);
}}
#endif
