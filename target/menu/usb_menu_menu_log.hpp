// The USB service's menu_log unit (usb_menu_menu_log.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_MENU_LOG_HPP
#define XYF_USB_MENU_MENU_LOG_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
// ---- the menu's log (menu_log.hpp): its RAM slot and its lines ------------------------------------------
// The slot: in B's job region (nothing else claims it), between the job's work and the MTP session's slot
// (usb_menu_job_slot.cpp job_work_end), in every mode. RAM only here; usb_menu_menu_log.cpp reads and writes
// the file. A line costs no storage request: B's loop never waits on A for one.
const U32 menu_log_bytes = 0x10000u, menu_log_area = XYF_JOB_REGION_END - 0x20000u;
bool menu_log_starting();
void menu_log_add(bool once, const char* a, const char* b, const char* c, const char* d);
}
namespace xy_forever { namespace usb_menu {
void menu_log_turn();
bool menu_log_saving(); // a plan's write is under way, its file maybe open: the jobs wait
void menu_log_read(uint8_t seq, const uint8_t* payload, U32 length);
}}
#endif
