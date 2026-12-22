// The idle menu's garbage collection on /yaffs2 (usb_menu_collect.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_COLLECT_HPP
#define XYF_USB_MENU_COLLECT_HPP
#include "menu/usb_menu_internal.hpp"
namespace usb_service {
void collect_turn();
// Something else needs the storage: the step (or the collection's own window close) still out is awaited.
void collect_stop();
// A write window closed: files may have been deleted in it, so A is asked again once the menu is quiet.
void collect_closed();
}
#endif
