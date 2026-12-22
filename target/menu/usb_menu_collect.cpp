// XY Forever USB service (usb_menu.hpp): the idle menu's garbage collection on /yaffs2.
#include "menu/usb_menu_collect.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_menu_log.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_transport.hpp"
#include "link/yaffs_collect.hpp"
// yaffs erases a deleted file's blocks only while something writes, a block per write, so writes after a big delete
// are several times slower (yaffs_collect.hpp). Here the menu does it instead, once nobody touched the device for
// collect_quiet_ms: A looks whether it is worth it (no write window), then collects a block per request in one
// window. Every request is left out, so a key waits for nothing; the next key or USB request ends the burst. The
// window then stays for it, as after any write, and closes by the menu's own settle. Once A has nothing left to do it
// is asked again only after another write window closed; any failure ends it for this boot.
namespace usb_service {
namespace {
const U32 collect_quiet_ms = storage_server::window_settle_ms;
U32 collect_due XYF_DATA = 1;     // a window closed since A last said there is nothing to do (the start: not known)
U32 collect_failed XYF_DATA = 0;
U32 collect_out XYF_DATA = 0;     // a step is out
U32 collect_window XYF_DATA = 0;  // the open write window is the collection's: 1, or 2 once something else ran in it
U32 collect_closing XYF_DATA = 0; // its own close is out: no reason to ask A again
U32 collect_from XYF_DATA = 0;    // the last key or USB request, and what told it
U32 collect_keys XYF_DATA = 0xffffffffu, collect_rx XYF_DATA = 0, collect_mtp XYF_DATA = 0;

void collect_answer(const file_client::Reply& r) {
    collect_out = 0;
    if (r.outcome != file_client::done || U32(r.value) >= yaffs_collect::failed) {
        collect_failed = 1;
        if (r.outcome != file_client::done) mounted = file_client::mounted_stale;
        return;
    }
    if (collect_window) writes_ms = now();
    if (r.value == yaffs_collect::finished) collect_due = 0;
}
// A step sent (false), or not sent: this boot is done with it.
bool collect_start_out() {
    collect_out = file_client::collect_start().outcome == file_client::done;
    if (!collect_out) collect_failed = 1;
    return !collect_out;
}
}

void collect_closed() {
    if (!collect_closing) collect_due = 1;
    collect_closing = 0;
    collect_window = 0;
}
void collect_stop() {
    if (collect_out) collect_answer(file_client::left_poll(true));
    if (collect_closing) settle_turn(true);
}
void collect_turn() {
    const U32 mtp = mtp_on ? mslot().steps : 0; // (its requests do not come through the serial receive)
    if (collect_keys != key_ui::result.events || collect_rx != rx_quiet_from || collect_mtp != mtp) {
        collect_keys = key_ui::result.events;
        collect_rx = rx_quiet_from;
        collect_mtp = mtp;
        collect_from = now();
        if (collect_window) collect_window = 2;
    }
    if (collect_out) {
        const file_client::Reply r = file_client::left_poll(false);
        if (r.outcome == file_client::busy) return;
        collect_answer(r);
    }
    if (!writes_due) collect_window = 0;
    if (collect_failed || (writes_due && !collect_window)) return;
    if (!collect_due) {
        if (collect_window != 1) return; // the menu's settle closes it (and reads the library again)
        settle_quiet = 1;
        collect_closing = 1;
        settle_begin();
        return;
    }
    if (now() - collect_from < collect_quiet_ms || boot_sweep != 2 || mounted == file_client::mounted_stale ||
        !xy_forever::usb_menu::menu_log_quiet())
        return;
    if (!collect_window) { // first only a look, in A's read entry
        if (!a_serving() || collect_start_out()) return;
        const file_client::Reply r = file_client::left_poll(true);
        collect_answer(r);
        if (collect_failed || !collect_due) return;
        if (enter_writes() != P::s_ok) {
            collect_failed = 1;
            return;
        }
        collect_window = writes_due = 1;
        writes_ms = now();
    }
    collect_start_out();
}
}
