// The USB service's adopt_set_step unit (usb_menu_adopt_set_step.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_ADOPT_SET_STEP_HPP
#define XYF_USB_MENU_ADOPT_SET_STEP_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_adopt.hpp"
namespace usb_service {
// One step of the adoption's content set (#183: cs_entry to cs_folders); any other step: nothing.
void content_set_step(AdoptSlot& a);
}
#endif
