// The USB service's rename job (usb_menu_rename_job.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_RENAME_JOB_HPP
#define XYF_USB_MENU_RENAME_JOB_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
namespace usb_service {
enum RenameWork : U32 { rw_own_mods = 0, rw_test_mods, rw_parked };
struct RenameSlot {
    ContentIo io;
    xyf::records::Replace put;
    U32 id, step, work, error, code;
    U32 at, which, length; // the work's own
    U32 started_ms, ended_ms;
};
static inline RenameSlot& rename_slot() {
    return *XYF_PTR(RenameSlot*, XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes);
}
U32 rename_begin(U32 work);
void rename_pump();
const char* rename_name();
void rename_view(JobView& v);
void rename_status(uint8_t seq, U32 want);
// 0 there, 1 not, -1 the storage failed.
int there(ContentIo& io, const char* path);
// The work, a bounded step a call: 0 more, 1 done, -1 failed.
int test_mods_step(RenameSlot& w); // (usb_menu_test_mods.cpp)
int parked_step(RenameSlot& w); // (usb_menu_parked.cpp)
void test_mods_turn(); // the owner's set back: at the menu's start, and after a test that did not start
bool test_mods_wait(); // that is still due
void parked_turn(); // once, at the menu's start
}
#endif
