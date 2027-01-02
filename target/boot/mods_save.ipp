// Part of mods_io.cpp: the saved configuration (config.hpp) and the converge sequence (converge.hpp),
// included in place (in its anonymous namespace).
namespace xg = xyf::config;
namespace xc = xyf::converge;
enum SaveStage : uint32_t {
    sv_idle = 0,
    sv_check,
    sv_switch,
    sv_switching,
    sv_record,
    sv_recording,
    sv_mark,
    sv_marking,
    sv_boot,
    sv_failed,
    sv_adopting,
    sv_content_set,
    sv_previous, // the previous OS added (adopt_other)
    sv_finding, // what the first start found (adopt_found)
    sv_pack_scan, // the packs on the device read, the pack steps planned
    sv_pack_step, // the next pack step started
    sv_pack_running, // it runs
    sv_setup_marking, // the setup's record ("running") is written
    sv_plan_mark, // the plan's record (converge.hpp plan_running_text) in the fingerprint's place
    sv_plan_marking,
    sv_unmark, // a failed plan ends it (plan_failed_text), then sv_failed
    sv_unmarking,
    sv_upgrade, // upgrade/'s OS added when it is not OS 1.2.1 (adopt_other)
    sv_once_mark, // a boot once's plan ended (plan_once_text in the plan's record), then sv_marking
    sv_factory,
    sv_recovery,
    sv_workspace, // per-firmware workspace swap for sv.target
    sv_version, // firmware.version says sv.target's
    sv_mods, // Open-XY's mods switched in its settings.json, after the pack steps
    sv_mods_saving,
    sv_test_mods // the mods swapped for those of the build tried once, or back
};
// The sequence: why (converge_begin's, for its texts only), the base, the plan (ops, target), the record made for the
// record step (length bytes in the document buffer).
struct Save {
    uint32_t stage, job, serial, why, ops, length, adopted, looked, failed;
    // the first start's previous OS (0 not looked at, 1 its job runs, 2 added, 3 none) and what it found (0 not
    // read, 1 its job runs, 2 read); no_stock: why no OS 1.2.1 entry was added (the adoption's error: 4 no file, 10
    // another os.ldr); upgrade/'s OS when it is not OS 1.2.1 (as previous)
    uint32_t previous, found, no_stock, upgrade;
    // the boot plan: the stage check() chose (after the pack steps), the next pack step, the plan's steps (the
    // pack steps, then switch, record) and the one running (job.status, the progress screen)
    uint32_t next, pack_at, plan_steps, step_now;
    // cset: the base's content set from check() (0 not looked at, 1 its job runs, 2 written, 3 skipped); setup:
    // the setup's record written this sequence; setup_at: the setup's step shown (job.status); ask: it ended (its
    // record "done" due)
    uint32_t cset, setup, setup_at, ask;
    // marked: the plan's record says it is unfinished (written or found this sequence); stay: STOP came in a
    // step that goes on to the end (the switch, the record): no boot after it, the menu; stopping:
    // fail() of a STOP (the plan stays unfinished)
    uint32_t marked, stay, stopping;
    uint32_t doubt; // A's power-on doubt (converge.hpp Doubt) for why_power_on, else 0
    uint32_t migrated, verified, waiting; // waiting: no factory set saved, so no firmware import in this plan
    uint32_t unsaved, import_job; // why_import: no factory set saved yet; its import's job (0: not started)
    uint32_t ws_done; // workspace swap completed (or skipped) for this converge sequence
    uint32_t tm_done; // the same for the mods of a build tried once
    uint32_t os_done, os_marked; // firmware.version the same; a boot once's: no fingerprint while it is another's
    // The default (the firmware that ran) marked for deletion: late, its plan steps (its delete, a collect) held back
    // until the switch has made another the default (the record, the workspace swap); held, no switch: it stays marked
    uint32_t late, held;
    // the deleted packs' cleanup in this sequence: 1 before the packs are read again (space for them), 2 done
    uint32_t freed;
    uint32_t followed; // the switch is in the plan only for the startup firmware's own upload
    uint32_t once; // why_apply_stay's: the menu's boot once goes on after it (converge_goes_on)
    uint32_t fresh, settle_units; // why_apply_stay's end: home's state read again (settle), since when it waits
    uint32_t unrepaired; // the target's upload that stays queued: why its import failed (a status)
    char late_id[32];
    uint32_t mods; // Open-XY's mods to switch or delete in this plan
    uint32_t mod_deletes; // those of them to delete
    // the progress screen shows (progress_shown): once the plan is known and has a step worth showing (worth),
    // or from the first frame for a sequence that is long before its plan (the setup, a resume, a content set)
    uint32_t shown;
    char target[32], base[32], reason[80];
};
xg::Record rec XYF_BOOT_ZERO = {};
Save sv XYF_BOOT_ZERO = {};
m::Progress run XYF_BOOT_ZERO = {}; // the progress screen
char label[48] XYF_BOOT_ZERO = {};
#include "mods_packs.ipp" // the saved pack inputs
uint32_t plan_ms XYF_DATA = 0; // and the whole plan's
char pk_label[xpk::label_bytes] XYF_BOOT_ZERO = {};
const char* pk_title XYF_DATA = 0; // the sequence's own title, back after the pack steps
static const char firmware[] = "/yaffs2/xy-forever/firmware/";
static const char adopt_id[] = "opxy-121",
                  previous_id[] = "previous"; // the OS 1.2.1 entry the first start adopts; the previous OS
static const char upgrade_id[] = "upgrade"; // upgrade/'s OS, not OS 1.2.1
uint32_t index_of(const char* id) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    for (uint32_t i = 0; c && id[0] && i != c->count; ++i)
        if (xg::same(c->items[i].id, id)) return i;
    return ~0u;
}
// What firmware.version says when library entry i starts (converge.hpp os_version).
const char* version_text(uint32_t i, char (&text)[xc::os_version_max]) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const bool there = c && i < c->count;
    xc::os_version(text, there ? c->items[i].kind : 0u, there ? c->items[i].version : "");
    return text;
}
// Library entry i's content is installed (it is usable and nothing is missing).
bool installed(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count && (c->items[i].flags & xyf::catalog::flag_usable) &&
           !(c->items[i].flags & xyf::catalog::flag_content_missing);
}
// library entry i boots (an image with a valid record): a base.
bool is_base(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count &&
           (c->items[i].flags & (xyf::catalog::flag_usable | xyf::catalog::flag_content_missing)) &&
           !(c->items[i].flags & xyf::catalog::flag_invalid_record);
}
// A firmware the user added (manifest.json kind custom): it boots as it is, so a plan for it runs no content switch (its
// own files stay as they are). The content packs are global: their steps run whatever the base.
bool is_user(const char* id) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t i = id ? index_of(id) : ~0u;
    return i != ~0u && c->items[i].kind == xyf::store::kind_custom;
}
// The library's first firmware: its only one that can boot, for a saved setup whose startup firmware is none or gone
// and whose default is not in the library (nothing ran, or what ran is gone). With others left after the startup was
// deleted, the default is still there, so none is. xyf dev's entry is a trial, never chosen.
uint32_t first_firmware() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || rec.state != xg::present || index_of(rec.base) < c->count || c->default_index < c->count) return ~0u;
    uint32_t found = ~0u;
    for (uint32_t i = 0; i != c->count; ++i) {
        const char* id = c->items[i].id;
        if (!is_base(i) || xg::same(id, "xyf-dev") || pack_marked(id)) continue;
        if (found != ~0u) return ~0u;
        found = i;
    }
    return found;
}
// The base of the configuration: the record's when it is a base of the library, else the default when it is one
// (the previous OS the first start made the default), else base_entry().
const char* config_startup() { // a base picked (startup_next) and not read back yet, else the record's
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t i = startup_next[0] ? index_of(startup_next) : rec.state == xg::present ? index_of(rec.base) : ~0u;
    if (is_base(i)) return c->items[i].id;
    if (rec.state != xg::present || (rec.base[0] && !pack_marked(rec.base))) {
        if (c && is_base(c->default_index)) return c->items[c->default_index].id;
        if (const char* stock = base_entry()) return stock;
    }
    const uint32_t first = first_firmware();
    return first != ~0u ? c->items[first].id : 0;
}
#include "mods_config.ipp"
#include "mods_changes.ipp" // the changes list, the applied record

// The sequence ends without booting: the reason for the home menu's status line (converge_reason).
uint32_t fail(const char* a, const char* b, const char* c = "") {
    xg::Out o = {sv.reason, sv.reason + sizeof(sv.reason) - 1, true};
    xg::put(o, a);
    xg::put(o, b);
    xg::put(o, c);
    *o.at = 0;
    sv.stage = sv.marked && !sv.stopping ? sv_unmark : sv_failed; // a failure ends the plan
    sv.failed = 1; // menu.converge reports it until the next sequence
    usb_menu::menu_log_event("plan: ended", sv.reason);
    usb_menu::plan_progress(0, 0, "");
    sv.plan_steps = sv.step_now = 0;
    usb_menu::save_log_drop(); // a failed sequence writes no line
    rec.state = xg::unread; // read again: the record or the default may have changed
    return 1;
}
uint32_t fail(const char* why) { return fail(why, ""); }
// The same, the status or error code in the menu log only.
uint32_t fail_code(uint32_t code, const char* a, const char* b, const char* c) {
    char d[12];
    xyf::decimal_text(d, code);
    usb_menu::menu_log_event("plan: error", d);
    return fail(a, b, c);
}
uint32_t fail_code(uint32_t code, const char* why) { return fail_code(code, why, "", ""); }
static const char unread_content[] = "Can't read the content.",
                  no_setup[] = "The setup can't start: the next start tries again.",
                  unsaved_packs[] = "Can't save the sound packs.", unsaved_mods[] = "Can't save the mods.",
                  no_answer[] = "Storage doesn't answer.", no_workspace[] = "Can't switch the workspace.",
                  no_test_mods[] = "Can't switch to the other mods.",
                  unsaved_factory[] = "Can't save the factory content.",
                  goes_on[] = "Stopped: the next start goes on from here.";
