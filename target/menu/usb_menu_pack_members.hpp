// The USB service's pack_members unit (usb_menu_pack_members.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_MEMBERS_HPP
#define XYF_USB_MENU_PACK_MEMBERS_HPP
#include "menu/usb_menu_internal.hpp"
namespace usb_service {
bool pack_path_before(const char* a, const char* b);
U32 pack_import_count();
void pack_import_pump();
void tfw_plan(uint8_t seq, const uint8_t* payload, U32 length);
U32 pack_import_toggle(const char* name, bool enable);
}
#endif
