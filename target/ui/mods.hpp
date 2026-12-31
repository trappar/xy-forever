#ifndef XYF_MODS_HPP
#define XYF_MODS_HPP
#include <stdint.h>
// The progress screen's model (processor B's menu): the converge sequence's progress (mods_io) and the
// uninstall's, drawn by mods_view (draw_progress). Pure (host-tested, previewed). No stock calls, no division, no
// BSS.
namespace xyf { namespace mods {
// The progress screen: the converge sequence's (mods_io), shown by key_ui from the home menu in place of
// any page (draw_progress). save: save_on while a sequence runs; save_stage: 0 its plan's steps, 1 installing content,
// 2 saving. The job: its phase (job.status), done of total in that phase. The bar: 0..bar_full, never lower than
// before within a step. cancel: STOP asked the running step to stop; note: why STOP did nothing.
struct Progress {
    uint32_t job, job_phase, job_done, job_total;
    uint32_t bar;
    uint32_t save, save_stage, cancel;
    uint32_t reading; // the base's content read (job_done of job_total bytes): its own bar
    // a boot plan's pack step has the screen (its label the title): step_now of steps (0: none), its own bar:
    // its done of total (an import's files, as counted). Counted, the step has a count ("0 of ..." until its
    // total is known); else a moment between counts (the sequence's check, the uninstall's): no count, the bar holds
    uint32_t step_now, steps, counted;
    const char* title; // what runs now: the plan's step (a pack's), else the sequence's ("Saving changes")
    // the sequence ("Applying changes", "First start"), its plan's step plan_now of plan_steps (0: no plan), and
    // the ms progress() last had: the screen's motion (one step about every 200 ms)
    const char* head;
    uint32_t plan_now, plan_steps, ms; // ms: clock::ms(), which the dot's pace is told by too (key_ui_pace.ipp)
    // mb, the count in MiB (job_done of job_total bytes: one large file); fixed, a job that cannot stop (the
    // uninstall's): no "stop"; bar_of: the plan step the bar belongs to (a new step's bar starts at 0); passes, the
    // job's byte passes by phase (bit n: phase n; an OS adoption: its hash, copy and read back over the same file),
    // the step's bar shared among the ones still ahead when the step began (pass_from: the first one it saw)
    uint32_t mb, fixed, bar_of, passes, pass_from;
    // the plan's steps by their expected time (step_times.hpp, ms): the steps before this one, this one's,
    // the whole plan's (0: every step an equal share)
    uint32_t plan_before, plan_weight, plan_total;
    bool setup; // the first start's: its head stays the title, the step beside its number; nothing stops it
    char note[64];
};
static const uint32_t save_on = 1;
enum Effect : uint32_t { effect_none = 0, effect_redraw };
// A key on the progress screen: only STOP (or m1) acts (once), stopping the running step at once, or, in a step
// that goes on to the end, saying so (stop_later); none in the first start's setup. effect_redraw when it changed anything.
Effect progress_key(Progress& progress, uint32_t key, bool pressed);
// STOP while the sequence installs content or while it saves (stage 1, 2): these go on to the plan's end, then
// the menu, no boot. Said (progress.note, on the progress screen); progress.cancel set.
void stop_later(Progress& progress);
// The running step's bar for the fields above at ms (since the sequence started; each plan step its own bar, from
// 0, the screen puts it in the whole plan's: plan_bar): exactly its count's done of total (files, bytes), as the screen
// shows it; a job of several passes over one file (passes): each pass its share of the step's bar. No count yet (its
// total not known, a moment between counts): the bar holds. Never moves back within a step (a total that grows, a
// later job in the same step: the bar holds until the count passes it). Returns progress.bar.
static const uint32_t bar_full = 1000000;
uint32_t progress(Progress& progress, uint32_t ms);
// The bar of the whole plan (0..bar_full): the steps before the running one, then its own bar's share (each
// step's share its expected time's, plan_weight of plan_total, when they are known).
uint32_t plan_bar(const Progress& progress);
// every step of the plan done (its last step's work ended): the whole bar, kept until the next sequence.
void plan_complete(Progress& progress);
// Decimal text of v at out (no division); returns the digits written.
uint32_t decimal(char* out, uint32_t v);
// the uninstall's progress screen in this model (key_ui draws it): "uninstalling xy forever, step n of N", the
// running stage's line, its count (done of total in unit: 2 bytes, in MiB; 1 files; 0 none shown), no stop. The bar is
// the stage's (1-based, step_times.hpp uninstall_ms): done of total (none: it holds), never lower. ms: the frame's time.
void uninstall_progress(Progress& p, const char* line, uint32_t stage, uint32_t done, uint32_t total, uint32_t unit,
                        uint32_t ms);
}}
#endif
