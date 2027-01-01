#ifndef XYF_HAND_OVER_HPP
#define XYF_HAND_OVER_HPP
#include <stddef.h>
#include <stdint.h>
#include "platform/hw.hpp"
// After an install the new version starts without a restart: both processors load its image over the running one and jump
// to it (docs/architecture/boot/hand-over.md: the sequence, and the rules every version keeps). Nothing here writes
// storage, the SPI flash or OTP. file_boot_hand_over.ipp: both sides' way to the commit, which is the link's release, as
// before an OS start. Whatever is not as it has to be before it ends in the normal restart.
namespace xy_forever {
namespace hand_over {
typedef uint32_t U32;
// cold_layout.hpp XYF_HAND_OVER_BEGIN: the stub, its stack (down from stack_end) and the record.
static const U32 stub_at = 0x8ac08000u, stub_max = 0x400u, stack_end = 0x8ac0c000u, record_at = 0x8ac0e000u;
static const U32 image_at = 0x8a000000u, module_at = 0x8ab00000u, module_end = 0x8ab88000u, entry_at = 0x11a00000u;
static const U32 image_most = module_end - module_at + 0x1000u; // the module, the jump and their headers
static const U32 record_magic = 0x31484f58u; // "XOH1"
enum State : U32 {
    st_none = 0,
    st_refused = 1, // this start refused, for `reason`: the restart after it says so in its log
    st_jumped = 3, // the stub's, right before its jump
    st_taken = 4, // the start it jumped to
    st_entry = 5 // the stub's: the loader gave another entry; it stands still until a power cycle
};
enum Reason : U32 {
    fine = 0,
    // either side, before anything is stopped
    r_loader = 1, // the stock code under the ROM loader is not what this start checked
    r_heap, // the stock heap is unsound, or reaches the place the image is loaded from
    // A
    r_unmount,
    r_stock, // the stock code that reads the boot partition
    r_partition, // no active one, or unreadable
    r_header,
    r_read,
    r_key,
    r_crc,
    r_image, // not XY Forever's own shape, or another level
    r_user_area, // partition 0 not confirmed
    r_copy,
    // B
    r_link,
    // the new start, once: then the normal restart
    r_timer,
    r_usb,
    r_storage
};
// One per processor, in its own SDRAM. Its first 64 bytes are a rule between versions (the old one's stub writes them, the
// new one reads them).
struct Record {
    U32 magic, state, count, role; // count: hand-overs since the last restart
    U32 reason, fault, spare[2]; // fault: the failure test's (below)
    U32 stub_low, stub_high, jump_low,
        jump_high; // the stub's: CYCLES and CYCLES2 as it began and right before its jump
    U32 loader, entry, mask, syscfg; // the stub's: what the ROM loader returned, the entry, IMASK, SYSCFG
};
static_assert(sizeof(Record) == 64 && offsetof(Record, state) == 4 && offsetof(Record, stub_low) == 32 &&
                  offsetof(Record, jump_low) == 40 && offsetof(Record, loader) == 48 && offsetof(Record, entry) == 52 &&
                  offsetof(Record, mask) == 56 && offsetof(Record, syscfg) == 60,
              "hand_over_stub.s's offsets");
static const U32 item_check = 0x14, item_go = 0x15; // B's command items to A (beside boot.hpp's)
static const U32 go_ms = 3000; // B: from GO to the commit; the image is 0.5 MB

Record& record();
void arrive(U32 role); // first in every start: was this one a hand-over?
bool arrived(); // it was
const char* told(); // B, for the log: how this start came, or why the one before restarted instead; null: a plain start
bool refuse(U32 reason); // noted in the record; false
U32 ready(); // this processor could load an image now
bool own_image(const unsigned char* image, U32 bytes); // XY Forever's own shape, at this version's level
U32 load_next(unsigned char* to, U32& bytes, U32& crc); // A, storage unmounted: what the bootloader would start next
bool place(const unsigned char* from, U32 bytes, U32 crc); // where the stub loads it from
void decide(); // both committed
bool decided();
void go(); // never returns (cold.cpp)
U32 identity(); // usb_menu's identity(), without the five words a USB start writes
bool timer_ok(); // timer 7 is closed, or it ticks: the USB start waits for its ticks without a limit

// The failure test (build mode --xyf-hand-over-faults, never the product): the one step that fails.
enum Fault : U32 {
    f_none = 0,
    f_a_unmount = 1, // A's check: each refused before anything is stopped
    f_a_heap,
    f_a_partition,
    f_a_header,
    f_a_crc,
    f_a_image,
    f_a_user_area,
    f_a_refuses, // after USB stopped: A serves no image
    f_a_silent, // A never answers
    f_b_heap,
    f_b_image, // the image B received is wrong
    f_b_copy,
    f_b_timer, // the new start's: one normal restart
    f_a_storage,
    faults
};
#if defined(XYF_HAND_OVER_FAULTS)
static const U32 item_fault = 0xd0; // + the fault, when it is A's
inline bool fault(Fault which) { return record().fault == which; }
#elif defined(XYF_SIM)
inline bool fault(Fault which) { return ::xyf_sim::hand_over_fault() == which; } // the control's `set hand_over_fault`
#else
constexpr bool fault(Fault) { return false; }
#endif
}
// What the other units do for it, on B.
namespace xyf_boot {
bool hand_over_ready(); // file_boot_b_api.ipp: both processors can; false: nothing was stopped, restart as ever
void choose_hand_over(); // the menu ends for it
}
namespace usb_menu {
static const uint32_t leave_hand_over = 0xffffffffu; // home_pump's value for it (1: the default, 2 + i: entry i)
void hand_over_marker(); // the next start opens the menu and says what was installed, however it comes
bool hand_over_closed(); // the link's session has ended: B may reset
}
}
#endif
