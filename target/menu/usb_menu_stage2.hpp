// The USB service's stage2 unit (usb_menu_stage2.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_STAGE2_HPP
#define XYF_USB_MENU_STAGE2_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
extern volatile U32 s2_tried;
__attribute__((noinline)) void stage2_load();
void stage2_turn();
bool stage2_loaded(); // a request type stage 1 does not answer may be stage 2's
bool stage2_command(uint8_t type, uint8_t seq, const uint8_t* payload, U32 length);
U32 stage2_hello(uint8_t* p, U32 n, U32 room);
}
#endif
