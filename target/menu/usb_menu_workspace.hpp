// The USB service's workspace unit (usb_menu_workspace.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_WORKSPACE_HPP
#define XYF_USB_MENU_WORKSPACE_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
namespace usb_service {
struct WorkspaceSlot {
    ContentIo io;
    xyf::records::Replace put;
    U32 id, step, length, error, code, which, only_if_exists, write_next;
    U32 mods, swap, to_test; // 1: the mods' swap instead; its step, and whether the test's set comes in
    U32 started_ms, ended_ms;
    char target[xw::id_bytes], from[xw::id_bytes], to[xw::id_bytes];
    char text[xw::max_text + 1];
};
static inline WorkspaceSlot& wslot() {
    return *XYF_PTR(WorkspaceSlot*, XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes);
}
// 0 there, 1 not, -1 the storage failed.
int ws_there(ContentIo& io, const char* path);
int test_mods_step(WorkspaceSlot& w); // (usb_menu_test_mods.cpp) 0 more, 1 done, -1 failed
void test_mods_turn(); // the owner's set back: at the menu's start, and after a test that did not start
bool test_mods_wait(); // that is still due
bool workspace_remove_parked(ContentIo& io, const char* id);
U32 test_mods_begin(bool test); // the swap's job: the owner's set back, then with test the test's in its place
U32 workspace_begin(const char* target, bool only_if_exists = false);
void workspace_pump();
void workspace_view(JobView& v);
void workspace_status(uint8_t seq, U32 want);
bool workspace_is_active(const char* id);
bool ws_needs_swap(const char* id);
}
#endif
