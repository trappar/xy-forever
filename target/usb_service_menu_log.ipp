// Part of usb_service.cpp, included there at this point: not compiled alone.
// ---- #356: the menu's log (xyf_menu_log.hpp): its RAM slot and its lines ------------------------------------------
// The slot: in B's job region (nothing else claims it), between the job's work and the MTP session's slot
// (usb_service_job_slot.ipp job_work_end), in every mode. RAM only here; usb_service_menu_log_io.ipp reads and writes
// the file. A line costs no storage request: B's loop never waits on A for one.
const U32 menu_log_bytes = 0x10000u, menu_log_area = XYF_JOB_REGION_END - 0x20000u;
#if defined(XYF_MENU_LOG)
namespace mlg = xyf::menu_log;
static_assert(sizeof(mlg::Log) <= menu_log_bytes, "the menu log fits its slot");
mlg::Log& mlog() { return *reinterpret_cast<mlg::Log*>(menu_log_area); }
volatile U32 menu_log_on __attribute__((section(".data"))) = 0;   // begin() ran this boot
U32 menu_log_ms __attribute__((section(".data"))) = 0;            // the last line's time
U32 menu_log_started __attribute__((section(".data"))) = 0;       // the file read and the boot's first lines written
// storage.space v1 (startup readiness) answers busy until then, while storage is ready: a host's first storage steps
// never meet that write.
bool menu_log_starting() {
    return menu_log_on && !menu_log_started && xyf_boot::storage_view() == xyf::menu::storage_ready;
}
void menu_log_add(bool once, const char* a, const char* b, const char* c, const char* d) {
    if (!menu_log_on) return;
    mlg::Log& l = mlog();
    const U32 t = now();
    if (once && mlg::repeated(l, mlg::key_of(a), t)) return;
    const char* parts[4] = {a, b, c, d};
    mlg::add(l, t, parts, 4);
    menu_log_ms = t;
}
#endif