// STOP stopped the running step at once: the plan stays unfinished (its record), what is done stays done, and
// the next start goes on from there (PLAY on the first row does it now). Before the plan began: nothing changed.
uint32_t stopped() {
    if (sv.why == why_import) return fail("Stopped: the next start imports it.");
    if (sv.why == why_free) return fail(goes_on);
    if (!sv.marked) return fail("Stopped: nothing changed.");
    sv.stopping = 1;
    return fail(goes_on);
}
// The menu log's line of step i of the plan or the setup (what).
void step_log(const char* what, uint32_t i, uint32_t of, const char* label) {
    char n[10];
    xyf::decimal_steps(n, i, of);
    usb_menu::menu_log_event(what, n, label);
}
// the plan's next step begins: job.status and the menu log say which. A pack step's label is the progress
// screen's title (titled: the other steps keep their screens' own titles); and the step has the screen, drawn
// whole, its own bar from the start (pack_steps_end gives it back).
void plan_step(const char* label, uint32_t ms, bool titled = false) {
    if (!sv.plan_steps || sv.why == why_adopt) return; // a sequence without a plan (a boot once), or the setup's own
    ++sv.step_now;
    run.plan_before += run.plan_weight; // the steps done, by their expected time
    run.plan_weight = ms;
    run.plan_total = plan_ms;
    usb_menu::plan_progress(sv.step_now, sv.plan_steps, label);
    run.title = label; // the screen's heading, the step of the plan beside it
    run.mb = run.passes = 0;
    run.counted = 1; // every plan step counts
    run.plan_now = sv.step_now;
    run.plan_steps = sv.plan_steps;
    run.bar = 0;
    if (titled) {
        run.step_now = sv.step_now;
        run.steps = sv.plan_steps;
        run.job = 0x30000u + (sv.serial << 8) + sv.step_now;
    }
    step_log("plan: step", sv.step_now, sv.plan_steps, label);
}
// the setup's step i of setup_steps begins (once each; a resumed setup passes the done ones at once): job.status,
// the menu log and the progress screen's title say which.
using xyf::step_times::setup_steps;
void setup_step(uint32_t i, const char* label) {
    if (sv.why != why_adopt || sv.setup_at >= i) return;
    sv.setup_at = i;
    usb_menu::plan_progress(i, setup_steps, label);
    run.job_done = run.job_total = run.bar = 0; // the last step's are not this one's
    run.title = label; // (an adoption's job keeps its MiB count and passes: check() ends them)
    run.plan_now = i;
    run.plan_steps = setup_steps;
    run.plan_before = xyf::step_times::before(xyf::step_times::setup_ms, i - 1, setup_steps); // by time
    run.plan_weight = xyf::step_times::setup_ms[i - 1];
    run.plan_total = xyf::step_times::before(xyf::step_times::setup_ms, setup_steps, setup_steps);
    step_log("setup: step", i, setup_steps, label);
}
// The progress screen's bar as of now, and a redraw (1) on a stage or phase change (the dots' moves between
// changes are key_ui's frames, at its pace, the lamp's pulse too).
uint32_t moved(bool phase) {
    m::progress(run, xyf::clock::ms());
    return phase ? 1u : 0u;
}
// The job just started is the sequence's: stage waits for it (job_poll).
uint32_t job_begin(uint32_t stage) {
    usb_menu::JobView v;
    usb_menu::job_view(v);
    sv.job = v.id;
    sv.stage = stage;
    return 1;
}
// Job id now, in v. job_lost: it failed (v.error), or the slot has another job.
enum JobNow : uint32_t { job_lost, job_runs, job_done };
JobNow job_poll(usb_menu::JobView& v, uint32_t id) {
    usb_menu::job_view(v);
    if (v.id != id) return job_lost;
    return v.state == 1 ? job_runs : v.state == 2 && v.phase == 8 ? job_done : job_lost;
}
JobNow job_poll() {
    usb_menu::JobView v;
    return job_poll(v, sv.job);
}
// The same for a job that reads content: a STOP ends it now (its reading starts again at the resume).
JobNow job_poll_stop(usb_menu::JobView& v) {
    const JobNow now = job_poll(v, sv.job);
    if (run.cancel != 1 || now != job_runs || usb_menu::adopt_stop() == xyf::usbp::s_state) return now;
    run.cancel = 2;
    return job_poll(v, sv.job);
}
// The running job's phase and count on the progress screen; true when the phase is new.
bool job_counts(const usb_menu::JobView& v) {
    const bool phase = v.phase != run.job_phase;
    run.job_phase = v.phase;
    run.job_done = v.done;
    run.job_total = v.total;
    return phase;
}
// An import's status that says the file itself is wrong: it never imports.
bool unusable(uint32_t status) {
    namespace P = xyf::usbp;
    return status == P::s_image || status == P::s_crc || status == P::s_sha || status == P::s_refused ||
           status == P::s_bad_request;
}
// Why a pack step failed, after its label and "failed: ".
const char* step_why(uint32_t status, bool import = false) {
    namespace P = xyf::usbp;
    return status == P::s_too_large   ? "not enough space." :
           import && unusable(status) ? "the .tfw can't be used." :
           status == P::s_storage     ? "storage error." :
                                        "boot to try again.";
}
uint32_t adopt(const char* base);
uint32_t adopt_other(bool upgrade);
uint32_t found();
uint32_t content_set();
// the setup's record, "state=running", its first write (a cut after it resumes the setup at the next start).
uint32_t setup_mark() {
    const uint32_t code = usb_menu::setup_store(false);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail_code(code, no_setup);
    return job_begin(sv_setup_marking);
}
// base (an official OS 1.2.1 entry whose content is installed, the content state official) has no content.sha256,
// and the live content looks official (usb_menu content_set_check: its catalog, without reading the rest): the
// content set's job (adopt_content) writes it and firmware.version from the live content. Or it has one, and
// XY Forever saved no official copy yet (an older install): the same job saves it. Once per sequence.
bool cset_due(const char* base) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t i = index_of(base);
    if (sv.cset || !installed(i) || c->items[i].kind != xyf::store::kind_official || usb_menu::content_unfinished())
        return false;
    if (!xyf::store::is_121(c->items[i].version)) return false;
    const char* parts[3] = {firmware, base, "/content.sha256"};
    const char* why = 0;
    if (!path_of(parts, 3)) return false;
    if (present(io.path)) return usb_menu::official_copy_due();
    return io.why == s_ok && usb_menu::content_set_check(base, why) == s_ok && !why;
}
// An OP-XY set up before stock recovery existed: its originals are checked and kept once, when the menu first opens.
bool recovery_due(const char* base) {
    namespace sr = xyf::stock_recovery;
    return !sv.verified && rec.state == xg::present && !pack_marked(base) && !cset_due(base) &&
           !usb_menu::content_unfinished() && !present(sr::list) && io.why == s_ok && !present(sr::checked) &&
           io.why == s_ok;
}
// the first start's setup is due: its record (setup_path, else its .old: a cut mid-replace) says it is
// running, or there is no record and no base.
bool setup_due() {
    uint32_t bytes = 0;
    if (read_text(xc::setup_path, bytes) || (io.why == xyf::usbp::s_not_found && read_text(xc::setup_old, bytes)))
        return xc::setup_running(buffers().document, bytes);
    return io.why == xyf::usbp::s_not_found && rec.state != xg::present && !config_startup();
}
// Before the first firmware import: the factory files saved as they are (factory_adopt.ipp), once OP-XY 1.2.1's content
// set is there. Then the check again, sv.migrated.
uint32_t factory_save() {
    if (cset_due(adopt_id)) {
        copy(sv.base, adopt_id, sizeof(sv.base));
        sv.cset = 1;
        return content_set();
    }
    // The menu's own replay is over (sv_check's claim): a journal still open waits for the owner.
    if (usb_menu::content_unfinished()) return fail("The last content change isn't finished.");
    const uint32_t status = usb_menu::factory_adopt();
    if (status == xyf::usbp::s_busy) return moved(false);
    if (status != s_ok) return fail_code(status, unsaved_factory);
    sv.shown = 1;
    static const char title[] = "Saving factory content";
    if (sv.why == why_import) { // the first of two steps, half the dots each (import_scan)
        sv.plan_steps = plan_ms = 2;
        plan_step(title, 1);
    } else {
        // The pack scan does not know the rest of the plan yet. Reserve its first quarter for
        // this one-time preparation, then weight the remaining steps normally.
        run.plan_weight = 1;
        run.plan_total = 4;
        run.title = title;
    }
    run.job_done = run.job_total = 0;
    run.counted = 1;
    return job_begin(sv_factory);
}
// The input (the saved base), the actual state, the plan.
uint32_t check() {
    usb_menu::save_log_lap(xyf::save_log::p_check);
    run.mb = run.passes = run.counted = 0; // an adoption's bytes ended
    uint32_t bytes = 0;
    const uint32_t code = read_record(bytes, sv.why == why_persist);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (io.config_error) return fail(io.config_error);
    if (code != s_ok) return fail_code(code, unread_settings);
    const bool have = rec.state == xg::present;
    if (sv.why == why_adopt && !sv.setup) return setup_mark(); // the setup's first write
    setup_step(1, "Checking the OS");
    if (sv.why == why_adopt) { // OS 1.2.1 from upgrade/, the OS the device ran before, then what it found
        if (!sv.adopted && index_of(adopt_id) == ~0u) return adopt(0);
        if (!sv.previous && index_of(previous_id) == ~0u) return adopt_other(false);
        if (!sv.upgrade && index_of(upgrade_id) == ~0u) return adopt_other(true);
        if (!sv.found) return found();
    }
    const char* base = config_startup();
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (sv.why == why_persist && (!base || !c || c->default_index >= c->count)) return fail("Finish the setup first.");
    if (c && (xyf::catalog::inbox_firmware(*c) || pack_marked(adopt_id)) && !sv.migrated && sv.why != why_tidy &&
        sv.why != why_persist && sv.why != why_adopt && !present(xyf::content::managed_list))
        return factory_save();
    // Setup and the first menu after an upgrade hash local sources once, never on a routine power-on. A missing
    // or unreadable recovery source must not prevent setup or access to an empty library.
    if (!sv.verified &&
        (sv.why == why_adopt || (sv.why == why_tidy && base && have && (sv.cset || recovery_due(base))))) {
        const uint32_t status = usb_menu::check_recovery();
        if (status == xyf::usbp::s_busy) return moved(false);
        sv.verified = 1;
        if (status == s_ok) {
            setup_step(4, "Saving stock recovery files");
            run.job_done = run.job_total = 0;
            run.counted = run.mb = 1; // its bytes
            return job_begin(sv_recovery);
        }
    }
    if ((!base && (have || sv.why == why_adopt)) || (base && have && pack_marked(base))) {
        // No other entry is selected in its place (only a library's first firmware is: first_firmware). Empty
        // desired.base survives cuts, library rescans and a later import with the same id as the deleted image.
        sv.stay = sv.why != why_adopt;
        if ((sv.why == why_apply || sv.why == why_power_on) && !base) // no startup firmware saved: why no boot
            copy(sv.reason, "Choose a startup firmware.", sizeof(sv.reason));
        sv.base[0] = sv.target[0] = 0;
        sv.ops = !have || rec.base[0] ? uint32_t(xc::op_record) : 0u;
        sv.next = sv.ops ? sv_switch : sv_mark;
        sv.stage = sv_pack_scan;
        return 1;
    }
    if (!base || (!have && !(c && c->default_index < c->count))) return adopt(base); // nothing to boot yet
    // Keep the requested base in RAM until the switch succeeds. Do not use startup_pick:
    // its quiet write would change the saved setup before checking the new content.
    if (sv.why == why_persist) {
        if (!is_base(index_of(sv.target))) return fail("The firmware isn't in the library.");
        const char* stock = base_entry();
        if (stock && cset_due(stock)) {
            copy(sv.base, stock, sizeof(sv.base));
            sv.cset = 1;
            return content_set();
        }
        copy(sv.base, sv.target, sizeof(sv.base));
        // The same id can hold a different build. Always reconcile its files, then publish
        // configuration, default and fingerprint. No pack imports or deletions.
        sv.ops = xc::op_switch | xc::op_record | xc::op_default;
        sv.step_now = 0;
        sv.plan_steps = 2;
        plan_ms = xyf::step_times::content_ms + xyf::step_times::record_ms; // the two steps' shares
        sv.next = sv_switch;
        sv.stage = sv_pack_scan;
        return 1;
    }
    setup_step(2, "Adding firmware to the library");
    if (cset_due(base)) { // the base's content set, before anything reads it
        copy(sv.base, base, sizeof(sv.base));
        sv.cset = 1;
        return content_set();
    }
    if (sv.why == why_tidy && !sv.adopted) { // the start's own checks only: nothing applied, no boot, no save line
        usb_menu::save_log_drop();
        sv.stage = sv_boot;
        return 1;
    } // (made the default: the record and the fingerprint follow, as the first start wrote them)
    copy(sv.base, base, sizeof(sv.base));
    // The actual state: the default, the installed content.
    const xc::Inputs in = {sv.base};
    const xc::Actual a = {&rec, c && c->default_index < c->count ? c->items[c->default_index].id : "",
                          installed(index_of(sv.base)), installed(c ? c->default_index : ~0u),
                          sv.doubt & xc::doubt_catalog}; // the switch runs again
    const xc::Plan plan = xc::plan(in, a);
    sv.ops = plan.ops;
    if (sv.why == why_adopt && !have) sv.ops |= xc::op_record; // the setup saves its base as the plan's input
    if (sv.ops & xc::op_default) sv.ops |= xc::op_record; // the config job writes the default with the record
    copy(sv.target, plan.target ? plan.target : "", sizeof(sv.target));
    // nothing differs: it boots (the fingerprint written if it differs). The pack steps first, in every case.
    sv.next = !sv.ops ? sv_mark : sv_switch;
    sv.stage = sv_pack_scan;
    setup_step(5, "Reading sound packs");
    return 1;
}
// the packs on the device and the pack steps the saved inputs need (pack_plan.hpp); then the plan's size.
// Imports and deletes change the saved lists (an import's .tfw name becomes its folder, the marks are cleared): the
// record is written then, as is a pack change not written yet.
// a plan worth its progress screen: a step that does work (a pack or firmware step, mods, installing content).
// One that only saves settings (the record, the fingerprint) boots without it.
bool worth(uint32_t steps, uint32_t ops) { return steps || (ops & xc::op_switch); }
// The pack a plan step is for. A firmware's (a library row) is built in own from the catalog.
const xpk::Pack& step_pack(const xpk::Step& s, xpk::Pack& own) {
    auto& pk_actual = buffers().pk_actual;
    if (xpk::is_inbox(s)) return pk_actual.firmware[s.pack - xpk::inbox_first];
    if (!xpk::is_firmware(s)) return pk_actual.packs[s.pack];
    own.kind = xpk::k_library;
    own.runs_official = 0;
    copy(own.id, xyf_boot::catalog()->items[s.pack - xpk::max_packs].id, sizeof(own.id));
    own.source[0] = 0;
    return own;
}
// The deleted packs' cleanup (usb_menu cleanup_pending), in the foreground: then the packs are read again (freed 1), or
// the sequence ends (why_free).
uint32_t free_first() {
    auto& pk_plan = buffers().pk_plan;
    auto& pk_ms = buffers().pk_ms;
    sv.freed = 1;
    pk_plan.count = 1;
    pk_plan.steps[0] = {xpk::op_collect, 1, 0};
    plan_ms = pk_ms[0] = xyf::step_times::pack_step_time(xyf::step_times::w_collect, false, 0, 0, 0);
    sv.plan_steps = sv.shown = 1;
    sv.step_now = sv.pack_at = 0;
    pk_title = run.title;
    sv.stage = sv_pack_step;
    return 1;
}
// why_import: a plan of one step, the target's upload; the second after factory_save's.
uint32_t import_scan() {
    auto& pk_plan = buffers().pk_plan;
    auto& pk_ms = buffers().pk_ms;
    auto& pk_actual = buffers().pk_actual;
    pk_plan.count = 0;
    for (uint32_t i = 0; i != pk_actual.firmware_count && !pk_plan.count; ++i)
        if (xg::same(pk_actual.firmware[i].source, sv.target)) xpk::add(pk_plan, xpk::op_import, xpk::inbox_first + i);
    if (!pk_plan.count) return fail("The .tfw isn't in the inbox any more.");
    xpk::Pack own;
    plan_ms = pk_ms[0] = xyf::step_times::pack_step_time(xyf::step_times::w_import, true,
                                                         usb_menu::pack_bytes(step_pack(pk_plan.steps[0], own)), 0, 0);
    sv.shown = 1;
    sv.plan_steps = 1 + sv.migrated;
    sv.step_now = sv.migrated;
    if (sv.migrated) {
        run.plan_weight = plan_ms;
        plan_ms += run.plan_weight;
        run.plan_total = plan_ms;
    }
    sv.pack_at = 0;
    sv.stage = sv_pack_step;
    return 1;
}
uint32_t pack_scan_step() {
    auto& pk_plan = buffers().pk_plan;
    auto& pk_ms = buffers().pk_ms;
    auto& pk_actual = buffers().pk_actual;
    if (run.cancel) return stopped();
    if (usb_menu::page_claim()) return moved(false);
    // refused before any step: the packs to unpack do not fit (the Sound packs page's figure, once it knows the
    // sizes). Nothing has started: the menu says why. A resumed plan is not refused: its partial import already
    // holds some of the space it needs. Nor is one firmware's import: no pack is unpacked, and it checks its own space.
    // Not while deleted packs still hold some: that goes first.
    if (sv.why == why_free) return free_first();
    if (sv.why != why_resume && sv.why != why_import && usb_menu::disk_short()) {
        if (!sv.freed && usb_menu::cleanup_pending()) return free_first();
        if (const char* why = usb_menu::disk_refusal(true)) return fail(why);
    }
    const uint32_t code = usb_menu::pack_scan(pk_actual);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail_code(code, "Can't read the sound packs.");
    if (sv.why == why_import) return import_scan();
    const uint32_t boots = index_of(sv.target); // the mods' switches: only for a firmware that loads mods
    if (boots != ~0u && xyf::menu::loads_mods(&xyf_boot::catalog()->items[boots], 0, true)) {
        const uint32_t read = usb_menu::mods_plan(sv.mods, sv.mod_deletes);
        if (read == xyf::usbp::s_busy) return moved(false);
        if (read != s_ok) return fail_code(read, "Can't read the mods.");
    }
    if (sv.why == why_persist) {
        // Packs are shared across all bases. Never acknowledge a pending change without applying it.
        saved_pack_plan(pk_actual, pk_plan);
        if (sv.mods) return fail("Boot first: mod changes are waiting.");
        if (pack_dirty || pack_any(xpk::in_deleted) || pk_plan.count)
            return fail("Boot first: pack changes are waiting.");
        sv.stage = sv.next;
        return 1;
    }
    xpk::Index& by_name = buffers().by_name;
    xpk::index_packs(by_name, pk_actual);
    // a name saved by its .tfw that is imported already (a plan stopped or cut after its import, before the
    // record): its folder from now on, as the import's own step does (pack_running: one identity). Not for a pack
    // marked for deletion by its folder: its .tfw's name is then a new copy's (put in the inbox again), imported anew.
    for (uint32_t k = 0; k != pk_actual.count; ++k) {
        const xpk::Pack& p = pk_actual.packs[k];
        if ((p.kind != xpk::k_retained && p.kind != xpk::k_enabled) || !p.source[0]) continue;
        const uint32_t source = pack_lists(p.source);
        if (pack_lists(p.id) & xpk::in_deleted) {
            // a cut plan, its .tfw turned on and used up: this is the new copy, the marked one is deleted already
            const bool waits = xpk::pack_named(by_name, pk_actual, p.source, xpk::by_id, [](const xpk::Pack& k) {
                                   return k.kind == xpk::k_archive;
                               }) != pk_actual.count;
            if (waits || !(source & xpk::in_packs) || !usb_menu::plan_running()) continue;
            pack_rename(p.id, p.source);
            continue;
        }
        if (source & (xpk::in_packs | xpk::in_deleted)) pack_rename(p.id, p.source);
    }
    // a delete ended between its two renames: the folder is gone, the records still keep its blobs
    each_name(xpk::in_deleted, [&pk_actual, &by_name](const char* id) {
        if (index_of(id) != ~0u || xpk::names_one(by_name, pk_actual, id)) return;
        if (pk_actual.count == xpk::max_packs || !usb_menu::pack_records_left(id)) return;
        xpk::Pack& p = pk_actual.packs[pk_actual.count++];
        p.kind = xpk::k_retained;
        p.runs_official = 0;
        p.source[0] = 0;
        copy(p.id, id, sizeof(p.id));
        xpk::add_pack(by_name, pk_actual, pk_actual.count - 1);
    });
    // a name turned on or off that names no pack on the device (a .tfw removed as a duplicate before its name
    // became its pack's, a folder deleted by hand) is forgotten: the record then names only packs. Not while there
    // are packs the list has no room for: it may be one of them.
    if (!pk_actual.overflow)
        each_name(xpk::in_packs | xpk::in_off, [&pk_actual, &by_name](const char* name) {
            if (!xpk::names_one(by_name, pk_actual, name)) pack_edit(pe_forget, name);
        });
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    static_assert(xyf::catalog::max_entries <= xpk::max_firmware, "a delete mark for every firmware fits");
    uint32_t firmware = 0; // the firmwares marked for deletion (library rows): steps of the same plan, no packs
    const bool moving = (sv.ops & xc::op_default) != 0; // the record makes sv.target the default
    uint32_t late = ~0u; // the default's row: its delete runs after the switch
    for (uint32_t i = 0; c && i != c->count; ++i)
        if (base_doomed(i)) {
            // Config has one delete list. A name shared by a pack and firmware is ambiguous.
            if (xpk::names_one(by_name, pk_actual, c->items[i].id))
                return fail("Pack and firmware share a name: undo the delete.");
            if (c->items[i].flags & xyf::catalog::flag_pending) continue;
            if (i == c->default_index && !moving && sv.target[0]) { // boot once keeps the default
                sv.held = 1;
                continue;
            }
            if (i == c->default_index && moving) late = i;
            firmware |= 1u << i;
        }
    if (firmware) { // a delete needs a firmware that stays and starts: its image read (an import to come may fail)
        uint32_t code = xyf::usbp::s_not_found;
        for (uint32_t i = 0; i != c->count && code != s_ok; ++i) {
            if (firmware >> i & 1u) continue;
            code = usb_menu::image_check(c->items[i].id);
            if (code == xyf::usbp::s_busy) return moved(false);
        }
        if (code != s_ok) return fail("Can't delete the last firmware.");
    }
    const bool clear_lists = saved_pack_plan(pk_actual, pk_plan, firmware, sv.why == why_resume);
    // Removing a pending firmware discards its inbox file. For a duplicate marked for deletion,
    // discard the upload too so the same plan cannot reinstall the entry it just removed.
    for (uint32_t i = 0; i != pk_actual.firmware_count; ++i) {
        const uint32_t row = index_of(pk_actual.firmware[i].source);
        if (row == ~0u) {
            if (firmware) continue; // let the requested deletion run, then admit the overflow at next boot
            if (usb_menu::library_settling()) return moved(false); // copied a moment ago: not listed yet
            return fail("The firmware library is full: delete one first.");
        }
        if (base_doomed(row)) xpk::add(pk_plan, xpk::op_delete, xpk::inbox_first + i);
        else if (!sv.waiting) xpk::add(pk_plan, xpk::op_import, xpk::inbox_first + i);
    }
    if (late != ~0u) { // the default's delete, then a collect (its blobs), run after the switch: the plan's last steps
        const uint32_t row = xpk::max_packs + late;
        uint32_t n = 0, freed = 0;
        for (uint32_t k = 0; k != pk_plan.count; ++k) {
            const xpk::Step& step = pk_plan.steps[k];
            const bool gone = step.op == xpk::op_delete && step.pack == row;
            if (step.op == xpk::op_delete && !gone &&
                (xpk::is_firmware(step) || pk_actual.packs[step.pack].kind != xpk::k_archive))
                ++freed;
            if (!gone) pk_plan.steps[n++] = step;
        }
        for (uint32_t k = 0; !freed && k != n; ++k) // a collect for that delete alone: after it instead
            if (pk_plan.steps[k].op == xpk::op_collect) {
                for (--n; k != n; ++k) pk_plan.steps[k] = pk_plan.steps[k + 1];
                break;
            }
        pk_plan.count = n;
        const xpk::Step gone = {xpk::op_delete, 0, uint16_t(row)}, collect = {xpk::op_collect, 0, 0};
        pk_plan.steps[n] = gone;
        pk_plan.steps[n + 1] = collect;
        copy(sv.late_id, c->items[late].id, sizeof(sv.late_id)); // its row then (the library is read again between)
        sv.late = 2;
    }
    // OP-XY 1.2.1 added again may take the place of a damaged or changed entry: its content follows when it starts.
    for (uint32_t i = 0;
         sv.why != why_once && !sv.waiting && xg::same(sv.base, adopt_id) && i != pk_actual.firmware_count; ++i)
        if (xg::same(pk_actual.firmware[i].source, adopt_id) &&
            !xg::same(pk_actual.firmware[i].id, xyf::stock_recovery::upload)) {
            if (!(sv.ops & xc::op_switch)) sv.followed = 1;
            sv.ops |= xc::op_switch;
            sv.next = sv_switch;
        }
    bool record = pack_dirty || clear_lists || sv.mods;
    for (uint32_t k = 0; k != pk_plan.count; ++k)
        record = record || (pk_plan.steps[k].op == xpk::op_import && !xpk::is_inbox(pk_plan.steps[k])) ||
                 pk_plan.steps[k].op == xpk::op_delete; // (a firmware's import changes no setting)
    if (record && sv.why == why_once) ++ppick.flips; // a boot once leaves the default: saved as a pack change
    else if (record) {
        sv.ops |= xc::op_record;
        if (sv.next == sv_mark) sv.next = sv_switch; // the switch stage composes the record (no switch op: none)
    }
    // Packs deleted and nothing imported or freed for a firmware: only their renames now; the idle menu does the rest.
    bool deletes = false, later = !firmware && sv.why != why_resume;
    for (uint32_t k = 0; k != pk_plan.count; ++k) {
        deletes = deletes || pk_plan.steps[k].op == xpk::op_delete;
        later = later && pk_plan.steps[k].op != xpk::op_import;
    }
    if (deletes && later && usb_menu::cleanup_defers()) {
        uint32_t n = 0;
        for (uint32_t k = 0; k != pk_plan.count; ++k) {
            if (pk_plan.steps[k].op == xpk::op_collect) continue;
            pk_plan.steps[n] = pk_plan.steps[k];
            if (pk_plan.steps[n].op == xpk::op_delete) pk_plan.steps[n].link = 1;
            ++n;
        }
        pk_plan.count = n;
    }
    sv.plan_steps = pk_plan.count + sv.late + (sv.mods ? 1u : 0u) + ((sv.ops & xc::op_switch) ? 1u : 0u) +
                    ((sv.ops & xc::op_record) ? 1u : 0u);
    { // each step's expected time (step_times.hpp): its share of the dots
        namespace st = xyf::step_times;
        plan_ms = ((sv.ops & xc::op_switch) ? st::content_ms : 0u) + ((sv.ops & xc::op_record) ? st::record_ms : 0u);
        if (sv.mods) plan_ms += st::record_ms;
        uint32_t freed = 0; // the deleted packs' files: freeing space after them
        for (uint32_t k = 0; k != pk_plan.count + sv.late; ++k) {
            const xpk::Step& s = pk_plan.steps[k];
            xpk::Pack own;
            const xpk::Pack& pack = step_pack(s, own);
            const bool tfw = pack.kind == xpk::k_archive || pack.kind == xpk::k_firmware;
            const st::Work w = s.op == xpk::op_import  ? st::w_import :
                               s.op == xpk::op_delete  ? st::w_delete :
                               s.op == xpk::op_collect ? st::w_collect :
                               s.op == xpk::op_take    ? st::w_take :
                                                         st::w_toggle;
            const bool firmware = pack.kind == xpk::k_library;
            const uint32_t files = w == st::w_delete && !tfw && !firmware && !s.link ? usb_menu::pack_files(pack) : 0u;
            freed += files;
            const uint32_t ms =
                firmware ?
                    st::firmware_delete_ms :
                    st::pack_step_time(w, tfw, w == st::w_import ? usb_menu::pack_bytes(pack) : 0u, files, freed);
            pk_ms[k] = ms;
            plan_ms += ms;
        }
    }
    if (sv.migrated) {
        run.plan_weight = (plan_ms + 2) / 3;
        plan_ms += run.plan_weight;
        run.plan_total = plan_ms;
    }
    if (worth(pk_plan.count + sv.mods, sv.ops)) sv.shown = 1; // the plan known: shown only with work worth showing
    sv.step_now = 0;
    sv.pack_at = 0;
    // a step STOP can stop at once (a pack step) makes the plan resumable: its record first
    sv.stage = pk_plan.count ? sv_plan_mark : sv_pack_step;
    pk_title = run.title;
    char d[12];
    xyf::decimal_text(d, sv.plan_steps);
    usb_menu::menu_log_event("plan: steps", d, sv.base);
    return 1;
}
// the step's label (pk_label, the screen's heading): the pack's name as the Sound packs page shows it (usb_menu
// pack_title: a .tfw's once the page has read it), else "a sound pack" (xpk::label: also where it would be cut).
void pack_heading(const xpk::Step& step) {
    auto& pk_actual = buffers().pk_actual;
    char known[32];
    if (xpk::is_inbox(step)) {
        const uint32_t row = index_of(pk_actual.firmware[step.pack - xpk::inbox_first].source);
        const char* name =
            row == ~0u ? "a firmware" : xyf::menu::firmware_name(known, sizeof(known), xyf_boot::catalog()->items[row]);
        xpk::label(step, pk_actual, pk_label, name);
        return;
    }
    const xpk::Pack& p = pk_actual.packs[xpk::is_firmware(step) ? 0 : step.pack];
    const uint32_t f = xpk::is_firmware(step) ? step.pack - xpk::max_packs : ~0u;
    if (f != ~0u) copy(known, xyf_boot::catalog()->items[f].name, sizeof(known)); // a firmware: its name
    const bool named = f != ~0u || (step.op != xpk::op_collect && usb_menu::pack_title(p, known, sizeof(known)));
    xpk::label(step, pk_actual, pk_label, named ? known : 0);
}
// The step deletes an upload, not a pack's folder or a firmware.
bool in_inbox(const xpk::Step& s) {
    return xpk::is_inbox(s) || (!xpk::is_firmware(s) && buffers().pk_actual.packs[s.pack].kind == xpk::k_archive);
}
uint32_t pack_step() {
    auto& pk_plan = buffers().pk_plan;
    auto& pk_ms = buffers().pk_ms;
    if (sv.pack_at == pk_plan.count) {
        // A still XY Forever before the record is read again (a catalog fetch between: file_client's claim)
        if (pk_plan.count && usb_menu::page_claim()) return moved(false);
        if (pk_plan.count && usb_menu::page_serving() != s_ok) return fail(no_answer);
        if (sv.why == why_import || sv.why == why_free) {
            sv.stage = sv_boot; // stays()
            return 1;
        }
        if (sv.freed == 1) { // the packs again, with the space there is now
            sv.freed = 2;
            run.title = pk_title;
            run.steps = run.step_now = run.counted = 0;
            run.plan_before = run.plan_weight = run.plan_total = run.bar = 0;
            sv.stage = sv_pack_scan;
            return 1;
        }
        const bool marks = pack_any(xpk::in_deleted);
        pack_clear(xpk::in_deleted); // every marked pack (and firmware) is gone now
        if (const char* kept = sv.held ? last_startup() : 0) pack_edit(pe_mark, kept); // but the default (no switch)
        // and the firmware that ran: marked in the record until its late delete is done (a STOP, a cut or a failure
        // before it leaves the mark: a later plan deletes it); once done, its mark's clearing is written (sv_mark)
        if (sv.late == 2) pack_edit(pe_mark, sv.late_id);
        else if (sv.late == 1 && marks) ++ppick.flips;
        pack_clear(xpk::in_off); // every pack turned off is ours and off now
        if (pk_plan.count) { // the sequence's screen again (the plan's dots as they are: never back)
            run.title = pk_title;
            run.steps = run.step_now = run.counted = 0;
            run.job = 0x10000u + sv.serial;
        }
        sv.stage = sv.mods ? sv_mods : sv.next;
        setup_step(6, "Saving settings");
        return 1;
    }
    if (run.cancel) return stopped();
    const xpk::Step& step = pk_plan.steps[sv.pack_at];
    const bool own_window =
        step.op == xpk::op_import || step.op == xpk::op_take || (step.op == xpk::op_delete && in_inbox(step));
    if (own_window && usb_menu::window_held()) {
        usb_menu::window_release();
        return moved(false);
    }
    pack_heading(step);
    xpk::Pack own;
    const uint32_t code = usb_menu::pack_job_start(step.op, step_pack(step, own), step.link);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail_code(code, pk_label, " failed: ", step_why(code));
    if (sv.why == why_import) {
        usb_menu::PackJobView v;
        usb_menu::pack_job_view(v);
        sv.import_job = v.id;
    }
    plan_step(pk_label, pk_ms[sv.pack_at], true);
    run.job_phase = run.job_done = run.job_total = 0;
    run.counted = 1; // its files (an import's: "0 of ..." until it knows them)
    sv.stage = sv_pack_running;
    return 1;
}
uint32_t mods_done() {
    run.job_done = run.job_total;
    moved(false);
    run.save_stage = sv.mods = 0;
    sv.stage = sv.next;
    return 1;
}
// The mods' switches made in Open-XY's settings.json, by the config job: one write, so it goes on to its end. Then the
// files to delete, whose mods are off by now. The record without them follows; a cut before it finds what is done
// (mods_plan) and does the rest.
uint32_t mods_step() {
    if (run.cancel && !sv.stay) { // STOP since the pack steps, as at sv_switch
        m::stop_later(run);
        sv.stay = 1;
    }
    const char* why = 0;
    if (run.save_stage != 2) {
        plan_step(sv.mod_deletes == sv.mods ? "Deleting mods" : "Switching mods", xyf::step_times::record_ms);
        run.save_stage = 2;
        run.job_done = 0;
        run.job_total = sv.mods;
    }
    const uint32_t code = usb_menu::mods_store(why);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (why && (code != xyf::usbp::s_not_found || stays())) {
        pack_changed(); // what is left of them, saved
        return fail(why);
    } // (a file that can't be deleted stops no boot: its mod is off, and its mark stays)
    if (code != s_ok && code != xyf::usbp::s_not_found) return fail_code(code, unsaved_mods);
    if (code == s_ok) return job_begin(sv_mods_saving);
    return mods_done(); // the files are deleted, or a computer made the switches meanwhile
}
uint32_t mods_saving(JobNow job) {
    if (job != job_done) return fail(unsaved_mods);
    usb_menu::mods_stored();
    if (!usb_menu::mods_marked()) return mods_done();
    sv.stage = sv_mods;
    return 1;
}
// A firmware upload's import failed (status). The startup's stops the plan, unless it is installed: then it starts as it
// did before. Any other is passed over, so one bad file never keeps the OP-XY from starting. A file that can never import
// is set aside (NAME.tfw.failed), so no later start checks it again; after a storage or space failure it stays queued
// for the next start. The saved startup's own upload stays queued while nothing else of it is in the library (a first
// firmware nobody picked is set aside as any other, and the plan still fails). A stock recovery
// upload only supplies originals: it stops nothing while its firmware is installed. At the menu (why_import) the same,
// and the import ends there. ~0u: the plan fails;
// else pack_running's return.
uint32_t firmware_failed(const xpk::Step& step, uint32_t status) {
    namespace P = xyf::usbp;
    if (step.op != xpk::op_import || !xpk::is_inbox(step) || status == P::s_cancelled || status == P::s_link)
        return ~0u;
    const xpk::Pack& upload = buffers().pk_actual.firmware[step.pack - xpk::inbox_first];
    const uint32_t row = index_of(upload.source);
    const char* const pick = sv.why == why_import ? config_startup() : sv.target;
    const bool pending = row != ~0u && (xyf_boot::catalog()->items[row].flags & xyf::catalog::flag_pending);
    const bool only = index_of(rec.base) != ~0u && pick && xg::same(upload.source, pick) && pending;
    const bool startup = only || (xg::same(upload.source, sv.target) && (pending || !is_base(row)) &&
                                  !xg::same(upload.id, xyf::stock_recovery::upload));
    const bool bad = unusable(status);
    const uint32_t aside = bad && !only ? usb_menu::firmware_set_aside(upload.id) : uint32_t(P::s_state);
    if (aside == P::s_busy) return moved(false);
    char d[12];
    xyf::decimal_text(d, status);
    usb_menu::menu_log_event(
        aside == s_ok ? "Firmware import failed, file set aside" : "Firmware import failed, file kept", upload.id, d);
    if (startup) return ~0u;
    if (aside != s_ok && xg::same(upload.source, sv.target)) sv.unrepaired = status;
    if (sv.followed && xg::same(upload.source, sv.base)) { // nothing took its place: no switch follows
        sv.ops &= ~uint32_t(xc::op_switch);
        sv.followed = 0;
        --sv.plan_steps;
    }
    run.job_done = run.job_total = 1; // its dots lit whole
    moved(false);
    ++sv.pack_at;
    sv.stage = sv_pack_step;
    return 1;
}
uint32_t pack_running() {
    auto& pk_plan = buffers().pk_plan;
    auto& pk_ms = buffers().pk_ms;
    usb_menu::PackJobView v;
    usb_menu::pack_job_view(v);
    if (v.state == 1 && run.cancel == 1 && usb_menu::pack_job_stop() != xyf::usbp::s_state) run.cancel = 2;
    if (v.state == 1) {
        const bool phase = v.total != run.job_total;
        run.job_done = v.done;
        run.job_total = v.total;
        return moved(phase);
    }
    if (v.error && run.cancel && v.status == xyf::usbp::s_cancelled) return stopped();
    if (v.error && v.status == xyf::usbp::s_too_large && !sv.freed && pk_plan.steps[sv.pack_at].op == xpk::op_import &&
        pk_plan.count + sv.late < xpk::max_steps && // (sv.late: the steps kept past the plan's end move too)
        usb_menu::cleanup_pending()) { // deleted packs hold the space: their cleanup, then this import again
        for (uint32_t k = pk_plan.count++ + sv.late; k != sv.pack_at; --k) {
            pk_plan.steps[k] = pk_plan.steps[k - 1];
            pk_ms[k] = pk_ms[k - 1];
        }
        pk_plan.steps[sv.pack_at] = {xpk::op_collect, 1, 0};
        pk_ms[sv.pack_at] = xyf::step_times::collect_ms;
        sv.plan_steps += 2;
        sv.freed = 2;
        sv.stage = sv_pack_step;
        return 1;
    }
    if (v.error) {
        const uint32_t passed = firmware_failed(pk_plan.steps[sv.pack_at], v.status);
        if (passed != ~0u) return passed;
        if (sv.why == why_import) // the host says it as it is (the menu log has the status)
            return fail(v.status == xyf::usbp::s_too_large ? "Not enough space for the firmware." :
                        unusable(v.status)                 ? "The .tfw can't be used: it may be damaged." :
                                                             "The import didn't finish.");
        const bool import = pk_plan.steps[sv.pack_at].op == xpk::op_import;
        return fail_code(v.status, pk_label, " failed: ", step_why(v.status, import));
    }
    run.job_total = v.total ? v.total : 1u; // done, if quicker than any poll of it: its dots lit whole
    run.job_done = run.job_total;
    moved(false);
    const xpk::Step& step = pk_plan.steps[sv.pack_at];
    xpk::Pack own;
    const xpk::Pack& pack = step_pack(step, own);
    if (step.op == xpk::op_import && v.folder[0]) pack_rename(v.folder, pack.id); // one identity
    char removed[12] = "";
    if (step.op == xpk::op_collect) xyf::decimal_text(removed, v.status); // the blobs it removed
    if (step.op == xpk::op_import) xyf::decimal_text(removed, v.members); // the members it extracted this run
    if (pack.kind == xpk::k_library) xyf::decimal_text(removed, v.total); // a firmware: its files, counted and deleted
    usb_menu::menu_log_event("plan: done", pk_label, removed);
    ++sv.pack_at;
    sv.stage = sv_pack_step;
    return 1;
}
// no stock entry, or no record and no default (the first start after Track 5): the stock entry adopted from the
// stock updater's own os.ldr (usb_menu adopt_start: hashed, copied, read back, renamed in), or only the stock
// entry there made the default; then the check again. Once per sequence (sv.adopted: 2 copied, 1 only the default).
// No catalog (A's library unread): nothing adopted; the adoption itself refuses a library A could not list (e_list).
static const char unread_library[] = "Can't read the firmware library.",
                  no_stock[] = "Can't add OP-XY 1.2.1 to the library.";
