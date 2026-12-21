// Part of usb_service.cpp, included there at this point: not compiled alone.
// ---- The save-time log (xyf_save_log.hpp): the times of the running Save or switch ----------
namespace xl = xyf::save_log;
xl::Times save_times __attribute__((section(".data"))) = {};
volatile U32 save_active __attribute__((section(".data"))) = 0;   // a menu Save holds save_times
void save_lap(U32 part) { xl::lap(save_times, now(), part); }
void save_log_write(bool ok);                                           // after the content switch's slot
#if !defined(XYF_CONTENT_SWITCH)
void save_log_write(bool) {
    save_times.kind = xl::k_none;
    save_active = 0;
}
#endif
#if defined(XYF_CONTENT_SWITCH)
void content_pump();
void config_pump();
void adopt_pump();
void workspace_pump();
#endif
void job_pump() {
    // The slot's job only (#195: job_running() also covers the pack import).
    if (package_active || blob_collecting || job_state != job_busy) return;
#if defined(XYF_CONTENT_SWITCH)
    if (job_kind == uninstall_kind) return; // uninstall_turn owns the outer job
    if (job_kind == 2) return config_pump();                             // the config job
    if (job_kind == 3) return adopt_pump();                              // #178: the stock entry's adoption
    if (job_kind == 4) return workspace_pump();                          // #508: workspace swapper
    if (job_kind) return content_pump();
#endif
}
