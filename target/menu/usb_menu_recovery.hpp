#ifndef XYF_USB_MENU_RECOVERY_HPP
#define XYF_USB_MENU_RECOVERY_HPP
#include "menu/usb_menu_internal.hpp"
namespace usb_service {
// The latest completed verification on this boot. Missing files are a valid result.
extern U32 recovery_checked, recovery_os, recovery_content;
U32 recovery_begin();
void recovery_command(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
