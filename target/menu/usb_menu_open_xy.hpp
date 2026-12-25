// The USB service's open_xy unit (usb_menu_open_xy.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_OPEN_XY_HPP
#define XYF_USB_MENU_OPEN_XY_HPP
#include "menu/usb_menu_internal.hpp"
namespace xy_forever { namespace usb_menu {
// One pass (settings_view's): the mods read, a change saved; the line about a failed save in line. True: draw again.
bool open_xy_step(xyf::menu::State& s, const char*& line);
bool open_xy_waiting(); // a change not written yet, as settings_waiting
void open_xy_now();     // written at the next pass, as settings_now
}}
#endif
