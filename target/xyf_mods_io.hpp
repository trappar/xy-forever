#ifndef XYF_MODS_IO_HPP
#define XYF_MODS_IO_HPP
#include <stdint.h>
#include "xyf_mods.hpp"
#include "xyf_menu.hpp"
#include "xyf_pack_plan.hpp"
// The Mods page's work on processor B : reads the newest complete mod package generation
// under /yaffs2/xy-forever/mods/ through B's timed file client (read-only; one bounded request per step,
// steps for at most slice_ms per menu-loop pass, so USB and the screen stay live), and starts, follows
// and cancels the job through the USB service's own mods.apply start (usb_service mods_start). The page
// writes nothing itself: every write is a job's (the build under tmp/job-<id>/, then its commit into the library;
// the saved selection, config.json, by the config job).
// The product build only (one link session and the job); elsewhere the menu says "not available".
#if defined(XYF_ONE_SESSION) && defined(XYF_USB_FILE_WRITE)
#define XYF_MODS_PAGE 1
#endif
namespace xy_forever { namespace mods_io {
static const uint32_t slice_ms = 8, redraw_ms = 150, quiet_ms = 1000, read_bytes = 2048;
static const char root[] = "/yaffs2/xy-forever/mods";
#if defined(__bfin__) && defined(XYF_MODS_PAGE)
// The page (kept for the whole boot: the toggles stay across visits).
xyf::mods::Page& page();
// The menu opened the page: reads the packages unless a complete list is already held.
void open();
// A Settings page is shown (every pass): the reading starts as open() does when it is not running or
// done (pump(true) then carries it; its base says whether Mod memory can be the 4 MiB layout). memory_flip: Mod
// memory's other value set (#187: its value's knob; also while it cannot change): the pending choice flipped, or the
// line saying why not (xyf::mods::flip_memory).
void prepare();
const char* memory_flip();
// A key while the page is shown (xyf::mods::key). #197: a flip (a toggle; memory_flip; unknown bases) is saved at
// once: config.json (mods=, the inputs beside it; what is built stays) is written by the config job at a quiet moment,
// quiet_ms after the last flip, so the menu never waits and quick flips make one write (pump). saving: that write runs.
xyf::mods::Effect key(uint32_t key, bool pressed);
bool saving();
// One slice of the page's work, every menu-loop pass (shown: the page is on screen; when it is not, an
// open folder is closed and the reading stops; a running job is still followed). Nonzero: draw again (the page or the
// progress screen changed; #416: the progress screen's motion is key_ui's, every frame_ms).
uint32_t pump(bool shown);
// The longest pump pass this boot (ms).
uint32_t longest_ms();
// The saved configuration (xyf_config.hpp; read once the menu runs) and the converge sequence (#197,
// xyf_converge.hpp). menu_state: the menu's view of it (pending: the plan of the saved inputs is not empty, or a flip
// is not written yet; continue_note: why the selection cannot be built; continue_label with "(rebuild)" or "(to apply)"
// from that plan; safe_label, safe_restore; memory and memory_pending, the Mod memory row); true when the home row's
// text, the safe-mode row or the Mod memory row changed.
// converge_begin(why) converges to the saved inputs and boots (a flip not written yet is written first): why_apply,
// as they are (PLAY on the first row with "(to apply)" or "(rebuild)"); why_safe, "Boot without mods" (safe=1: the
// base with its official content, the selection kept); why_restore, "Restore Open-XY" (safe=0: the saved setup back,
// built again when the slot no longer holds it); why_power_on, as they are (a plain power-on A doubted: xyf_boot
// take_converge). Only the operations the plan needs run, on the progress screen (progress(); converging() while it
// is up), never on the Mods page: its list, its toggles and the home row stay. Each success ends by storing the
// fingerprint (xyf_converge.hpp mark_path) when the stored one differs.
// progress_key: a key there (STOP cancels a build). converge_state: converge_running, then converge_boot (boot the
// default: the desired state) or converge_failed (converge_reason; the default unchanged); converge_done: taken.
// why_adopt (#178, #289): the first start's setup (onboarding), from the menu once its record is read: no official
// entry in the library (a fresh install, PLAY held or not: A's doubt_onboard opens the menu), or the setup's record
// (xyf_converge.hpp setup_path) says it is running (a power cut stopped it). Its steps (job.status' plan, the menu
// log): the setup's record "running", the stock OS checked and copied in (xyf_mods_save.ipp adopt), its content set
// written (content.sha256, firmware.version), the content packs read, the base saved in the record (the default, the
// fingerprint); it ends in converge_note (no boot: the menu stays) and setup_ended: true once, then key_ui ends it
// (usb_service setup_end: its record "done").
// Each step skips what is done, so a cut setup resumes. Every other why adopts too when the check finds nothing to
// boot. why_tidy (#334, #289): from the menu at an older install's start: the content cleanup, the base's content set
// (an entry the earlier web install left without one), or an entry with no record and no default made the default;
// then converge_note, nothing else applied, no boot. Every why but a boot once writes the base's missing content set
// first (check(): a refusal skips it; the build asks again).
// why_once (#204, converge_once): library entry id booted once with its own content, the saved inputs, the default and
// the fingerprint unchanged: its content switch (a job; its journal ends when it succeeds), then converge_boot with
// converge_entry() its catalog index (~0u for every other why: the default). The next plain power-on finds the default's
// content missing and converges back (xyf_converge.hpp doubt_content). s_not_found: no such entry; s_state: no os.ldr.
// why_resume (#291): from the menu once the library is served, when the plan's record (xyf_converge.hpp
// plan_running_text) says a plan did not finish (STOP, or a cut): the menu opened first (PLAY held, Menu at power-on
// Always); a plain power-on resumes it as why_power_on (the record is not the fingerprint: A doubts). Each step skips
// what is done; a build and a pack import go on from their recorded progress. It ends in converge_note: the menu
// stays. STOP in any plan leaves the record (stopped(): the next start goes on); STOP in a step that goes on to the
// end (the library commit, installing content, saving) ends the plan there, then converge_note, no boot. A failure
// replaces the record (plan_failed_text): a failing plan does not run again by itself.
enum Why : uint32_t {
    why_apply = 0,
    why_safe,
    why_restore,
    why_power_on,
    why_adopt,
    why_once,
    why_tidy,
    why_resume,
    why_persist
};
enum ConvergeState : uint32_t { converge_idle = 0, converge_running, converge_boot, converge_failed, converge_note };
bool menu_state(xyf::menu::State& app);
void converge_begin(uint32_t why, uint32_t doubt = 0); // doubt: why_power_on's (A's Doubt bits, #507)
bool converging();
// #455: the progress screen shows (converging() is true): the plan is known and has work worth showing (a pack or
// firmware step, a build, installing content), or the sequence is a long one before its plan (the setup, a resume, a
// content set). Converging without it, key_ui draws nothing (xyf_screen.hpp held): the screen stays as it was.
bool progress_shown();
// #456: a sequence runs that ends in a boot (not the setup, the start's checks, a resume, a save, a STOP's end): no
// new USB activity meanwhile (usb_service boot_running).
bool booting();
bool saving_startup();
// #470: a change taken and not written yet (a flip of the page's own, a pack change, a USB config.set's): a boot
// converges to write it first (key_ui: PLAY's continue_boot taken after a key becomes apply).
bool unsaved();
// #508: workspaces enabled and workspace-state.json does not match the default entry: continue_boot converges.
bool workspace_mismatch();
const xyf::mods::Progress& progress();
// #416: the progress screen's frame: the bar and the motion as of now (key_ui draws it every frame_ms while a plan runs).
const xyf::mods::Progress& progress_now();
xyf::mods::Effect progress_key(uint32_t key, bool pressed);
uint32_t converge_state();
const char* converge_reason(bool* passes = 0); // #413: passes: a note only for information
void converge_done();
bool setup_ended();
uint32_t converge_once(const char* id, bool content);
uint32_t converge_entry();
// #204, usb_service's menu.converge: request (mode 1: converge_begin(why_apply) and boot, as PLAY on the first row;
// mode 2: converge_once(id, content: false for library.boot, whose entry has its content), mode 3: save the base and
// stay for USB readback): s_ok started; s_busy while a sequence runs or a job holds the storage; s_link, A not
// serving; converge_once's statuses. converge_report: state (0 idle, 1 running, 2 it ended without booting: reason,
// 3 booting: the menu closes on its next pass), job (the job running now, or the last: job.status), reason.
struct ConvergeView {
    uint32_t state, job;
    const char* reason;
};
uint32_t converge_request(uint32_t mode, const char* id, bool content);
void converge_report(ConvergeView& v);
// #26, usb_service's config.get and config.set: the saved inputs over USB. config_view reads the record fresh (s_ok;
// s_busy while the sequence runs or a job holds the storage; else the read's status): record (1: saved), count, flags
// (bit 0 the 4 MiB layout, bit 1 safe mode, bit 2 an unknown base allowed), saving (1: a flip waits for its quiet
// moment or is written; 2: its write failed), base, generation, the mods= line (mods, mods_bytes; in the page's buffer
// until the next pass). config_set: a flip on the page with the toggles, Mod memory and safe mode given (flags as
// config_view's; mods a comma list of the record's mods= names). It reads the package list again first (s_busy until
// it is, for the request whose CRC-32 is crc: the same request again), checks the selection can be built (s_refused,
// reason as the page says it) and sets it (s_ok): written at the next quiet moment (pick_step). Never a build.
// Version 2 (#290): packs, the saved pack inputs as the record's text view has them (packs=, then
// deleted=; xyf_pack_plan.hpp inputs_ok), and packs_saving (1: a pack change waits for its quiet moment or is written).
// config_set_packs: config_set, then (s_ok only) packs replace the choice and the delete marks, written at a
// quiet moment as pack_save's; base must be config_view's (s_refused: another base is saved now), packs inputs_ok
// (s_bad_request), under pack_view's size (s_refused).
struct ConfigView {
    uint32_t record, count, flags, saving, mods_bytes, packs_saving;
    const char* base;
    const char* generation;
    const char* mods;
    const char* packs;
};
uint32_t config_view(ConfigView& v);
uint32_t config_set(uint32_t flags, const char* mods, uint32_t crc, const char*& reason);
uint32_t config_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, uint32_t crc,
                          const char*& reason);
// #290: content packs as saved inputs (xyf_pack_plan.hpp). pack_save: a pack turned on or off for the saved base, or
// marked for deletion (the boot plan deletes it; #413: its on or off stays saved, so taking the mark away, keep, puts
// it back as it was), by its name (its folder, or its .tfw in the inbox).
// Saved to config.json at a quiet moment, quiet_ms after the last change, as a Mods page flip is; the boot plan does
// the work (converge_begin, a power-on that doubts). s_ok; s_busy: the record is not read yet or a sequence runs (ask
// again); s_state: no base to save it for; s_too_large: the lists do not fit; s_bad_request: not a pack name.
// #424: found, a pack without our records (in content/dlc, put there some other way): off saves it in the off list
// (the plan takes it over, then turns it off), on takes it out again.
enum PackSave : uint32_t { pack_on = 1, pack_off, pack_delete, pack_keep }; // keep: the delete mark taken away (#293)
uint32_t pack_save(uint32_t what, const char* name, bool found = false);
// #407: catalog entry index (the Firmware page's knob 2) saved as the base the next boot starts (config.json base=,
// written as a pack_save is); m4 then converges to it: its content put back, it made the default, it boots.
void base_pick(uint32_t index);
// #457: a prepared pick (config.boots_next) of a base picks it too, as the Firmware page's knob 2 does (a saved record's base outranks
// the default: without the pick it would still boot the old one). A mod set or an unknown id picks nothing.
void base_pick_id(const char* id);
// #457: config.boots_next, the Firmware page's knob 2 over USB: library entry id picked as base_pick does (it changes
// nothing else now). s_ok; s_not_found: no entry has the id; s_state: not a base, or marked for deletion (knob 2
// refuses it too); s_busy: a sequence runs (base_pick would drop the pick).
uint32_t boots_next(const char* id);
// The Firmware page's m4: catalog entry index marked for deletion (saved as a pack's delete mark: its id among
// config.json's desired.deleted; the next boot's plan deletes it and frees its space), or the mark taken away again.
// 0 done; else why not (the firmware that runs, boots next, the default and OP-XY 1.2.1 stay; busy).
const char* base_mark(uint32_t index);
// Whether a pack (its folder, or its .tfw) is marked for deletion: the menu's Content page shows it marked at once.
bool pack_marked(const char* name);
// A delete mark taken away (saved as pack_save does) where it no longer means the pack marked: pack_unmark, a file of
// that name put in the inbox again (a new copy); pack_marks_tidy, every mark that names nothing in a (the packs read:
// a PLAY boot skips the plan, so a mark stays while its file goes). Nothing while a sequence runs or the record is
// unread (the next reading tries again).
void pack_unmark(const char* name);
// #470: a .tfw put in the inbox (tfw, its file name) that is a pack on the device already (id), removed as a duplicate
// (#425): its name among the packs turned on becomes that pack's id (the upload asked for it on; it turns on), so a
// file name that names nothing never stays in the list. Nothing while a sequence runs or the record is unread (the
// boot plan forgets the name then: pack_scan_step).
void pack_found_as(const char* tfw, const char* id);
void pack_marks_tidy(const xyf::packs::Actual& a);
// #292: whether a pack (id: its folder or .tfw; source: the .tfw it was imported from, "" none) is on for the saved
// base: named in its list, or (nothing saved for the base yet: its packs stay as they are) enabled now.
bool pack_wanted(const char* id, const char* source, bool enabled);
// #424: whether a pack without our records (id: its folder) is turned off (the next boot takes it over, then turns it
// off); else it is on.
bool pack_found_off(const char* id);
// #293: the changes list (xyf_changes.hpp; menu_state puts its rows in the menu's State). undo_change: row's input put
// back as applied and saved (the firmware the last boot started, a mod or a pack on or off again, a delete mark taken
// away, Mod memory, safe mode): done, and what stays ("Acid Rain stays off.", for the menu log: the row going is what
// the user sees, #413); else why not (the line); 0 while a sequence runs. pack_changing: pack index (of usb_service
// content_packs) has a row (its mark).
const char* undo_change(uint32_t row, bool& done);
bool pack_changing(uint32_t index);
#endif
}}
#endif
