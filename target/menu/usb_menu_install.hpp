// The USB service's install unit (usb_menu_install.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_INSTALL_HPP
#define XYF_USB_MENU_INSTALL_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
void tfw_check(uint8_t seq, const uint8_t* payload, U32 length);
U32 write_staged(const uint8_t* payload, U32 length, bool uninstall, const uint8_t* previous = nullptr, U32 code = 0);
// A whole version that starts is on the flash: the one this menu started from, until an install that replaced it did not
// check. While 0 nothing restarts or leaves the menu, which still runs from RAM and can install again.
extern U32 boot_whole;
extern bool uninstall_last; // the last write was an uninstall's: which of the two to repeat
// An install (1) or uninstall (2) failed and the version before is intact: until the menu took its line (install_note),
// or the restart that follows carries it (home_reboot).
extern volatile U32 install_failed;
// A, storage unmounted (boot/hand_over.cpp): the image the bootloader starts next into `to`, read and opened as its reader
// 88a07240 does, with read_boot's limit on every read. A hand_over::Reason. Leaves a boot partition selected.
U32 next_image(uint8_t* to, U32 most, uint32_t& size, uint32_t& crc);
bool user_area(); // partition 0 selected, and the chip says so
void install_commit(); // the stock writer is about to write sector 0: returns for a good image, or when no whole version is left
void install_mismatch(); // its own read-back found a wrong byte: returns for sector 0's, or when no whole version is left
void install(uint8_t seq, const uint8_t* payload, U32 length, bool uninstall);
}
#endif
