// The USB service's settings unit (usb_menu_settings.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_SETTINGS_HPP
#define XYF_USB_MENU_SETTINGS_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
void config_get(uint8_t seq, const uint8_t* payload, U32 length);
void config_set(uint8_t seq, const uint8_t* payload, U32 length);
U32 prepare_now(const char* request_id, U32 n);
void startup(uint8_t seq, const uint8_t* payload, U32 length);
void menu_converge(uint8_t seq, const uint8_t* payload, U32 length);
}
namespace xy_forever { namespace usb_menu {
extern U32 stored_confirm;
extern xs::Gate confirm_gate;
extern U32 trust_first;
}}
namespace usb_service {
void settings_get(uint8_t seq, const uint8_t* payload, U32 length);
void settings_put(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
