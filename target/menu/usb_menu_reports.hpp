// The USB service's reports unit (usb_menu_reports.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_REPORTS_HPP
#define XYF_USB_MENU_REPORTS_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
void package_list(uint8_t seq, const uint8_t* payload, U32 length);
void report_turn();
void state_get(uint8_t seq, const uint8_t* payload, U32 length);
void storage_space_product(U32 a, U32 b, U32& hi, U32& lo);
void storage_space(uint8_t seq, const uint8_t* payload, U32 length);
void battery_get(uint8_t seq, const uint8_t* payload, U32 length);
void menu_tutorial(uint8_t seq, const uint8_t* payload, U32 length);
void package_turn();
void package_session(uint8_t seq, const uint8_t* payload, U32 length);
void job_status(uint8_t seq, const uint8_t* payload, U32 length);
void job_cancel(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
