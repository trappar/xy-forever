#ifndef XYF_MODS_IO_HPP
#define XYF_MODS_IO_HPP
#include <stdint.h>
#include "ui/mods.hpp"
#include "ui/menu.hpp"
#include "content/pack_plan.hpp"
#include "boot/changes.hpp"
#include "content/open_xy_mods.hpp"
#include "../../native/json.hpp"
// Processor B's menu state: the saved configuration (config.hpp), the converge sequence (converge.hpp) and the
// changes list (changes.hpp). It reads through B's timed file client (one bounded request per step) and writes
// nothing itself: every write is a job's (the content switch, the config job's config.json).
namespace xy_forever { namespace mods_io {
static const uint32_t redraw_ms = 150, quiet_ms = 1000;
#if defined(__bfin__) || defined(XYF_SIM)
// These must survive the jobs that apply the changes. B keeps them in the persistent job slot.
struct Buffers {
    uint8_t document[xyf_core::json::config_bytes];
    xyf::packs::Actual pk_actual;
    xyf::changes::List changes_list;
    xyf::changes::Row changes_rows[xyf::changes::max_rows];
    xyf::packs::Choice choice;         // the saved pack lists
    xyf::packs::Index by_name;         // the packs a plan is made for, by name
    xyf::packs::Plan pk_plan, ch_plan; // the boot plan's steps, and the changes list's
    uint32_t pk_ms[xyf::packs::max_steps]; // each pack step's expected time (step_times.hpp)
    char switches_view[xyf::open_xy::switches_bytes];
};
// One slice of the work, every menu-loop pass: the converge sequence's step, the record's read, a pack change's write.
// Nonzero: draw again (the progress screen changed; the progress screen's motion is key_ui's, at its pace).
uint32_t pump();
// The longest pump pass this boot (ms).
uint32_t longest_ms();
// The saved configuration (config.hpp; read once the menu runs) and the converge sequence
// (converge.hpp). menu_state: the menu's view of it (pending: the plan of the saved inputs is not empty, or a change
// is not written yet; continue_note: why the saved configuration cannot be used; continue_label, the base the next boot
// starts; the changes list's rows; home's values); true when any of them changed.
// converge_begin(why) converges to the saved inputs and boots (a change not written yet is written first): why_apply,
// as they are (m4: boot); why_power_on, as they are (a plain power-on A doubted: xyf_boot take_converge). Only the
// operations the plan needs run, on the progress screen (progress(); converging() while it is up). Each success ends
// by storing the fingerprint (converge.hpp mark_path) when the stored one differs.
// progress_key: a key there (STOP stops the running step). converge_state: converge_running, then converge_boot (boot the
// default: the desired state) or converge_failed (converge_reason; the default unchanged); converge_done: taken.
// why_adopt: the first start's setup (onboarding), from the menu once its record is read: no official
// entry in the library (a fresh install, PLAY held or not: A's doubt_onboard opens the menu), or the setup's record
// (converge.hpp setup_path) says it is running (a power cut stopped it). Its steps (job.status' plan, the menu
// log): the setup's record "running", the stock OS checked and copied in (mods_save.ipp adopt), its content set
// written (content.sha256, firmware.version), the content packs read, the base saved in the record (the default, the
// fingerprint); it ends in converge_note (no boot: the menu stays) and setup_ended: true once, then key_ui ends it
// (usb_menu setup_end: its record "done").
// Each step skips what is done, so a cut setup resumes. Every other why adopts too when the check finds nothing to
// boot. why_tidy: from the menu at an older install's start: the content cleanup, the base's content set
// (an entry the earlier web install left without one), or an entry with no record and no default made the default;
// then converge_note, nothing else applied, no boot. Every why but a boot once writes the base's missing content set
// first (check(): a refusal skips it).
// why_once (converge_once): library entry id booted once with its own content, the saved inputs, the default and
// the fingerprint unchanged: its content switch (a job; its journal ends when it succeeds), then converge_boot with
// converge_entry() its catalog index (~0u for every other why: the default). The next plain power-on finds the default's
// content missing and converges back (converge.hpp doubt_content). s_not_found: no such entry; s_state: no os.ldr.
// why_resume: from the menu once the library is served, when the plan's record (converge.hpp
// plan_running_text) says a plan did not finish (STOP, or a cut): the menu opened first (PLAY held, Menu at power-on
// Always); a plain power-on resumes it as why_power_on (the record is not the fingerprint: A doubts). Each step skips
// what is done; a pack import goes on from its recorded progress. It ends in converge_note: the menu stays. STOP in any
// plan leaves the record (stopped(): the next start goes on); STOP in a step that goes on to the end (installing
// content, saving) ends the plan there, then converge_note, no boot. A failure
// replaces the record (plan_failed_text): a failing plan does not run again by itself.
// why_free: the deleted packs' cleanup done now, on the screen (the free space got low); it ends in converge_note.
// why_apply_stay: why_apply's plan whole (SHIFT + m4 on home), then converge_note: the menu stays, and the next boot
// finds nothing left to do.
// why_import: one firmware's upload (sv.target) unpacked now, as the next start would, the factory files saved
// first when no import has yet; it ends in converge_note. No plan record: after a STOP, a cut or a failure the upload is
// still in the inbox, and the next start does what is left.
enum Why : uint32_t {
    why_apply = 0,
    why_power_on,
    why_adopt,
    why_once,
    why_tidy,
    why_resume,
    why_persist,
    why_import,
    why_free,
    why_apply_stay
};
enum ConvergeState : uint32_t { converge_idle = 0, converge_running, converge_boot, converge_failed, converge_note };
bool menu_state(xyf::menu::State& app);
// The library was read again: menu_state at once, the changes list made anew. True: it lists the same changes.
bool library_read(xyf::menu::State& app);
void converge_begin(uint32_t why, uint32_t doubt = 0); // doubt: why_power_on's (A's Doubt bits)
// The plan just begun (why_apply_stay) is a boot once's: whether it ended well, no STOP taken, so that the boot goes on.
void converge_before_once();
bool converge_goes_on();
bool converging();
bool importing(); // why_import's plan runs
bool stays(); // the running plan ends in the menu, not in a boot
bool start_looked(); // the start looked for an unfinished plan (pump), or the saved configuration cannot be read
bool settling(); // why_apply_stay's plan is done, the record and the packs are read again before the menu shows
// converging, or this start has not decided yet whether the setup or a plan is due. A job a computer starts now
// would take the job slot between two of their steps.
bool setup_or_plan();
// the progress screen shows (converging() is true): the plan is known and has work worth showing (a pack or
// firmware step, installing content), or the sequence is a long one before its plan (the setup, a resume, a
// content set). Converging without it, key_ui draws nothing (screen.hpp held): the screen stays as it was.
bool progress_shown();
// the first start's setup began with no client connected this boot: the waiting screen shows in place of its progress
// (and of home, once it ended) while it works, so the install page and the OP-XY go on together. page_wait_end (why, for
// the menu log): a client greeted the menu, m4, or something else to see (a failure, no OP-XY 1.2.1 found, a lost link).
// A setup that a power cut stopped waits the same: a page that connected before does so again by itself.
bool page_waits();
void page_wait_end(const char* why);
// a sequence runs that ends in a boot (not the setup, the start's checks, a resume, a save, a STOP's end): no
// new USB activity meanwhile (usb_menu boot_running).
bool booting();
bool saving_startup();
// a change taken and not written yet (a pack change, a base pick, a USB config.set's): a boot
// converges to write it first (key_ui: PLAY's continue_boot taken after a key becomes apply).
bool unsaved();
// Its write begun now, or its next step (the caller runs the job). False: nothing waits, or it failed.
bool save_now();
// The write of more switches than config.json holds failed, and they are turned back: config.get says so (saving 2) until
// the next change, or a write that works (false).
void mods_lost(bool lost);
// workspaces enabled and workspace-state.json does not match the default entry: continue_boot converges.
bool workspace_mismatch();
bool version_mismatch(); // firmware.version is not the default's (one small read)
// State::workspace_due while SHIFT is held on home: one small read when SHIFT goes down, and again after a plan. True when
// it changed.
bool workspace_view(xyf::menu::State& app);
const xyf::mods::Progress& progress();
// the progress screen's frame: the bar and the motion as of now (key_ui draws it at its pace while a plan runs).
const xyf::mods::Progress& progress_now();
xyf::mods::Effect progress_key(uint32_t key, bool pressed);
uint32_t converge_state();
const char* converge_reason(bool* passes = 0); // passes: a note only for information
void converge_done();
bool setup_ended();
uint32_t converge_once(const char* id, bool content);
uint32_t converge_entry();
// usb_menu's menu.converge: request (mode 1: converge_begin(why_apply) and boot, as PLAY on the first row;
// mode 2: converge_once(id, content: false for library.boot, whose entry has its content), mode 3: save the base and
// stay for USB readback), mode 4 (import_request): why_import: s_ok started; s_busy while a sequence runs or a job holds the storage; s_link, A not
// serving; converge_once's statuses. converge_report: state (0 idle, 1 running, 2 it ended without booting: reason,
// 3 booting: the menu closes on its next pass), job (the job running now, or the last: job.status), reason.
struct ConvergeView {
    uint32_t state, job;
    const char* reason;
};
uint32_t converge_request(uint32_t mode, const char* id, bool content);
uint32_t startup_hash(); // the firmware a boot of the saved setup starts now, as home shows it: its id's hash, 0 none
uint32_t import_request(const char* id);
void converge_report(ConvergeView& v);
// usb_menu's config.get and config.set: the saved inputs over USB. config_view reads the record fresh (s_ok;
// s_busy while the sequence runs or a job holds the storage; else the read's status): record (1: saved), base, and
// mods, mod_switches; and packs_saving (1: a pack change waits for its quiet moment or is written, 2: its
// writes failed, mods_packs.ipp pack_tries). Since
// count, flags and saving are 0, generation "" (XY Forever builds no mods). config_set: s_ok for an empty
// selection with neither Mod memory nor safe mode (flags bits 0 and 1), else s_refused with the reason; it changes
// nothing. config_set_packs: config_set, then (s_ok only) packs replace the choice and the delete marks, written at a
// quiet moment as pack_save's; base must be config_view's (s_refused: another base is saved now), packs inputs_ok
// (s_bad_request); s_refused while the saved ones are more than version 2 can have read (view2_bytes).
// config_packs: the saved pack inputs as text (pack_plan.hpp inputs_text) from byte from on, at most room bytes of it in
// out. config_edit_packs: changes to them (inputs_ok with signs), saved as a pack_save is.
static const uint32_t view2_bytes = 1023;
struct PacksView {
    uint32_t bytes, total, edition, saving; // in out; of the whole text; differs when the lists did; as packs_saving
};
uint32_t config_packs(uint32_t from, char* out, uint32_t room, PacksView& v);
uint32_t config_edit_packs(const char* edits, const char*& reason);
struct ConfigView {
    uint32_t record, count, flags, saving, mods_bytes, packs_saving;
    const char* base;
    const char* generation;
    const char* mods;
};
uint32_t config_view(ConfigView& v);
// config_set_mods: mods, switches as mod_switches has them, saved over the ones there; the packs stay as saved.
uint32_t config_set_mods(uint32_t flags, const char* mods, const char*& reason);
uint32_t config_set(uint32_t flags, const char* mods, const char*& reason);
uint32_t config_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, const char*& reason);
// content packs as saved inputs (pack_plan.hpp). pack_save: a pack turned on or off for the saved base, or
// marked for deletion (the boot plan deletes it; its on or off stays saved, so taking the mark away, keep, puts
// it back as it was), by its name (its folder, or its .tfw in the inbox).
// Saved to config.json at a quiet moment, quiet_ms after the last change; the boot plan does
// the work (converge_begin, a power-on that doubts). s_ok; s_busy: the record is not read yet or a sequence runs (ask
// again); s_state: no base to save it for; s_too_large: the lists do not fit; s_bad_request: not a pack name.
// found, a pack without our records (in content/dlc, put there some other way): off saves it in the off list
// (the plan takes it over, then turns it off), on takes it out again.
enum PackSave : uint32_t { pack_on = 1, pack_off, pack_delete, pack_keep }; // keep: the delete mark taken away
uint32_t pack_save(uint32_t what, const char* name, bool found = false);
// Open-XY's mods to turn on or off at the next boot (config.json desired.mod_switches), as text: "+halo,-dust", and to
// delete, "!50badcafehalo"
// (content/open_xy_mods.hpp switches). Saved as a pack_save is, its write a quiet moment later. The boot plan makes them in
// Open-XY's settings.json when the firmware it starts loads mods; for any other they stay. The Mods page keeps them
// (usb_menu_open_xy.cpp). known: config.json was read. mod_switches_save: false, config.json can't be read.
const char* mod_switches();
bool mod_switches_known();
bool mod_switches_save(const char* text);
// catalog entry index (the Firmware page's m3) saved as the base the next boot starts (config.json base=,
// written as a pack_save is); m4 then converges to it: its content put back, it made the default, it boots.
void startup_pick(uint32_t index);
// a prepared pick (config.startup) of a base picks it too, as the Firmware page's m3 does (a saved record's base outranks
// the default: without the pick it would still boot the old one). An unknown id picks nothing.
void startup_pick_id(const char* id);
// config.startup, the Firmware page's m3 over USB: library entry id picked as startup_pick does (it changes
// nothing else now). s_ok; s_not_found: no entry has the id; s_state: not a base, or marked for deletion (knob 2
// refuses it too); s_busy: a sequence runs (startup_pick would drop the pick). startup_check: those refusals alone
// (the pick with prepare makes them first: usb_menu_files.cpp prepare_now).
uint32_t startup(const char* id);
uint32_t startup_check(const char* id);
// The Firmware page's m4: catalog entry index marked for deletion (saved as a pack's delete mark: its id among
// config.json's desired.deleted; the next boot's plan deletes it and frees its space), or the mark taken away again.
// 0 done; else why not (the startup firmware and OP-XY 1.2.1 stay; busy).
const char* base_mark(uint32_t index);
// Whether a pack (its folder, or its .tfw) is marked for deletion: the menu's Sound packs page shows it marked at once.
bool pack_marked(const char* name);
bool marks_wait(); // a delete mark is saved or about to be
// A delete mark taken away (saved as pack_save does) where it no longer means the pack marked: pack_unmark, a file of
// that name put in the inbox again (a new copy); pack_marks_tidy, every mark that names nothing in a (the packs read:
// a PLAY boot skips the plan, so a mark stays while its file goes). Nothing while a sequence runs or the record is
// unread (the next reading tries again).
void pack_unmark(const char* name);
// a .tfw put in the inbox (tfw, its file name) that is a pack on the device already (id), removed as a duplicate
// Its name among the packs turned on becomes that pack's id (the upload asked for it on; it turns on), so a
// file name that names nothing never stays in the list. Nothing while a sequence runs or the record is unread (the
// boot plan forgets the name then: pack_scan_step).
void pack_found_as(const char* tfw, const char* id);
void pack_marks_tidy(const xyf::packs::Actual& a);
// whether a pack (id: its folder or .tfw; source: the .tfw it was imported from, "" none) is on for the saved
// base: named in its list, or (nothing saved for the base yet: its packs stay as they are) enabled now.
bool pack_wanted(const char* id, const char* source, bool enabled);
// whether a pack without our records (id: its folder) is turned off (the next boot takes it over, then turns it
// off); else it is on.
bool pack_found_off(const char* id);
// the changes list (changes.hpp; menu_state puts its rows in the menu's State). undo_change: row's input put
// back as applied and saved (the firmware the last boot started, a pack on or off again, a delete mark taken away):
// done, and what stays ("Acid Rain stays off.", for the menu log: the row going is what
// the user sees); else why not (the line); 0 while a sequence runs. packs_changing: which of usb_menu content_packs'
// count packs have a row (their marks).
// all: undo_all's, which also puts back a switch that waited beside a delete mark.
const char* undo_change(uint32_t row, bool& done, bool all = false);
// Every one of them that can be (menu Action::undo_all): why one could not (0: none), done: any was.
const char* undo_all(bool& done);
void packs_changing(bool* changes, uint32_t count);
uint32_t packs_edition(); // differs after anything above may answer otherwise
#endif
}}
#endif
