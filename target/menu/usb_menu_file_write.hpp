// The USB service's file_write unit (usb_menu_file_write.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_FILE_WRITE_HPP
#define XYF_USB_MENU_FILE_WRITE_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
U32 enter_writes();
void file_change(uint8_t type, uint8_t seq, const uint8_t* payload, U32 length);
void file_rename(uint8_t seq, const uint8_t* payload, U32 length);
void file_copy(uint8_t seq, const uint8_t* payload, U32 length);
void file_write(uint8_t seq, const uint8_t* payload, U32 length);
void read_stream_forget();
void read_stream_turn();
void read_stream(uint8_t seq, const uint8_t* payload, U32 length);
bool transfer_held();
void list_end();
void list_turn();
void list_dir(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
