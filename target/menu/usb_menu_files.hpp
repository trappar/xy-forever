// The USB service's files unit (usb_menu_files.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_FILES_HPP
#define XYF_USB_MENU_FILES_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
void read_file(uint8_t seq, const uint8_t* payload, U32 length);
U32 mount_ready();    // file_client's, for this service's mount
// A answers file requests (a_serving) and its partition is mounted: s_ok, else why not.
U32 reach_storage();
// file_client::read_file with this service's mount: a whole file (larger than capacity: s_too_large), or a file's first
// bytes, at most capacity.
U32 read_whole(const char* path, void* out, U32 capacity, uint32_t& bytes);
U32 read_first(const char* path, void* out, U32 capacity, uint32_t& bytes);
extern volatile U32 home;
extern volatile U32 home_greeted;
extern volatile U32 menu_usb;
void say(const char* a, const char* b = "", const char* c = "", const char* d = "");
void screen(uint8_t seq, const uint8_t* payload, U32 length);
void peek(uint8_t seq, const uint8_t* payload, U32 length);
void put_begin(uint8_t seq, const uint8_t* payload, U32 length);
void put_data(uint8_t seq, const uint8_t* payload, U32 length);
bool sha_equal(const uint8_t* a, const uint8_t* b);
bool sha_of(const uint8_t* data, U32 n, xyf_core::hash::Digest& digest);
bool sha_is(const uint8_t* data, U32 n, const uint8_t* want);
const xyf::catalog::Item* catalog_item(const char* id);
void put_end(uint8_t seq);
U32 validate_image(U32 size, bool uninstall, const uint8_t* previous = nullptr);
const U32 boot_none = 0, boot_unread = 3; // boot_partition()'s besides 1 and 2
bool read_boot(U32 sector, U32 count);
U32 boot_partition();
U32 verify(U32 size, U32 crc);
extern volatile U32 writes_due;
extern volatile U32 writes_ms;
extern volatile U32 closing;
extern U32 settle_quiet;
bool uninstall_active();
extern bool uninstall_close_failed;
void settle_writes(bool catalog = true);
void settle_begin();
void settle_turn();
void settle_job();
void frame_id(char* out, const char* id, U32 n);
U32 content_begin(const char* id, bool menu, bool write_default = true);
bool content_pending(const char* id);
void pack_scan_end();
U32 default_commit(U32 hash);
U32 prepare_now(const char* request_id, U32 n);
U32 library_boot(uint8_t seq, const uint8_t* payload, U32 length);
}
#endif
