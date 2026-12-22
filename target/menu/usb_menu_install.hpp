// The USB service's install unit (usb_menu_install.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_INSTALL_HPP
#define XYF_USB_MENU_INSTALL_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace usb_service {
#if defined(XYF_A_STAGE)
struct Rehearsal {
    U32 active, step, pending, cancel, code, token, size, done, kind, crc, started, deadline, word;
    uint32_t expected_ack;
    uint8_t sha[32], observed[32];
};
extern Rehearsal rehearsal;
static inline bool rehearsal_active() { return rehearsal.active != 0; }
#endif
void rehearsal_pump();
#if defined(XYF_A_STAGE)
__attribute__((noinline)) void rehearsal_command(uint8_t seq, const uint8_t* p, U32 length);
#endif
#if !(defined(XYF_A_STAGE))
static inline bool rehearsal_active() { return false; }
#endif
void tfw_check(uint8_t seq, const uint8_t* payload, U32 length);
U32 write_staged(const uint8_t* payload, U32 length, bool uninstall, const uint8_t* previous = nullptr);
// A whole version that starts is on the flash: the one this menu started from, until an install that replaced it did not
// check. While 0 nothing restarts or leaves the menu, which still runs from RAM and can install again.
extern U32 boot_whole;
extern bool uninstall_last; // the last write was an uninstall's: which of the two to repeat
void install_commit(); // the stock writer is about to write sector 0: returns for a good image, or when no whole version is left
void install_mismatch(); // its own read-back found a wrong byte: returns for sector 0's, or when no whole version is left
void install(uint8_t seq, const uint8_t* payload, U32 length, bool uninstall);
}
#endif
