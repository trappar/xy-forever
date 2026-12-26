// The USB service's stream unit (usb_menu_stream.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_STREAM_HPP
#define XYF_USB_MENU_STREAM_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
extern volatile U32 stream_ending;
bool mtp_busy();
bool uploading();
void stream_turn();
void upload_drop(); // a restart ends an upload cut short
void stream_settle();
void write_begin(uint8_t seq, const uint8_t* payload, U32 length);
void write_data(uint8_t seq, const uint8_t* payload, U32 length);
void write_end(uint8_t seq);
extern volatile U32 hash_active;
void hash_suspend();
void hash_turn();
void hash_file(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