// an OS file's passes: hashed, copied, read back (in the setup: checked in step 1, copied and read back in 2)
static const uint32_t os_check = 1u << 1, os_copy = 1u << 5 | 1u << 6, os_passes = os_check | os_copy;
// An OS file's job (adopt, adopt_other) starts: its bytes in MiB, its passes.
uint32_t os_begin(uint32_t stage) {
    run.job_done = run.job_total = 0;
    run.mb = 1;
    run.passes = sv.why == why_adopt ? os_check : os_passes;
    return job_begin(stage);
}
// It runs: os_check, then the copy, the setup's step 2.
uint32_t os_running(const usb_menu::JobView& v) {
    const bool phase = job_counts(v);
    if (v.phase >= 5 && sv.why == why_adopt) { // checked: copying
        setup_step(2, "Adding firmware to the library");
        run.passes = os_copy;
    }
    return moved(phase);
}
uint32_t adopt(const char* base) {
    if (sv.adopted) return fail("There is no firmware in the library.");
    if (!xyf_boot::catalog()) return fail(unread_library);
    if (usb_menu::adopt_start(base ? base : adopt_id, base ? usb_menu::adopt_default : usb_menu::adopt_copy) != s_ok)
        return fail(no_stock);
    sv.adopted = base ? 1 : 2;
    sv.shown = 1; // a long job before the plan
    if (sv.why != why_adopt) run.title = "Adding OP-XY 1.2.1";
    return os_begin(sv_adopting);
}
uint32_t adopting() {
    usb_menu::JobView v;
    const JobNow job = job_poll(v, sv.job);
    if (job == job_runs) return os_running(v);
    if (job == job_done) { // the catalog fetched again: the check
        if (usb_menu::page_claim() || !xyf_boot::catalog()) return moved(false);
        sv.stage = sv_check;
        return 1;
    }
    if (sv.why == why_adopt && (v.error == 4 || v.error == 10)) { // no OS 1.2.1 in upgrade/: no entry, go on
        sv.adopted = 3;
        sv.no_stock = v.error;
        sv.stage = sv_check;
        return 1;
    }
    if (v.error == 4 || v.error == 10) // nothing in upgrade/, or another OS
        return fail_code(v.error, "No OP-XY 1.2.1 found: add its .tfw on the website.");
    if (v.error == 17 && v.status == xyf::usbp::s_state)
        return fail("OP-XY 1.2.1 is incomplete: delete firmware/", adopt_id, ".");
    if (v.error == 8) return fail(unread_library); // firmware/ID there, but not in A's catalog
    return fail_code(v.error, no_stock);
}
// The first start's other two OS files, each a library entry (usb_menu adopt_previous, adopt_upgrade). None there, or
// one that needs no entry: the setup goes on.
// The previous OS (/yaffs2/previous-os.ldr, which the install page moved there): entry "previous" with the content as
// found, made the default. No entry for OS 1.2.1 or an XY Forever image.
// Then upgrade/'s os.ldr when it is not OS 1.2.1: entry "upgrade", never the default (the developer's rule takes every
// OS file there is). After the previous OS: with no OS 1.2.1 entry and no other OS, that adoption took upgrade/'s os.ldr
// as the previous entry (its content as found, the default), and this one finds it held.
const char* not_added(bool upgrade) {
    return upgrade ? "Can't add the OS from upgrade/." : "Can't add the previous OS.";
}
uint32_t adopt_other(bool upgrade) {
    if (usb_menu::adopt_start(upgrade ? upgrade_id : previous_id,
                              upgrade ? usb_menu::adopt_upgrade : usb_menu::adopt_previous) != s_ok)
        return fail(not_added(upgrade));
    (upgrade ? sv.upgrade : sv.previous) = 1;
    return os_begin(upgrade ? sv_upgrade : sv_previous);
}
uint32_t other_adding() {
    const bool upgrade = sv.stage == sv_upgrade;
    uint32_t& done = upgrade ? sv.upgrade : sv.previous;
    usb_menu::JobView v;
    const JobNow job = job_poll(v, sv.job);
    if (job == job_runs) return os_running(v);
    if (job == job_done) {
        if (usb_menu::page_claim() || !xyf_boot::catalog()) return moved(false);
        done = 2;
        sv.stage = sv_check;
        return 1;
    }
    if (v.error == 4 ||
        v.error == 9) { // none, or not another OS (nor upgrade/'s): with no OS 1.2.1 either, nothing boots
        done = 3;
        sv.stage = sv_check;
        return 1;
    }
    return fail_code(v.error, not_added(upgrade));
}
// what the first start found (usb_menu adopt_found): OS 1.2.1's content set (its files as they are), the
// previous entry's saved official copies, xy-forever/found.json.
uint32_t found() {
    if (usb_menu::adopt_start(adopt_id, usb_menu::adopt_found) != s_ok) return fail(unread_content);
    sv.found = 1;
    run.job_phase = run.job_done = run.job_total = 0;
    run.mb = 1;
    run.passes = 0; // the content: one pass (its total grows as it lists)
    return job_begin(sv_finding);
}
void finding_steps() { // its own step (its MiB count, its own bar); a resumed setup passes the copy's at once
    setup_step(2, "Adding firmware to the library");
    setup_step(3, "Reading content");
}
uint32_t finding() {
    usb_menu::JobView v;
    const JobNow job = job_poll_stop(v);
    if (job == job_runs) {
        const bool phase = job_counts(v);
        if (phase) finding_steps();
        return moved(phase);
    }
    if (job == job_done) {
        finding_steps(); // done before a pass saw it run
        if (usb_menu::page_claim() || !xyf_boot::catalog()) return moved(false);
        sv.found = 2;
        sv.stage = sv_check;
        return 1;
    }
    if (run.cancel && v.error == 19) return stopped();
    return fail_code(v.error, unread_content);
}
// a switch from the official content needs the stock base's content set (firmware/<base>/content.sha256,
// firmware.version): an OS 1.2.1 entry the web install adopted has none, so the adoption job's content mode makes it
// from the live official content first (a no-op when it is there); once it reads content, the screen is its own
// (title, the bytes read as the whole bar).
const char* build_title XYF_DATA = 0;
uint32_t content_set() {
    if (usb_menu::adopt_start(sv.base, usb_menu::adopt_content) != s_ok)
        return fail("Can't check OP-XY 1.2.1's content.");
    sv.shown = 1; // a long job before the plan
    build_title = run.title;
    run.job_phase = run.job_done = run.job_total = 0;
    return job_begin(sv_content_set);
}
void reading_screen(bool on) { // a new job number: the screen drawn whole
    if (!run.reading == !on) return;
    run.reading = on ? 1u : 0u;
    run.title = on ? "Reading OP-XY 1.2.1 content" : build_title;
    run.job = (on ? 0x20000u : 0x10000u) + sv.serial;
    if (!run.plan_total) run.bar = 0; // the setup's bar never goes back
}
uint32_t content_setting() {
    usb_menu::JobView v;
    const JobNow job = job_poll_stop(v);
    if (job == job_runs) {
        const bool reads = v.total && !run.reading;
        if (reads) reading_screen(true);
        return moved(job_counts(v) || reads);
    }
    if (job == job_done) { // the window closed: the check again (a boot once: the switch)
        if (usb_menu::page_claim()) return moved(false);
        reading_screen(false);
        if (sv.cset == 1) { // check()'s: back to the check
            sv.cset = 2;
            usb_menu::menu_log_event("content set: written for", sv.base);
            sv.stage = sv_check;
            return 1;
        }
        sv.stage = sv_pack_scan; // a boot once: the content packs, then the switch (sv.next)
        return 1;
    }
    reading_screen(false);
    if (run.cancel && v.error == 19) return stopped(); // (the check's own: before the plan, nothing changed)
    if (sv.cset == 1) { // check()'s: skipped, whatever stopped it
        sv.cset = 3;
        char d[12];
        xyf::decimal_text(d, v.error);
        usb_menu::menu_log_event("content set: skipped, error", d, sv.base);
        sv.stage = sv_check;
        return 1;
    }
    if (v.error == 15) { // another firmware's content installed: the switch uses the saved official list
        sv.stage = sv_pack_scan; // the content packs first
        return 1;
    }
    return fail_code(v.error, "Can't save OP-XY 1.2.1's content list.");
}
// The record the plan writes, into the document buffer (sv.length bytes; 0: fail said why): the base, and the pack inputs.
uint32_t compose() {
    xg::Record r; // field by field: a struct copy is a memcpy call on Blackfin
    xg::clear(r, xg::present);
    copy(r.base, sv.base, sizeof(r.base));
    uint32_t bytes = 0;
    const uint32_t code = read_record(bytes);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail(io.config_error ? io.config_error : unread_settings);
    if (!(sv.length = encode_config(r))) return fail("The saved settings don't fit.");
    return 1;
}
// a pack_save's (or a base pick's) write at a quiet moment: the record as saved with choice, by the config job
// (the default unchanged). 0: nothing to write; 1: waiting or writing; 2: it failed (pack_write_failed: pack_dirty
// stays, tried again at the next quiet moment until pack_tries; now: at once).
uint32_t packs_pick(bool now) {
    if (ppick.stage == 1) {
        usb_menu::JobView v;
        const JobNow job = job_poll(v, ppick.job);
        if (job == job_runs) return 1;
        ppick.stage = 0;
        if (job != job_done) return pack_write_failed();
        ppick.failed = 0;
        rec.state = xg::unread; // read back (pump): choice follows the file once nothing else is pending
        if (ppick.written == ppick.flips) pack_dirty = 0;
    }
    if (ppick.written == ppick.flips) return 0;
    if (!now && pack_gave_up()) return 2;
    if (!now && cycles_div1024() - ppick.since < quiet_units) return 1;
    if (usb_menu::page_claim() || usb_menu::page_held() || usb_menu::page_serving() != s_ok) return 1;
    uint32_t bytes = 0;
    const uint32_t code = read_record(bytes);
    if (code == xyf::usbp::s_busy) return 1;
    if (code != s_ok) return pack_write_failed();
    const char* base = config_startup();
    if (!base && rec.state != xg::present) return pack_write_failed();
    const bool have = rec.state == xg::present;
    xg::Record r;
    xg::clear(r, xg::present);
    copy(r.base, startup_next[0] ? startup_next : have ? rec.base : base, sizeof(r.base));
    const uint32_t length = encode_config(r);
    if (!length) return pack_write_failed();
    const uint32_t stored = usb_menu::config_store(reinterpret_cast<const char*>(buffers().document), length, "");
    if (stored == xyf::usbp::s_busy) return 1;
    if (stored != s_ok) return pack_write_failed();
    usb_menu::JobView v;
    usb_menu::job_view(v);
    ppick.job = v.id;
    ppick.stage = 1;
    ppick.written = ppick.flips;
    return 1;
}
// The fingerprint (converge.hpp): the exact selected record bytes, hashed with the default it converged to
// (sv.target). The config job writes it (quiet: no
// catalog fetch) only when the stored text differs. Unreadable: nothing stored (the next power-on converges again).
uint32_t mark() {
    uint32_t bytes = 0, got = 0, n = 0;
    auto& work = *static_cast<MetadataWork*>(usb_menu::mods_metadata_work());
    uint32_t code = usb_menu::page_serving();
    if (code == s_ok) code = config_io::read(io.config_scan, work.raw, bytes, usb_menu::page_mount());
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code == xyf::usbp::s_not_found) {
        code = s_ok;
        bytes = 0;
    }
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    char want[xc::mark_max], version[xc::os_version_max];
    uint8_t stored[xc::mark_max + 1];
    if (code == s_ok && h.update(work.raw, bytes) && h.finish(d))
        n = xc::mark_text(want, sizeof(want), d.bytes, sv.target, version_text(index_of(sv.target), version));
    m::plan_complete(run); // nothing left before the boot: every dot lit
    sv.stage = sv_boot;
    if (!n) return 1;
    code = fc::read_file(xc::mark_path, 0, false, stored, sizeof(stored), got, usb_menu::page_mount());
    if (code == s_ok && xc::mark_same(want, n, stored, got)) return 1; // stored already: nothing written
    if (usb_menu::mark_store(want, n) != s_ok) return 1;
    return job_begin(sv_marking);
}
// The workspace swap for sv.target, once: ws_done at once when workspaces are off, else sv_workspace after its job.
uint32_t workspace_step() {
    if (!usb_menu::settings_load()) return moved(false);
    if (!usb_menu::settings().workspaces) {
        sv.ws_done = 1;
        return 0;
    }
    const uint32_t code = usb_menu::workspace_swap(sv.target);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail_code(code, no_workspace);
    return job_begin(sv_workspace);
}
// firmware.version for sv.target, once: os_done at once when it says that already, else sv_version after its job. Written
// or not, it boots. A boot once ends the fingerprint first: the next plain power-on then puts the default's back.
uint32_t version_step() {
    const uint32_t i = index_of(sv.target);
    char text[xc::os_version_max];
    version_text(i, text);
    if (i == ~0u || !usb_menu::os_version_due(text)) {
        sv.os_done = 1;
        return 0;
    }
    const bool mark = sv.why == why_once && !sv.os_marked;
    const uint32_t code = mark ? usb_menu::mark_store(xc::plan_once_text, sizeof(xc::plan_once_text) - 1) :
                                 usb_menu::os_version_store(text);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (mark) {
        sv.os_marked = 1;
        sv.marked = 0;
    } else sv.os_done = 1;
    return code == s_ok ? job_begin(sv_version) : 0u;
}
// The mods sv.target starts with, once: a build of xyf dev that loads them has its own set (usb_menu_test_mods.cpp), and
// whatever else starts has the owner's. Last, so that a plan that ends before its boot rarely has swapped them.
uint32_t test_mods_step() {
    const uint32_t i = index_of(sv.target);
    const bool test = sv.why == why_once && xg::same(sv.target, "xyf-dev") && i != ~0u &&
                      (xyf_boot::catalog()->items[i].flags & xyf::catalog::flag_loader);
    const uint32_t code = usb_menu::test_mods_swap(test);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok && code != xyf::usbp::s_not_found) return fail_code(code, no_test_mods);
    sv.tm_done = 1;
    return code == s_ok ? job_begin(sv_test_mods) : 0u;
}
// What a boot of sv.target needs besides its content. False: a step of it runs (draw: as pump).
bool boot_ready(uint32_t& draw) {
    if (sv.target[0] && !sv.ws_done) draw = workspace_step();
    if (sv.target[0] && !sv.ws_done) return false;
    if (sv.target[0] && !sv.os_done) draw = version_step();
    if (sv.target[0] && (!sv.os_done || sv.stage == sv_version)) return false;
    if (sv.target[0] && !sv.tm_done) draw = test_mods_step();
    return !sv.target[0] || (sv.tm_done && sv.stage != sv_test_mods);
}
// The stages that begin with a request of storage: they wait until no other work has it.
const uint32_t opens_storage = 1u << sv_plan_mark | 1u << sv_unmark | 1u << sv_mods | 1u << sv_switch |
                               1u << sv_record | 1u << sv_once_mark | 1u << sv_mark;
