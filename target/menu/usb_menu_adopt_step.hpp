// The USB service's adopt_step unit (usb_menu_adopt_step.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_ADOPT_STEP_HPP
#define XYF_USB_MENU_ADOPT_STEP_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_adopt.hpp"
namespace usb_service {
void adopt_step(AdoptSlot& a);
}
#endif
