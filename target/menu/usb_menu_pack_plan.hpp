// The USB service's pack_plan unit (usb_menu_pack_plan.cpp): what the other units use of it.
#ifndef XYF_USB_MENU_PACK_PLAN_HPP
#define XYF_USB_MENU_PACK_PLAN_HPP
#include "menu/usb_menu_internal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
namespace usb_service {
const U32 pack_error = 15, pack_phase_done = 8, pack_phase_failed = 9;
// as a content switch's e_content, phases
enum PackJobStage : U32 {
    pj_idle = 0,
    pj_import,
    pj_link,
    pj_tfw,
    pj_count,
    pj_move,
    pj_tree,
    pj_collect,
    pj_ended,
    pj_take,
    pj_sweep
};
struct PackJob {
    U32 id, op, link, stage, enable, error, code, started_ms, ended_ms, moved;
    U32 later, sweep; // a delete's renames alone; a collect that also removes the deleted packs' folders
    U32 files, removed; // the step's count: the pack's files (its record's; 1: unknown), the ones deleted
    char name[xpk::name_bytes], folder[xpk::name_bytes];
    char from[2][file_engine::max_path], to[2][file_engine::max_path];
    union {
        Tree tree;
        Walk walk; // a firmware's files counted (pj_count), before its tree goes (pj_tree)
    };
};
extern PackJob pack_job;
// a busy window (a close still out) is waited for this long

static inline bool pack_job_latest() { return pack_job.id && pack_job.id == job_counter; }
bool pack_job_running();
void pack_job_end(U32 error, U32 code);
// A pack's record (xyf-pack.json, schema xy-forever.pack): its .tfw's name, whether "runs_on" is "official", whether
// its "sha256" is one, its bytes and files (0 unknown).
struct PackRecord {
    char source[xyf::packs::name_bytes];
    uint8_t runs;
    bool sha;
    uint32_t bytes, files;
};
U32 pack_record_read(const char* id, PackRecord& r);
// What is on the device: the inbox's .tfw files (an official firmware's by its header), the retained and the enabled
// packs that have our records, the enabled ones without (k_foreign: installed some other way). s_ok, or the status of the request that failed; s_busy: not read to the end yet, call
// again (the next pass) with the same a. Each folder is read once, in order, through one open folder (a
// request an entry), for at most pack_scan_ms per call, so the menu loop runs meanwhile (the Content page shows itself
// at once, reading). A scan left between calls keeps its open folder while A's handles last (file_client::mount_epoch:
// an op 8 or 9 ends them; it starts again then); a call for another a starts again too, the open folder closed.
struct PackScan {
    xpk::Actual* into; // the scan's (0: none running)
    U32 root, epoch; // root: the folder being read (0 the inbox, 1 retained, 2 enabled packs)
    uint32_t dir; // its open folder (0: not open yet)
};
extern PackScan pack_scanning;
void pack_scan_end();
U32 pack_scan(xpk::Actual& a);
U32 pack_job_start(U32 op, const xpk::Pack& p, U32 link);
void pack_job_pump();
void pack_job_status(uint8_t seq, U32 want);
}
#endif
