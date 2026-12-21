// The USB service's composite unit (usb_menu_composite.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_COMPOSITE_HPP
#define XYF_USB_MENU_COMPOSITE_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace xy_forever { namespace usb_menu {
#if defined(XYF_MTP_USB)
const uint8_t t_mtp_usb = 0x62;
const U32 composite_hello_ms = 20000, mtp_seen_ms = 5000;
extern U32 last_commands;
extern U32 mtp_ms;
void home_reboot(U32 target);
void usb_begin();
void composite_turn();
bool mtp_traffic();
void mtp_burst();
void composite_byte();
void composite_hello();
void mtp_usb_command(uint8_t seq, const uint8_t* payload, U32 length);
#endif
}}
#endif