// The stages that wait for a job and show nothing of it.
const uint32_t waits_for_job = 1u << sv_setup_marking | 1u << sv_plan_marking | 1u << sv_unmarking |
                               1u << sv_mods_saving | 1u << sv_recording | 1u << sv_workspace | 1u << sv_test_mods |
                               1u << sv_version | 1u << sv_marking;
static_assert(sv_test_mods < 32, "a bit for every stage");
bool stage_in(uint32_t set) { return (set >> sv.stage & 1u) != 0; }
// One step of the converge sequence (as pump; every storage request bounded by the file client, jobs in slices): the
// plan's operations in order (switch, record with the default), each a job that already skips what is done, on the
// progress screen. Nonzero: draw again (as pump).
uint32_t converge_follow() {
    auto& pk_plan = buffers().pk_plan;
    if (stage_in(opens_storage) && usb_menu::page_claim()) return moved(false);
    JobNow job = job_lost; // for the stages that only wait for their job: how it ended
    if (stage_in(waits_for_job)) job = job_poll();
    if (job == job_runs) return moved(false);
    switch (sv.stage) {
    case sv_check: { // a job ends first
        if (run.cancel) return stopped();
        if (usb_menu::page_claim()) return moved(false);
        if (usb_menu::page_serving() != s_ok) return fail(no_answer);
        if (sv.why == why_import && sv.unsaved && !sv.migrated) return factory_save();
        if (sv.why == why_import || sv.why == why_free) {
            sv.stage = sv_pack_scan;
            return 1;
        }
        const uint32_t packs = packs_pick(true); // a change not written yet first: the plan is of what is saved
        if (packs == 2) return fail(unsaved_packs);
        return packs ? moved(false) : check();
    }
    case sv_recovery:
    case sv_factory: {
        usb_menu::JobView v;
        const JobNow job = job_poll(v, sv.job);
        if (job == job_runs) {
            run.job_done = v.done;
            run.job_total = v.total;
            if (run.cancel) m::stop_later(run);
            return moved(false);
        }
        if (sv.stage == sv_recovery) {
            sv.stage = sv_check;
            return 1;
        }
        if (job != job_done) { // the imports fail, as in firmware_failed
            if (sv.why == why_import) return fail(unsaved_factory);
            const char* base = config_startup();
            const uint32_t startup = base ? index_of(base) : ~0u;
            if (startup != ~0u && xyf_boot::catalog()->items[startup].flags & xyf::catalog::flag_pending)
                return fail(unsaved_factory);
            usb_menu::menu_log_event("Factory content not saved:", "firmware uploads stay queued");
            sv.waiting = 1;
        }
        sv.migrated = 1;
        sv.stage = sv_check;
        if (sv.why != why_import) run.title = "Applying changes";
        return 1;
    }
    case sv_adopting: return adopting();
    case sv_content_set: return content_setting();
    case sv_previous:
    case sv_upgrade: return other_adding();
    case sv_finding: return finding();
    case sv_setup_marking: {
        if (job != job_done) return fail(no_setup);
        sv.setup = 1;
        sv.stage = sv_check;
        return 1;
    }
    case sv_pack_scan: return pack_scan_step();
    case sv_plan_mark: // the plan unfinished from here (a resumed one says so already)
    case sv_unmark: { // a failed plan ended (then sv_failed)
        const bool mark = sv.stage == sv_plan_mark;
        if (mark && usb_menu::plan_running()) {
            sv.marked = 1;
            sv.stage = sv_pack_step;
            return 1;
        }
        const char* text = mark ? xc::plan_running_text : xc::plan_failed_text;
        const uint32_t code = usb_menu::mark_store(text, xyf_core::text::length(text));
        if (code == xyf::usbp::s_busy) return moved(false);
        if (code !=
            s_ok) { // unrecorded: the plan runs as before plans were resumable (a failure keeps the record: it is resumed)
            sv.stage = mark ? sv_pack_step : sv_failed;
            return 1;
        }
        return job_begin(mark ? sv_plan_marking : sv_unmarking);
    }
    case sv_plan_marking:
    case sv_unmarking: {
        if (sv.stage == sv_unmarking) {
            sv.marked = 0;
            sv.stage = sv_failed;
            return 1;
        }
        sv.marked = job == job_done ? 1u : 0u;
        sv.stage = sv_pack_step;
        return 1;
    }
    case sv_pack_step: return pack_step();
    case sv_pack_running: return pack_running();
    case sv_mods: return mods_step();
    case sv_mods_saving: return mods_saving(job);
    case sv_switch: { // the record made first: the switch's write window serves no reads
        if (sv.why == why_once) { // the pack lists its pack steps changed, saved with the default unchanged
            const uint32_t packs = packs_pick(true);
            if (packs == 2) return fail(unsaved_packs);
            if (packs) return moved(false);
        }
        if (!sv.length && (sv.ops & xc::op_record)) {
            const uint32_t draw = compose();
            if (!sv.length) return draw;
        }
        if (!(sv.ops & xc::op_switch) || is_user(sv.target)) { // a user's firmware: the files as they are
            sv.stage = sv_record;
            return 1;
        }
        const uint32_t i = index_of(sv.target);
        if (i == ~0u) return fail("The firmware isn't in the library.");
        // no record follows (a boot once, or no setup saved): the switch ends its own journal.
        const uint32_t started =
            sv.ops & xc::op_record ? usb_menu::content_switch(sv.target) : usb_menu::content_switch_once(sv.target);
        if (started != s_ok) return fail_code(started, "Can't start installing content.");
        plan_step("Installing content", xyf::step_times::content_ms);
        run.save_stage = 1;
        run.job_done = run.job_total = 0;
        run.counted = 1; // its files
        if (run.cancel && !sv.stay) { // STOP since the pack steps: the switch and the record go on, then the menu
            m::stop_later(run);
            sv.stay = 1;
        }
        return job_begin(sv_switching);
    }
    case sv_switching: {
        usb_menu::JobView v;
        const JobNow job = job_poll(v, sv.job);
        if (job == job_runs) {
            const bool phase = v.done != run.job_done && !run.job_total;
            run.job_done = v.done;
            run.job_total = v.total;
            return moved(phase);
        }
        if (job == job_done) {
            if (!run.job_total) run.job_total = 1; // its files all done
            run.job_done = run.job_total;
            moved(false);
            sv.stage = sv_record;
            return 1;
        }
        if (v.id == sv.job && v.error == 15 && v.status == 5) // content_job.hpp r_catalog: again cannot
            return fail("Can't install content: op1_factory.json was changed.");
        if (v.id == sv.job && v.error == 15 && v.status == 6) { // r_stored: an Open-XY build's are OP-XY 1.2.1's
            const uint32_t row = index_of(sv.target);
            char name[32];
            const bool own = row != ~0u && xyf_boot::catalog()->items[row].kind == xyf::store::kind_official;
            const char* const of =
                own ? xyf::menu::firmware_name(name, sizeof(name), xyf_boot::catalog()->items[row]) : "OP-XY 1.2.1";
            if (sv.unrepaired) { // its .tfw is there: as pack_running says it
                char label[48];
                xg::Out o = {label, label + sizeof(label) - 1, true};
                xg::put(o, "Importing ");
                xg::put(o, of);
                *o.at = 0;
                return fail_code(sv.unrepaired, label, " failed: ", step_why(sv.unrepaired, true));
            }
            return fail(of, " is incomplete: add its .tfw again.");
        }
        return fail("Installing content failed: boot again to repair it.");
    }
    case sv_record: // the record, then the default (the config job)
        if (!(sv.ops & xc::op_record)) { // no record: a boot once boots (no fingerprint), else the fingerprint
            uint32_t draw = 0;
            if (sv.why == why_once && !boot_ready(draw)) return draw;
            m::plan_complete(run); // the plan done: every dot lit before the boot
            // a boot once's plan with a record ("running") ends it first, else the next start resumes it
            sv.stage = sv.why != why_once ? sv_mark : sv.marked ? sv_once_mark : sv_boot;
            return 1;
        }
        if (usb_menu::config_store(reinterpret_cast<const char*>(buffers().document), sv.length, sv.target) != s_ok)
            return fail("Storage is busy: try again.");
        plan_step("Saving settings", xyf::step_times::record_ms);
        run.save_stage = 2;
        run.job_done = 0; // the record, one write
        run.job_total = run.counted = 1;
        return job_begin(sv_recording);
    case sv_recording: {
        if (job == job_done) {
            run.job_done = 1;
            if (!sv.late) m::plan_complete(run); // the plan done: every dot lit before the boot
            sv.stage = sv_mark;
            rec.state = xg::unread; // as written: read again
            pack_dirty = 0; // the record carried choice
            return 1;
        }
        return fail("Can't save the settings: the earlier setup stays.");
    }
    case sv_once_mark: { // no fingerprint (the default is not converged, or a mod not deleted): a plain power-on converges again
        const uint32_t code = usb_menu::mark_store(xc::plan_once_text, sizeof(xc::plan_once_text) - 1);
        if (code == xyf::usbp::s_busy) return moved(false);
        sv.marked = 0;
        sv.stage = sv_boot;
        if (code != s_ok) return 1; // unrecorded: the next menu start resumes a plan with nothing left to do
        return job_begin(sv_marking); // written or not, it boots
    }
    case sv_workspace: { // per-firmware workspace swap for sv.target
        if (job != job_done) return fail(no_workspace);
        sv.ws_done = 1;
        sv.stage = sv.why == why_once ? sv_record : sv_mark;
        return 1;
    }
    case sv_test_mods: {
        if (job != job_done) return fail(no_test_mods);
        sv.stage = sv.why == why_once ? sv_record : sv_mark;
        return 1;
    }
    case sv_version: sv.stage = sv.why == why_once ? sv_record : sv_mark; return 1;
    case sv_mark: { // the record's window closed first
        uint32_t draw = 0;
        if (!boot_ready(draw)) return draw;
        if (sv.late == 2 && !run.cancel && index_of(sv.late_id) != ~0u) { // the firmware that ran, deleted now that
            pk_plan.steps[pk_plan.count].pack =
                uint16_t(xpk::max_packs + index_of(sv.late_id)); // another is the default
            pk_plan.count += sv.late;
            sv.late = 1; // its steps run
            sv.next = sv_mark;
            sv.stage = sv_pack_step;
            return 1;
        }
        if (sv.late == 1) { // done: its mark's clearing written (failed: the next plan clears it)
            if (packs_pick(true) == 1) return moved(false);
            sv.late = 0;
        }
        if (run.cancel) sv.stay = 1; // STOP in a step that went on: the menu, no boot
        if (!usb_menu::mods_kept()) return mark();
        m::plan_complete(run); // a file still to delete: the next power-on tries again
        sv.stage = sv_once_mark;
        return 1;
    }
    case sv_marking: { // written or not, it boots: a fingerprint not stored converges again
        m::plan_complete(run); // nothing left before the boot: every dot lit
        sv.stage = sv_boot;
        return 1;
    }
    default: return 0;
    }
}
// After every step: the plan's jobs share their write window (settle_job), closed before the boot, and at once when the
// plan stops or fails.
void window_follow() {
    // The setup's too, from what it found to its record "done"; before that its jobs need A's new scan.
    if (sv.why == why_adopt && sv.found && sv.stage != sv_failed &&
        (sv.stage != sv_idle || sv.ask || usb_menu::setup_ending()))
        return usb_menu::window_keep();
    switch (sv.stage) {
    case sv_plan_mark:
    case sv_plan_marking:
    case sv_unmark:
    case sv_unmarking:
    case sv_pack_step:
    case sv_pack_running:
    case sv_mods:
    case sv_mods_saving:
    case sv_switch:
    case sv_switching:
    case sv_record:
    case sv_recording:
    case sv_once_mark:
    case sv_workspace:
    case sv_version:
    case sv_test_mods:
    case sv_mark:
    case sv_marking: usb_menu::window_keep(); break;
    default: usb_menu::window_release();
    }
}
