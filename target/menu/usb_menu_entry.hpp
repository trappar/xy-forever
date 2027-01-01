// The USB service's entry unit (usb_menu_entry.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_ENTRY_HPP
#define XYF_USB_MENU_ENTRY_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
namespace xy_forever { namespace usb_menu {
extern volatile U32 usb_off;
#if defined(XYF_MTP_USB)
extern volatile U32 usb_deferred;
extern volatile U32 usb_deferred_ms;
// since when (USB mode read first)
const U32 usb_settings_ms = 3000;
#endif
extern volatile U32 host_framed;
extern volatile U32 host_frame_ms;
extern volatile U32 serial_ms;
extern volatile U32 host_change;
extern volatile U32 host_change_ms;
extern volatile U32 install_line;
extern volatile U32 installed;
// this boot's last INSTALL ended well (home_reboot)
enum HostLine : U32 {
    line_none = 0,
    line_install,
    line_uninstall,
    line_default,
    line_content,
    line_save,
    line_work,
    line_files
};
const char* host_line(U32 line);
U32 request_gate(uint8_t type, const uint8_t* payload, U32 length);
U32 change_line(U32 type);
bool starts_change(U32 type);
#if defined(XYF_CRASH_TRIGGER)
// diag.crash (0x63; dev, test build xyf-crash-trigger only, never the product; not in the published spec, so in
// no build's cmds): one chosen fault on B while the menu has the screen, to see the crash screen
// (key_ui_crash.ipp) on real faults. Request: u8 kind: 1 EXCPT, 3 undefined instruction, 4 read of unmapped
// memory (scripts/device/crash_trigger.py). Any other payload, none and 2 included: unsupported (2 was a misaligned
// read, dropped: misaligned reads do not fault on B, docs/hardware/boot.md).
// Refused busy while A's read-write window may be open: a write's window B has not closed yet (writes_due), its
// close still out (closing), the last close lost on the link (mounted stale), a job, MTP traffic or an upload
// under way. Refused state when the vector is not armed. Else the ok reply goes out (50 ms, as REBOOT) and the
// fault happens here, in the menu loop: no storage, no reset; B halts on the crash screen until a power cycle.
const uint8_t t_crash = 0x63;
void crash_command(uint8_t seq, const uint8_t* payload, U32 length);
#endif
#if defined(XYF_HAND_OVER_FAULTS)
// diag.hand_over_fault (0x66; dev, test build xyf-hand-over-faults only, never the product; not in the published spec): the
// one step that fails at the next start without a restart (boot/hand_over.hpp Fault; 0: none). Request: u8 fault.
const uint8_t t_hand_over_fault = 0x66;
void hand_over_fault(uint8_t seq, const uint8_t* payload, U32 length);
#endif
// what settings.json holds, never B's unsaved pick on the page), the first serial request of a connection but hello
// opens the question "Let this computer control your OP-XY?" (key_ui draws it; trust_prompt) and is refused with
// waiting, as is every request while it asks: nothing is held, the host retries. A real m4 trusts the computer, a
// real m1 refuses every request (declined; the question band's keys); injected keys (diag.key) never answer (confirm_key). There is no time
// limit. The answer lasts until the cable is unplugged or the device restarts: closing and reopening the port keeps
// it. Unplugging is seen as a USB bus reset, which every new connection starts with (usb_connection). MTP stays open,
// so the MTP tunnel (diag.mtp, the same session over serial) is never refused. In a boot that runs the
// first start's setup (trust_first) the connection is allowed without asking (the computer that just installed XY
// Forever finishes it), a question already open closing; once that connection ends the next one is asked as before.
enum Trust : U32 { trust_none = 0, trust_asking, trust_allowed, trust_refused };
extern U32 trust_state;
void trust_check();
U32 trust_refuses(U32 type);
void trust_turn();
bool serial_refuses(U32 type);
}}
#endif
