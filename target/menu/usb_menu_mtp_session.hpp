// The USB service's mtp_session unit (usb_menu_mtp_session.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_MTP_SESSION_HPP
#define XYF_USB_MENU_MTP_SESSION_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
namespace usb_service {
static inline ms::Session& mslot() { return *XYF_PTR(ms::Session*, mtp_slot); }
const uint8_t t_mtp_tunnel = 0x61;
extern volatile U32 mtp_pass_ms;
extern volatile U32 mtp_on;
bool mtp_busy();
const char* unit_serial();
U32 session_enter();
void mtp_pump();
#if defined(XYF_MTP_USB)
bool mtp_live();
uint32_t h_deliver(const uint8_t* data, uint32_t n);
uint32_t h_pending();
uint32_t h_length();
uint32_t h_take(uint8_t* out, uint32_t n);
bool h_idle();
void h_cancel(bool reset);
uint16_t h_status();
const xyf::mtp_usb::Handler mtp_handler = {h_deliver, h_pending, h_length, h_take, h_idle, h_cancel, h_status};
#endif
void mtp_tunnel(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
