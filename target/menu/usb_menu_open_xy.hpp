// The USB service's open_xy unit (usb_menu_open_xy.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_OPEN_XY_HPP
#define XYF_USB_MENU_OPEN_XY_HPP
#include "menu/usb_menu_internal.hpp"
namespace xy_forever { namespace usb_menu {
// One pass (settings_view's): the mods read, a switch saved; why one can't be in line. True: draw again.
bool open_xy_step(xyf::menu::State& s, const char*& line);
}}
#endif
