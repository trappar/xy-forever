// The USB service's uninstall unit (usb_menu_uninstall.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_UNINSTALL_HPP
#define XYF_USB_MENU_UNINSTALL_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_pack_list.hpp"
namespace usb_service {
// The confirmed Settings action and USB command share this job. A preview names the OS by names and sizes
// (usb_menu_look.ipp). The confirmed job reads and hashes everything once, before it changes anything. B owns the staged bytes and
// pumps it without a host. Up to the verified stock boot write the boot partition is untouched
// and the manager tree remains available. Only after read-back may that tree be removed.
// it restores the best OS there is: stock OS 1.2.1 (any verified recovery source), else the library's
// `previous` entry (the OS the device ran when XY Forever was installed) with that entry's content, else the `upgrade`
// entry (upgrade/'s other OS; the content as it is). That image must
// hash as its manifest records and pass the same structure check; the official content's tidy is for OS 1.2.1 only.
enum UninstallStep : U32 {
    un_idle,
    un_root,
    un_tmp,
    un_check,
    un_looking,
    un_checking,
    un_source,
    un_read,
    un_restore,
    un_switching,
    un_tidy,
    un_tidying,
    un_workspace,
    un_workspacing,
    un_root_check,
    un_root_read,
    un_make,
    un_copy,
    un_back,
    un_publish,
    un_close,
    un_hash_stage,
    un_flash,
    un_fat_remove,
    un_count,
    un_remove,
    un_leftovers,
    un_sync,
    un_done,
    un_discard,
    un_failed
};
struct UninstallJob {
    UninstallStep step;
    U32 id, started, ended, at, crc, code, skip;
    U32 steps; // done so far (job.status), without a content job's it waits for
    U32 from, differs; // the copy read (uninstall_sources); a stock copy was there and not stock 1.2.1
    U32 bytes;         // the image restored: its bytes and SHA-256, stock (OS 1.2.1) or the previous entry
    bool stock, preview, complete, live_stock, live_previous;
    bool closed; // the Uninstall page, whose check this is, was left
    bool look;   // a preview by names and sizes alone (usb_menu_look.ipp): what it offers is not verified
    bool os;     // OS 1.2.1 was found (complete: its factory set too)
    bool back;   // un_flash: the image is written, now read back
    bool page;   // the Uninstall page's confirmed hold: a changed offer goes back to that page
    U32 token;
    uint8_t sha[32];
    // the OS it restores as the Firmware page names it ("OP-XY 1.2.1", "Open-XY 0.0.8"), and the line on
    // screen that names it ("Restoring OP-XY 1.2.1 content"; named(): two in turn, so each new one is a new pointer
    // for the screen's change checks)
    char name[96], said[2][128];
    U32 said_at;
    U32 removed; // XY Forever's files unlinked (of walk.files, counted first)
    U32 mods; // /yaffs2/open-xy/ when the job began: 0 none, else its kind + 1
    int fd;
    bool manager, root_image, content, dismissed, own_mods; // own_mods: they are back (un_workspace)
    const char* detail;
    // its end on the screen: the title, what is so, what to do next (0: a line of the caller's). os_written: the OS it
    // restores is installed, so what fails after that is no failed uninstall.
    const char *said_title, *said_end, *said_next;
    char end[128];
    bool os_written;
    const char* stock_id; // the exact 1.2.1 entry chosen for the content check
    char upload[file_engine::upload_bytes];
    Tree tree;
    Walk walk;
    ContentIo io;
};
extern UninstallJob uninstall_job;
bool uninstall_active();
bool uninstall_owned();
U32 uninstall_begin(bool preview, U32 token, bool look = false); // look: by names and sizes, when that can tell
U32 uninstall_choice(U32 id);
bool uninstall_reoffered(U32 id); // the page's uninstall id ended with another offer, nothing changed
void uninstall_check_close(U32 id); // the page left: its check id ends at the next safe step, nothing else does
bool uninstall_check_closed();
void restore_command(uint8_t seq, const uint8_t* payload, U32 length);
bool uninstall_check_yield(const uint8_t* payload, U32 length);
void uninstall_command(uint8_t seq, const uint8_t* payload, U32 length);
U32 uninstall_at(uint32_t& done, uint32_t& total, uint32_t& unit);
void uninstall_view(JobView& v);
void uninstall_status(uint8_t seq, U32 want);
#if defined(XYF_UNINSTALL_REHEARSAL)
const U32 uninstall_restart = reboot_menu;
#endif
#if !(defined(XYF_UNINSTALL_REHEARSAL))
const U32 uninstall_restart = reboot_os;
#endif
bool uninstall_turn();
}
#endif
