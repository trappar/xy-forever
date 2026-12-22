// The USB service's composite unit (usb_menu_composite.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_COMPOSITE_HPP
#define XYF_USB_MENU_COMPOSITE_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace xy_forever { namespace usb_menu {
#if defined(XYF_MTP_USB)
const U32 mtp_seen_ms = 5000;
extern U32 last_commands;
extern U32 mtp_ms;
void home_reboot(U32 target);
void usb_begin();
void composite_turn();
bool mtp_traffic();
void mtp_burst();
#endif
}}
#endif
