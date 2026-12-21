// The USB service's pack_take unit (usb_menu_pack_take.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_TAKE_HPP
#define XYF_USB_MENU_PACK_TAKE_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_pack_plan.hpp"
namespace usb_service {
U32 take_start(const char* id);
U32 take_pump(PackJob& j);
}
#endif
