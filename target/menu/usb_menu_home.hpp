// The USB service's home unit (usb_menu_home.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_HOME_HPP
#define XYF_USB_MENU_HOME_HPP
#include "menu/usb_menu_internal.hpp"
namespace xy_forever { namespace usb_menu {
void home_reboot(U32 target);
}}
namespace usb_service {
void pack_import_usb_turn();
}
#endif
