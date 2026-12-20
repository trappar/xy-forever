// Part of xyf_mods_io.cpp: the saved configuration (xyf_config.hpp), the Mods page's own write of it and the converge
// sequence (#197, xyf_converge.hpp), included in place (in its anonymous namespace).
namespace xg = xyf::config;
namespace xc = xyf::converge;
enum SaveStage : uint32_t {
    sv_idle = 0,
    sv_reading,
    sv_check,
    sv_listing,
    sv_build,
    sv_stamp,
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
    sv_previous, // #407: the previous OS added (adopt_previous)
    sv_finding,  // #407: what the first start found (adopt_found)
    sv_pack_scan,    // #290: the packs on the device read, the pack steps planned
    sv_pack_step,    // the next pack step started
    sv_pack_running, // it runs
    sv_setup_marking, // #289: the setup's record ("running") is written
    sv_plan_mark,     // #291: the plan's record (xyf_converge.hpp plan_running_text) in the fingerprint's place
    sv_plan_marking,
    sv_unmark, // #291: a failed plan ends it (plan_failed_text), then sv_failed
    sv_unmarking,
    sv_applying, // #293: the applied record is written (then the fingerprint)
    sv_upgrade,  // #417: upgrade/'s OS added when it is not OS 1.2.1 (adopt_upgrade)
    sv_once_mark, // #455: a boot once's plan ended (plan_once_text in the plan's record), then sv_marking
    sv_workspace  // #508: per-firmware workspace swap for sv.target
};
// The sequence: why (converge_begin's: which inputs it set, for its texts only), the inputs (count, expanded, safe,
// unverified, base, built), the plan (ops, target), the slot and stamp the record names (a build's new ones), the
// record made for the record step (length bytes in io.buffer).
struct Save {
    uint32_t stage, job, serial, why, ops, unverified, count, expanded, safe, length, adopted, looked, failed;
    // #407: the first start's previous OS (0 not looked at, 1 its job runs, 2 added, 3 none) and what it found (0 not
    // read, 1 its job runs, 2 read); no_stock: why no OS 1.2.1 entry was added (the adoption's error: 4 no file, 10
    // another os.ldr); #417: upgrade/'s OS when it is not OS 1.2.1 (as previous)
    uint32_t previous, found, no_stock, upgrade;
    // #290: the boot plan: the stage check() chose for the mods (after the pack steps), the next pack step, the
    // plan's steps (the pack steps, then build, switch, record) and the one running (job.status, the progress screen)
    uint32_t next, pack_at, plan_steps, step_now;
    // #289: cset: the base's content set from check() (0 not looked at, 1 its job runs, 2 written, 3 skipped); setup:
    // the setup's record written this sequence; setup_at: the setup's step shown (job.status); ask: it ended (its
    // record "done" due)
    uint32_t cset, setup, setup_at, ask;
    // #291: marked: the plan's record says it is unfinished (written or found this sequence); stay: STOP came in a
    // step that goes on to the end (a build's commit, the switch, the record): no boot after it, the menu; stopping:
    // fail() of a STOP (the plan stays unfinished)
    uint32_t marked, stay, stopping;
    uint32_t noted; // #293: the applied record compared (and written when it differed) before the fingerprint
    uint32_t doubt; // #507: A's power-on doubt (xyf_converge.hpp Doubt) for why_power_on, else 0
    uint32_t ws_done; // #508: workspace swap completed (or skipped) for this converge sequence
    // #455: the progress screen shows (progress_shown): once the plan is known and has a step worth showing (worth),
    // or from the first frame for a sequence that is long before its plan (the setup, a resume, a content set)
    uint32_t shown;
    char target[32], base[32], built[100], slot[8], stamp[65], reason[80];
};
xg::Record rec XYF_DATA = {};
Save sv XYF_DATA = {};
m::Progress run XYF_DATA = {}; // the progress screen
char label[48] XYF_DATA = {};
char safe_text[32] XYF_DATA = {}; // the safe-mode row
uint32_t rec_set XYF_DATA = 0; // the record's mods= names: their order-free CRC-32 sum (built=)
// The page's own write (#197): a flip (a toggle, Mod memory, unknown bases) is saved to config.json at a quiet moment,
// quiet_ms after the last flip (quick flips: one write), by the config job (the default unchanged). flipped: 1, a flip
// not written yet; 2, its write failed (the next flip or a converge writes it); since: the last flip; stage 1: the
// job (job) runs; 2: written, the record not read back yet (rec keeps the old one meanwhile: no pending=0 between).
// safe (#26, config.set): 0 safe mode as saved; 1 off, 2 on, until that write is done.
struct Pick {
    uint32_t flipped, since, stage, job, safe;
};
Pick pick XYF_DATA = {};
#include "xyf_mods_packs.ipp" // #290: the saved pack inputs
xpk::Actual pk_actual XYF_DATA = {}; // the packs on the device (the plan's scan)
xpk::Plan pk_plan XYF_DATA = {};
uint32_t pk_ms[xpk::max_steps] XYF_DATA = {}; // #418: each pack step's expected time (xyf_step_times.hpp)
uint32_t plan_ms XYF_DATA = 0; // and the whole plan's
char pk_label[xpk::label_bytes] XYF_DATA = {};
const char* pk_title XYF_DATA = 0; // the sequence's own title, back after the pack steps
static const char firmware[] = "/yaffs2/xy-forever/firmware/";
static const char adopt_id[] = "opxy-121", previous_id[] = "previous"; // #178; #407: the previous OS
static const char upgrade_id[] = "upgrade"; // #417: upgrade/'s OS, not OS 1.2.1
uint32_t index_of(const char* id) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    for (uint32_t i = 0; c && id[0] && i != c->count; ++i)
        if (xg::same(c->items[i].id, id)) return i;
    return ~0u;
}
// Library entry i's content is installed (it is usable and nothing is missing).
bool installed(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count && (c->items[i].flags & xyf::catalog::flag_usable) &&
           !(c->items[i].flags & xyf::catalog::flag_content_missing);
}
// #407: library entry i boots alone (an image, not an assembled mod set): a base.
bool is_base(uint32_t i) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    return c && i < c->count &&
           (c->items[i].flags & (xyf::catalog::flag_usable | xyf::catalog::flag_content_missing)) &&
           !(c->items[i].flags & (xyf::catalog::flag_mod_set | xyf::catalog::flag_invalid_record));
}
// A firmware the user added (manifest.json kind user): it boots as it is, so a plan for it runs no content switch and no
// mod build (its own files stay as they are). The content packs are global: their steps run whatever the base.
bool is_user(const char* id) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t i = id ? index_of(id) : ~0u;
    return i != ~0u && c->items[i].kind == xyf::store::kind_user;
}
// The base of the configuration: the record's when it is a base of the library, else the default when it is one (#407:
// the previous OS the first start made the default), else base_entry().
const char* config_base() { // #407: a base picked (base_next) and not read back yet, else the record's
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t i = base_next[0] ? index_of(base_next) : rec.state == xg::present ? index_of(rec.base) : ~0u;
    if (is_base(i)) return c->items[i].id;
    if (c && is_base(c->default_index)) return c->items[c->default_index].id;
    return base_entry();
}
#include "xyf_mods_config.ipp"
#include "xyf_mods_changes.ipp" // #293: the changes list, the applied record

// The selected firmware record's stamp into out (65 bytes); "" when it cannot be read.
void entry_stamp(const char* id, char* out) {
    uint32_t bytes = 0;
    const char* parts[4] = {firmware, id, "/", record::native_name};
    out[0] = 0;
    if ((io.why = usb_service::page_serving()) != s_ok || (io.why = fc::mount_ready(usb_service::page_mount())) != s_ok)
        return;
    if (!path_of(parts, 4)) return;
    // A missing manifest.json starts a name scan of the entry's folder (read_named): finish it here, or the next read
    // (the first mod package's) would continue it for its own name and miss (#393).
    MetadataWork* work = load_native_metadata(bytes);
    while (!work && io.why == xyf::usbp::s_busy && io.metadata_scan.folder) work = load_native_metadata(bytes);
    if (work) {
        const auto status = record::parse(reinterpret_cast<const char*>(work->raw), bytes, work->parse);
        const auto& manifest = work->parse.manifest;
        if (status != json::ok || manifest.status != xyf::manifest::ok ||
            manifest.type != xyf::manifest::type_firmware || !xyf::manifest::has(manifest, xyf::manifest::key_sha256)) {
            io.why = xyf::usbp::s_refused;
            return;
        }
        const char* digits = "0123456789abcdef";
        for (uint32_t i = 0; i != sizeof(manifest.sha256); ++i) {
            out[2 * i] = digits[manifest.sha256[i] >> 4];
            out[2 * i + 1] = digits[manifest.sha256[i] & 15u];
        }
        out[64] = 0;
    }
}
// The sequence ends without booting: the reason for the home menu's status line (converge_reason).
uint32_t fail(const char* a, const char* b = "", const char* c = "") {
    xg::Out o = {sv.reason, sv.reason + sizeof(sv.reason) - 1, true};
    xg::put(o, a);
    xg::put(o, b);
    xg::put(o, c);
    *o.at = 0;
    sv.stage = sv.marked && !sv.stopping ? sv_unmark : sv_failed; // #291: a failure ends the plan
    sv.failed = 1; // menu.converge reports it until the next sequence (#204)
#if defined(XYF_MENU_LOG)
    usb_service::menu_log_event("plan: ended", sv.reason);
#endif
    usb_service::plan_progress(0, 0, "");
    sv.plan_steps = sv.step_now = 0;
    usb_service::save_log_drop(); // a failed sequence writes no line
    rec.state = xg::unread; // read again: the record or the default may have changed
    return 1;
}
const char* prefix() { return "Failed: "; }
// #291: STOP stopped the running step at once: the plan stays unfinished (its record), what is done stays done, and
// the next start goes on from there (PLAY on the first row does it now). Before the plan began: nothing changed.
uint32_t stopped() {
    if (!sv.marked) return fail("Stopped: nothing changed.");
    sv.stopping = 1;
    return fail("Stopped: the next start goes on from here.");
}
// #290: the plan's next step begins: job.status and the menu log say which. A pack step's label is the progress
// screen's title (titled: the mods' steps keep their screens' own titles); #375: and the step has the screen, drawn
// whole, its own bar from the start (pack_steps_end gives it back).
void plan_step(const char* label, uint32_t ms, bool titled = false) {
    if (!sv.plan_steps || sv.why == why_adopt) return; // a sequence without a plan (a boot once), or the setup's own
    ++sv.step_now;
    run.plan_before += run.plan_weight; // #418: the steps done, by their expected time
    run.plan_weight = ms;
    run.plan_total = plan_ms;
    usb_service::plan_progress(sv.step_now, sv.plan_steps, label);
    run.title = label; // #187: the screen's heading, the step of the plan beside it
    run.mb = run.passes = 0;
    run.counted = 1; // #418: every plan step counts
    run.plan_now = sv.step_now;
    run.plan_steps = sv.plan_steps;
    if (titled) {
        run.step_now = sv.step_now;
        run.steps = sv.plan_steps;
        run.job = 0x30000u + (sv.serial << 8) + sv.step_now;
        run.bar = 0;
        run.bar_step = ~0u; // the step's time from its first frame (m::progress)
    }
#if defined(XYF_MENU_LOG)
    char n[24];
    xg::Out o = {n, n + sizeof(n) - 1, true};
    xg::put_number(o, sv.step_now);
    xg::put(o, "/");
    xg::put_number(o, sv.plan_steps);
    *o.at = 0;
    usb_service::menu_log_event("plan: step", n, label);
#endif
}
// #289: the setup's step i of setup_steps begins (once each; a resumed setup passes the done ones at once): job.status,
// the menu log and the progress screen's title say which.
static const uint32_t setup_steps = 5;
void setup_step(uint32_t i, const char* label) {
    if (sv.why != why_adopt || sv.setup_at >= i) return;
    sv.setup_at = i;
    usb_service::plan_progress(i, setup_steps, label);
    run.title = label; // (an adoption's job keeps its MiB count and passes: check() ends them)
    run.plan_now = i;
    run.plan_steps = setup_steps;
    run.plan_before = xyf::step_times::before(xyf::step_times::setup_ms, i - 1, setup_steps); // #418: by time
    run.plan_weight = xyf::step_times::setup_ms[i - 1];
    run.plan_total = xyf::step_times::before(xyf::step_times::setup_ms, setup_steps, setup_steps);
#if defined(XYF_MENU_LOG)
    char n[24];
    xg::Out o = {n, n + sizeof(n) - 1, true};
    xg::put_number(o, i);
    xg::put(o, "/");
    xg::put_number(o, setup_steps);
    *o.at = 0;
    usb_service::menu_log_event("setup: step", n, label);
#endif
}
const char* again() {
    return sv.why == why_safe ? "Safe boot" : sv.why == why_restore ? "Restore mods" : "Boot"; // #187: m4's labels
}
// The progress screen's bar as of now, and a redraw (1) on a stage or phase change (#416: the dots' moves between
// changes are key_ui's frame every frame_ms, #418: the blink's too).
uint32_t moved(bool phase) {
    m::progress(run, xyf::clock::ms_from_units(units() - io.job_units));
    return phase ? 1u : 0u;
}
// The page's selection (which: flag_saved, the saved marks): how many, and built= for it (the order-free sum of each name's CRC-32, as xg::built_text takes it) into sv.built.
uint32_t selection(uint8_t which, const char* base) {
    const m::Page& p = the_page;
    uint32_t set = 0, count = 0;
    for (uint32_t r = 0; r != p.shown; ++r) {
        const m::Package& k = p.packages[p.rows[r]];
        if (!(k.flags & which)) continue;
        const char* id = m::text_at(p, k.id);
        uint32_t n = 0;
        while (id[n]) ++n;
        set += xyf::crc::update(
            k.kind == m::kind_extension ? xyf::crc::update(0, reinterpret_cast<const uint8_t*>("ext-"), 4) : 0u,
            reinterpret_cast<const uint8_t*>(id), n);
        ++count;
    }
    xg::built_text(sv.built, sizeof(sv.built), base, p.generation, set, count, sv.expanded != 0);
    return count;
}
// The saved inputs (the record just read): built= from its mods= line (rec_set).
void saved_inputs(const char* base) {
    sv.count = rec.count;
    sv.expanded = rec.expanded;
    sv.unverified = rec.unverified;
    sv.safe = sv.why == why_safe ? 1u : sv.why == why_restore ? 0u : rec.safe;
    xg::built_text(sv.built, sizeof(sv.built), base, rec.generation, rec_set, sv.count, sv.expanded != 0);
}
// The build of the page's selection (which) into the spare slot: mods.apply's own start.
// #414: mods off (XYF_MODS 0) builds nothing (the plan has no build then): the builder is not linked.
uint32_t start_build(uint8_t which) {
    m::Page& p = the_page;
    if (!xyf::mods_on()) return fail(prefix(), "this build has no mod building.");
    if (!usb_service::home_usb()) return fail(prefix(), "the USB service is off (it runs the build).");
    const uint32_t n = m::request(p, sv.base, sv.unverified != 0, sv.expanded != 0, which, run.job_name,
                                  sizeof(run.job_name), io.buffer, read_bytes - 32);
    if (!n) return fail(prefix(), "too many mods for one request.");
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    if (!h.update(io.buffer, n) || !h.finish(d)) return fail(prefix(), "the request could not be made.");
    for (uint32_t i = 0; i != 32; ++i) io.buffer[n + i] = d.bytes[i];
    uint32_t job = 0, missing = 0;
    const uint32_t code = usb_service::mods_start(io.buffer, n + 32, job, missing);
    if (code != s_ok) {
        m::start_refused(p, code, missing);
        return fail(p.text);
    }
    sv.job = job;
    sv.stage = sv_build;
    plan_step("Building mods", xyf::step_times::build_ms);
    run.save |= m::save_build;
    run.job_phase = run.job_done = run.job_total = run.job_commit = 0;
    return 1;
}
uint32_t adopt(const char* base);
uint32_t adopt_previous();
uint32_t adopt_upgrade();
uint32_t found();
uint32_t content_set();
// #289: the setup's record, "state=running", its first write (a cut after it resumes the setup at the next start).
uint32_t setup_mark() {
    const uint32_t code = usb_service::setup_store(false);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail(prefix(), "the setup could not start.");
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.stage = sv_setup_marking;
    return 1;
}
// #289: base (an official OS 1.2.1 entry whose content is installed, the content state official) has no content.sha256,
// and the live content looks official (usb_service content_set_check: its catalog, without reading the rest): the
// content set's job (adopt_content) writes it and firmware.version from the live content. #507: or it has one, and
// XY Forever saved no official copy yet (an older install): the same job saves it. Once per sequence.
bool cset_due(const char* base) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const uint32_t i = index_of(base);
    if (sv.cset || !installed(i) || c->items[i].kind != xyf::store::kind_official || usb_service::content_unfinished())
        return false;
    const char* v = c->items[i].version;
    if (!(v[0] == '1' && v[1] == '.' && v[2] == '2' && v[3] == '.' && v[4] == '1' && (!v[5] || v[5] == '+')))
        return false;
    const char* parts[3] = {firmware, base, "/content.sha256"};
    const char* why = 0;
    if (!path_of(parts, 3)) return false;
    if (present(io.path)) return usb_service::official_copy_due();
    return io.why == s_ok && usb_service::content_set_check(base, why) == s_ok && !why;
}
// #289, #407: the first start's setup is due: its record (setup_path, else its .old: a cut mid-replace) says it is
// running, or there is no record and no base.
bool setup_due() {
    uint32_t bytes = 0;
    if (read_text(xc::setup_path, bytes) || (io.why == xyf::usbp::s_not_found && read_text(xc::setup_old, bytes)))
        return xc::setup_running(io.buffer, bytes);
    return io.why == xyf::usbp::s_not_found && !config_base();
}
// The inputs (the saved record, with safe= as asked), the actual state, the plan.
uint32_t check() {
    usb_service::save_log_lap(xyf::save_log::p_check);
    run.mb = run.passes = run.counted = 0; // an adoption's bytes ended
    uint32_t bytes = 0;
    const uint32_t code = read_record(false, bytes, sv.why == why_persist);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (io.config_error) return fail(io.config_error);
    if (code != s_ok) {
        char d[12];
        m::decimal(d, code);
        return fail("Failed: the settings could not be read (", d, ").");
    }
    const bool have = rec.state == xg::present;
    if (sv.why == why_safe && !(have && rec.count && rec.slot[0])) return fail("No Open-XY setup with mods is saved.");
    if (sv.why == why_restore && !(have && (rec.count || rec.safe))) return fail("No Open-XY setup to restore.");
    if (sv.why == why_adopt && !sv.setup) return setup_mark(); // #289: the setup's first write
    setup_step(1, "Checking the OS");
    if (sv.why == why_adopt) { // #407: OS 1.2.1 from upgrade/, the OS the device ran before, then what it found
        if (!sv.adopted && index_of(adopt_id) == ~0u) return adopt(0);
        if (!sv.previous && index_of(previous_id) == ~0u) return adopt_previous();
        if (!sv.upgrade && index_of(upgrade_id) == ~0u) return adopt_upgrade();
        if (!sv.found) return found();
    }
    const char* base = config_base();
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!base && sv.why == why_adopt) { // #407: nothing to boot: the setup ends, the menu says so
        sv.stage = sv_boot;
        return 1;
    }
    if (sv.why == why_persist && (!base || !c || c->default_index >= c->count))
        return fail("Complete setup before saving startup firmware.");
    if (!base || (!have && !(c && c->default_index < c->count))) return adopt(base); // #178: nothing to boot yet
    // Keep the requested base in RAM until the switch succeeds. Do not use base_pick:
    // its quiet write would change the saved setup before checking the new content.
    if (sv.why == why_persist) {
        if (!is_base(index_of(sv.target))) return fail("The startup firmware is not available.");
        if (rec.count && xyf::mods_on() && !rec.safe) return fail("Turn off the selected mods first.");
        const char* stock = base_entry();
        if (stock && cset_due(stock)) {
            copy(sv.base, stock, sizeof(sv.base));
            sv.cset = 1;
            return content_set();
        }
        saved_inputs(sv.target);
        copy(sv.base, sv.target, sizeof(sv.base));
        copy(sv.slot, have ? rec.slot : "", sizeof(sv.slot));
        copy(sv.stamp, have ? rec.stamp : "", sizeof(sv.stamp));
        // The same id can hold a different build. Always reconcile its files, then publish
        // configuration, default and fingerprint. No pack imports, deletions or mod builds.
        sv.ops = xc::op_switch | xc::op_record | xc::op_default;
        sv.step_now = 0;
        sv.plan_steps = 2;
        plan_ms = xyf::step_times::content_ms + xyf::step_times::record_ms; // #418: the two steps' shares
        sv.next = sv_switch;
        sv.stage = sv_pack_scan;
        return 1;
    }
    setup_step(2, "Adding firmware to the library");
    if (cset_due(base)) { // #289: the base's content set, before anything reads it
        copy(sv.base, base, sizeof(sv.base));
        sv.cset = 1;
        return content_set();
    }
    if (sv.why == why_tidy && !sv.adopted) { // the start's own checks only: nothing applied, no boot, no save line
        usb_service::save_log_drop();
        sv.stage = sv_boot;
        return 1;
    } // (made the default: the record and the fingerprint follow, as #178's first start wrote them)
    saved_inputs(base);
    copy(sv.base, base, sizeof(sv.base));
    // The actual state: the slot's stamp read now (the record's slot), the default, the installed content.
    copy(sv.slot, have ? rec.slot : "", sizeof(sv.slot));
    copy(sv.stamp, "", sizeof(sv.stamp));
    if (have && rec.slot[0] && rec.stamp[0] && index_of(rec.slot) != ~0u) {
        entry_stamp(rec.slot, sv.stamp);
        if (io.why == xyf::usbp::s_busy) return moved(false);
        if (io.why == xyf::usbp::s_link) return fail(prefix(), "no answer from storage.");
    }
    const xc::Inputs in = {sv.base, sv.built, sv.count, sv.expanded, sv.safe, !xyf::mods_on() || is_user(sv.base)};
    const xc::Actual a = {&rec,
                          sv.stamp,
                          c && c->default_index < c->count ? c->items[c->default_index].id : "",
                          installed(index_of(sv.base)),
                          installed(have ? index_of(rec.slot) : ~0u),
                          installed(c ? c->default_index : ~0u),
                          sv.doubt & xc::doubt_catalog}; // #507: the switch runs again
    const xc::Plan plan = xc::plan(in, a);
    sv.ops = plan.ops;
    if (sv.why == why_adopt && !have) sv.ops |= xc::op_record; // #289: the setup saves its base as the plan's input
    if (sv.ops & xc::op_default) sv.ops |= xc::op_record; // the config job writes the default with the record
    copy(sv.target, plan.target ? plan.target : "", sizeof(sv.target));
    copy(sv.stamp, have ? rec.stamp : "",
         sizeof(sv.stamp)); // the record's slot and stamp, unless a build replaces them
    // nothing differs: it boots (the fingerprint written if it differs); a build needs the package list first. #290:
    // the pack steps first, in every case.
    sv.next = !sv.ops ? sv_mark : !(sv.ops & xc::op_build) ? sv_switch : sv_listing;
    sv.stage = sv_pack_scan;
    setup_step(4, "Reading content packs");
    return 1;
}
#if defined(XYF_TFW_CHECK)
// #290: the packs on the device and the pack steps the saved inputs need (xyf_pack_plan.hpp); then the plan's size.
// Imports and deletes change the saved lists (an import's .tfw name becomes its folder, the marks are cleared): the
// record is written then, as is a pack change not written yet.
// #455: a plan worth its progress screen: a step that does work (a pack or firmware step, a build, installing content).
// One that only saves settings (the record, the fingerprint) boots without it.
bool worth(uint32_t pack_steps, uint32_t ops) { return pack_steps || (ops & (xc::op_build | xc::op_switch)); }
uint32_t pack_scan_step() {
    if (run.cancel) return stopped();
    if (usb_service::page_claim()) return moved(false);
    // #293 (B7): refused before any step: the saved mods cannot be built (their list read first), or the packs to
    // unpack do not fit (the Content page's figure, once it knows the sizes). Nothing has started: the menu says why.
    // A resumed plan (#291) is not refused: its partial import already holds some of the space it needs.
    if ((sv.ops & xc::op_build) && sv.why != why_resume) {
        if (io.step == s_idle) open();
        if (io.step != s_done) return moved(false);
        if (the_page.line != m::line_error)
            if (const char* why = m::save_refusal(the_page)) return fail(why);
    }
    if (sv.why != why_resume)
        if (const char* why = usb_service::disk_refusal()) return fail(why);
    const uint32_t code = usb_service::pack_scan(pk_actual);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) {
        char d[12];
        m::decimal(d, code);
        return fail("Failed: the content packs could not be read (", d, ").");
    }
    if (pk_actual.overflow) return fail(prefix(), "too many content packs.");
    if (sv.why == why_persist) {
        // Packs are shared across all bases. Never acknowledge a pending change without applying it.
        saved_pack_plan(pk_actual, pk_plan);
        if (pack_dirty || *pack_deleted() || pk_plan.count) return fail("Apply pending pack changes first.");
        sv.stage = sv.next;
        return 1;
    }
    uint32_t on_n = 0, marks_n = 0;
    // #291: a name saved by its .tfw that is imported already (a plan stopped or cut after its import, before the
    // record): its folder from now on, as the import's own step does (pack_running: one identity). Not for a pack
    // marked for deletion by its folder: its .tfw's name is then a new copy's (put in the inbox again), imported anew.
    for (uint32_t k = 0; k != pk_actual.count; ++k) {
        const xpk::Pack& p = pk_actual.packs[k];
        if ((p.kind != xpk::k_retained && p.kind != xpk::k_enabled) || !p.source[0]) continue;
        const char* listed = pack_on_list(on_n);
        const char* marks = pack_value("deleted", marks_n);
        if (xpk::listed(marks, marks_n, p.id)) continue;
        if (xpk::listed(listed, listed ? on_n : 0, p.source) || xpk::listed(marks, marks_n, p.source))
            pack_edit(pe_rename, p.id, p.source);
    }
    // #470: a name turned on or off that names no pack on the device (a .tfw removed as a duplicate before its name
    // became its pack's, a folder deleted by hand) is forgotten: the record then names only packs.
    const char* const keys[2] = {"packs", "off"};
    for (uint32_t k = 0; k != 2; ++k) {
        uint32_t n = 0;
        const char* names = pack_value(keys[k], n);
        char* const list = pack_marks; // (pack_edit rewrites pack_view)
        for (uint32_t i = 0; i != n; ++i) list[i] = names[i];
        list[n] = 0;
        for (uint32_t at = 0; at < n;) {
            uint32_t e = at;
            while (e < n && list[e] != ',') ++e;
            list[e] = 0;
            if (list[at] && !xpk::names_one(pk_actual, list + at)) pack_edit(pe_forget, list + at);
            at = e + 1;
        }
    }
    const char* on = pack_on_list(on_n);
    if (!on) { // nothing saved yet: the packs stay as they are (the enabled ones on)
        xg::Out o = {pack_next, pack_next + pack_view_bytes - 1, true};
        for (uint32_t k = 0; k != pk_actual.count; ++k)
            if (pk_actual.packs[k].kind == xpk::k_enabled) {
                if (o.at != pack_next) xg::put(o, ",");
                xg::put(o, pk_actual.packs[k].id);
            }
        *o.at = 0;
        on = pack_next;
        on_n = o.ok ? uint32_t(o.at - pack_next) : 0u;
    }
    const char* marks = pack_value("deleted", marks_n);
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    for (uint32_t i = 0; c && i != c->count; ++i) // the firmwares marked for deletion: steps of the same plan
        if (base_doomed(i)) {
            if (pk_actual.count == xpk::max_packs) return fail(prefix(), "too many content packs.");
            xpk::Pack& f = pk_actual.packs[pk_actual.count++];
            f.kind = xpk::k_library;
            f.runs_official = 0;
            copy(f.id, c->items[i].id, sizeof(f.id));
            f.source[0] = 0;
        }
    uint32_t off_n = 0;
    const char* off = pack_value("off", off_n);
    xpk::plan(on, on_n, marks, marks_n, pk_actual, pk_plan, off, off_n);
    bool record = pack_dirty || marks_n != 0 || off_n != 0; // (#424: off= goes at the end)
    for (uint32_t k = 0; k != pk_plan.count; ++k)
        record = record || pk_plan.steps[k].op == xpk::op_import || pk_plan.steps[k].op == xpk::op_delete;
    if (record && sv.why == why_once) ++ppick.flips; // #455: a boot once leaves the default: saved as a pack change
    else if (record) {
        sv.ops |= xc::op_record;
        if (sv.next == sv_mark) sv.next = sv_switch; // the switch stage composes the record (no switch op: none)
    }
    sv.plan_steps = pk_plan.count + ((sv.ops & xc::op_build) ? 1u : 0u) + ((sv.ops & xc::op_switch) ? 1u : 0u) +
                    ((sv.ops & xc::op_record) ? 1u : 0u);
    { // #418: each step's expected time (xyf_step_times.hpp): its share of the dots
        namespace st = xyf::step_times;
        plan_ms = ((sv.ops & xc::op_build) ? st::build_ms : 0u) + ((sv.ops & xc::op_switch) ? st::content_ms : 0u) +
                  ((sv.ops & xc::op_record) ? st::record_ms : 0u);
        uint32_t freed = 0; // the deleted packs' files: freeing space after them
        for (uint32_t k = 0; k != pk_plan.count; ++k) {
            const xpk::Step& s = pk_plan.steps[k];
            const xpk::Pack& pack = pk_actual.packs[s.pack];
            const bool tfw = pack.kind == xpk::k_archive;
            const st::Work w = s.op == xpk::op_import  ? st::w_import :
                               s.op == xpk::op_delete  ? st::w_delete :
                               s.op == xpk::op_collect ? st::w_collect :
                               s.op == xpk::op_take    ? st::w_take :
                                                         st::w_toggle;
            const bool firmware = pack.kind == xpk::k_library;
            const uint32_t files = w == st::w_delete && !tfw && !firmware ? usb_service::pack_files(pack) : 0u;
            freed += files;
            const uint32_t ms =
                firmware ?
                    st::firmware_delete_ms :
                    st::pack_step_time(w, tfw, w == st::w_import ? usb_service::pack_bytes(pack) : 0u, files, freed);
            pk_ms[k] = ms;
            plan_ms += ms;
        }
    }
    if (worth(pk_plan.count, sv.ops)) sv.shown = 1; // #455: the plan known: shown only with work worth showing
    sv.step_now = 0;
    sv.pack_at = 0;
    // #291: a step STOP can stop at once (a pack step, a build) makes the plan resumable: its record first
    sv.stage = pk_plan.count || (sv.ops & xc::op_build) ? sv_plan_mark : sv_pack_step;
    pk_title = run.title;
#if defined(XYF_MENU_LOG)
    char d[12];
    m::decimal(d, sv.plan_steps);
    usb_service::menu_log_event("plan: steps", d, sv.base);
#endif
    return 1;
}
// #418: the step's label (pk_label, the screen's heading): the pack's name as the Content page shows it (usb_service
// pack_title: a .tfw's once the page has read it), else "a content pack" (xpk::label: also where it would be cut).
void pack_heading(const xpk::Step& step) {
    char known[32];
    const xpk::Pack& p = pk_actual.packs[step.pack];
    const uint32_t f = step.op != xpk::op_collect && p.kind == xpk::k_library ? index_of(p.id) : ~0u;
    if (f != ~0u) copy(known, xyf_boot::catalog()->items[f].name, sizeof(known)); // a firmware: its name
    const bool named = f != ~0u || (step.op != xpk::op_collect && usb_service::pack_title(p, known, sizeof(known)));
    xpk::label(step, pk_actual, pk_label, named ? known : 0);
}
uint32_t pack_step() {
    if (sv.pack_at == pk_plan.count) {
        // A still XY Forever before the record is read again (a catalog fetch between: file_client's claim, #281)
        if (pk_plan.count && usb_service::page_claim()) return moved(false);
        if (pk_plan.count && usb_service::page_serving() != s_ok) return fail(prefix(), "no answer from storage.");
        uint32_t marks = 0;
        pack_value("deleted", marks);
        if (marks) pack_clear_marks(); // every marked pack (and firmware) is gone now
        pack_clear_off(); // #424: every pack turned off is ours and off now
        if (pk_plan.count) { // the sequence's screen again (#418: the plan's dots as they are: never back)
            run.title = pk_title;
            run.steps = run.step_now = run.counted = 0;
            run.job = 0x10000u + sv.serial;
            run.bar_step = ~0u;
        }
        sv.stage = sv.next;
        setup_step(5, "Saving settings");
        return 1;
    }
    if (run.cancel) return stopped();
    const xpk::Step& step = pk_plan.steps[sv.pack_at];
    pack_heading(step);
    const uint32_t code = usb_service::pack_job_start(step.op, pk_actual.packs[step.pack], step.link);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) {
        char d[12];
        m::decimal(d, code);
        return fail("Failed: ", pk_label, d[0] ? " could not start." : "");
    }
    plan_step(pk_label, pk_ms[sv.pack_at], true);
    run.job_phase = run.job_done = run.job_total = 0;
    run.counted = 1; // #413, #418: its files (an import's: "0 of ..." until it knows them)
    sv.stage = sv_pack_running;
    return 1;
}
uint32_t pack_running() {
    usb_service::PackJobView v;
    usb_service::pack_job_view(v);
    if (v.state == 1 && run.cancel == 1 && usb_service::pack_job_stop() != xyf::usbp::s_state) run.cancel = 2; // #291
    if (v.state == 1) {
        const bool phase = v.total != run.job_total;
        run.job_done = v.done;
        run.job_total = v.total;
        return moved(phase);
    }
    if (v.error && run.cancel && v.status == xyf::usbp::s_cancelled) return stopped();
    if (v.error) {
        char d[12];
        m::decimal(d, v.status);
        xg::Out o = {sv.reason, sv.reason + sizeof(sv.reason) - 1, true};
        xg::put(o, "Failed: ");
        xg::put(o, pk_label);
        xg::put(o, " (");
        xg::put(o, d);
        xg::put(o, ").");
        *o.at = 0;
        char why[80];
        copy(why, sv.reason, sizeof(why));
        return fail(why);
    }
    run.job_total = v.total ? v.total : 1u; // #418: done, if quicker than any poll of it: its dots lit whole
    run.job_done = run.job_total;
    moved(false);
    const xpk::Step& step = pk_plan.steps[sv.pack_at];
    const xpk::Pack& pack = pk_actual.packs[step.pack];
    if (step.op == xpk::op_import && v.folder[0]) pack_edit(pe_rename, v.folder, pack.id); // one identity
#if defined(XYF_MENU_LOG)
    char removed[12] = "";
    if (step.op == xpk::op_collect) m::decimal(removed, v.status); // the blobs it removed
    if (step.op == xpk::op_import) m::decimal(removed, v.members); // #413: the members it extracted this run
    if (pack.kind == xpk::k_library) m::decimal(removed, v.total); // a firmware: its files, counted and deleted
    usb_service::menu_log_event("plan: done", pk_label, removed);
#endif
    ++sv.pack_at;
    sv.stage = sv_pack_step;
    return 1;
}
#else
uint32_t pack_scan_step() {
    sv.stage = sv.next;
    return 1;
}
uint32_t pack_step() { return 0; }
uint32_t pack_running() { return 0; }
#endif
// #178: no stock entry, or no record and no default (the first start after Track 5): the stock entry adopted from the
// stock updater's own os.ldr (usb_service adopt_start: hashed, copied, read back, renamed in), or only the stock
// entry there made the default; then the check again. Once per sequence (sv.adopted: 2 copied, 1 only the default).
// No catalog (A's library unread): nothing adopted; the adoption itself refuses a library A could not list (e_list).
static const char unread_library[] = "Failed: the library could not be read.";
// #418: an OS file's passes: hashed, copied, read back (in the setup: checked in step 1, copied and read back in 2)
static const uint32_t os_check = 1u << 1, os_copy = 1u << 5 | 1u << 6, os_passes = os_check | os_copy;
uint32_t adopt(const char* base) {
    if (sv.adopted) return fail(prefix(), "no OS in the library.");
    if (!xyf_boot::catalog()) return fail(unread_library);
    if (usb_service::adopt_start(base ? base : adopt_id, base ? usb_service::adopt_default : usb_service::adopt_copy) !=
        s_ok)
        return fail(prefix(), "OP-XY 1.2.1 could not be added.");
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.adopted = base ? 1 : 2;
    sv.stage = sv_adopting;
    sv.shown = 1; // #455: a long job before the plan
    if (sv.why != why_adopt) run.title = "Adding OP-XY 1.2.1";
    run.job_done = run.job_total = 0;
    run.mb = 1; // #412: its bytes, in MiB
    run.passes = sv.why == why_adopt ? os_check : os_passes;
    return 1;
}
uint32_t adopting() {
    usb_service::JobView v;
    usb_service::job_view(v);
    if (v.state == 1 && v.id == sv.job) {
        const bool phase = v.phase != run.job_phase;
        run.job_phase = v.phase;
        run.job_done = v.done;
        run.job_total = v.total;
        if (v.phase >= 5 && sv.why == why_adopt) { // checked: copying
            setup_step(2, "Adding firmware to the library");
            run.passes = os_copy;
        }
        return moved(phase);
    }
    if (v.id == sv.job && v.state == 2 && v.phase == 8) { // the catalog fetched again: the check
        if (usb_service::page_claim() || !xyf_boot::catalog()) return moved(false);
        sv.stage = sv_check;
        return 1;
    }
    if (sv.why == why_adopt && (v.error == 4 || v.error == 10)) { // #407: no OS 1.2.1 in upgrade/: no entry, go on
        sv.adopted = 3;
        sv.no_stock = v.error;
        sv.stage = sv_check;
        return 1;
    }
    if (v.error == 4) return fail("No OP-XY 1.2.1 in upgrade/: no OP-XY 1.2.1 entry.");
    if (v.error == 10) return fail("upgrade/'s OS is not OP-XY 1.2.1: no OP-XY 1.2.1 entry.");
    if (v.error == 17 && v.status == xyf::usbp::s_state)
        return fail("Failed: library entry ", adopt_id, " is incomplete: remove it.");
    if (v.error == 8) return fail(unread_library); // firmware/ID there, but not in A's catalog
    char d[12];
    m::decimal(d, v.error);
    return fail("Failed: OP-XY 1.2.1 could not be added to the library (", d, ").");
}
// #407: the OS the device ran before XY Forever (/yaffs2/previous-os.ldr, which the install page moved there) added as
// library entry "previous" with the content as found, and made the default (usb_service adopt_previous). None there,
// or it is OS 1.2.1 or an XY Forever image: no entry, the setup goes on.
uint32_t adopt_previous() {
    if (usb_service::adopt_start(previous_id, usb_service::adopt_previous) != s_ok)
        return fail(prefix(), "the previous OS could not be added.");
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.previous = 1;
    sv.stage = sv_previous;
    run.job_done = run.job_total = 0;
    run.mb = 1;
    run.passes = sv.why == why_adopt ? os_check : os_passes;
    return 1;
}
// #417: upgrade/'s os.ldr, when it is not OS 1.2.1, added as library entry "upgrade" (usb_service adopt_upgrade): the
// developer's rule takes every OS file there is. After the previous OS: with no OS 1.2.1 entry and no other OS, that
// adoption took upgrade/'s os.ldr as the previous entry (its content as found, the default), and this one finds it held.
// Never the default. None there, OS 1.2.1, or held: no entry, the setup goes on.
uint32_t adopt_upgrade() {
    if (usb_service::adopt_start(upgrade_id, usb_service::adopt_upgrade) != s_ok)
        return fail(prefix(), "upgrade/'s OS could not be added.");
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.upgrade = 1;
    sv.stage = sv_upgrade;
    run.job_done = run.job_total = 0;
    run.mb = 1;
    run.passes = sv.why == why_adopt ? os_check : os_passes;
    return 1;
}
// The previous entry's job (sv_previous), or the upgrade entry's (sv_upgrade).
uint32_t previous_adding() {
    const bool upgrade = sv.stage == sv_upgrade;
    uint32_t& done = upgrade ? sv.upgrade : sv.previous;
    usb_service::JobView v;
    usb_service::job_view(v);
    if (v.state == 1 && v.id == sv.job) {
        const bool phase = v.phase != run.job_phase;
        run.job_phase = v.phase;
        run.job_done = v.done;
        run.job_total = v.total;
        if (phase && v.phase >= 5) {
            setup_step(2, "Adding firmware to the library");
            run.passes = os_copy;
        }
        return moved(phase);
    }
    if (v.id == sv.job && v.state == 2 && v.phase == 8) {
        if (usb_service::page_claim() || !xyf_boot::catalog()) return moved(false);
        done = 2;
        sv.stage = sv_check;
        return 1;
    }
    if (v.error == 4 ||
        v.error == 9) { // none, or not another OS (nor upgrade/'s): with no OS 1.2.1 either, nothing boots
        if (!upgrade && sv.no_stock) return fail("No OS found: put OP-XY 1.2.1 in upgrade/, then start again.");
        done = 3;
        sv.stage = sv_check;
        return 1;
    }
    char d[12];
    m::decimal(d, v.error);
    return fail(upgrade ? "Failed: upgrade/'s OS could not be added (" : "Failed: the previous OS could not be added (",
                d, ").");
}
// #407: found.json's differs into found_differ, 1 or 0 (its exact layout: native json Writer).
void read_found() {
    uint32_t bytes = 0;
    found_differ = ~0u;
    if (!read_text(xyf::content::found_note, bytes)) return;
    static const char key[] = "\"differs\":";
    const char* t = reinterpret_cast<const char*>(io.buffer);
    for (uint32_t at = 0; at + sizeof(key) <= bytes; ++at) {
        uint32_t k = 0;
        while (key[k] && t[at + k] == key[k]) ++k;
        if (key[k]) continue;
        found_differ = t[at + k] == 't';
        return;
    }
}
// #407: what the first start found (usb_service adopt_found): OS 1.2.1's content set (its files as they are), the
// previous entry's saved official copies, xy-forever/found.json.
uint32_t found() {
    if (usb_service::adopt_start(adopt_id, usb_service::adopt_found) != s_ok)
        return fail(prefix(), "the content could not be read.");
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.found = 1;
    sv.stage = sv_finding;
    run.job_phase = run.job_done = run.job_total = 0;
    run.mb = 1;
    run.passes = 0; // the content: one pass (its total grows as it lists)
    return 1;
}
uint32_t finding() {
    usb_service::JobView v;
    usb_service::job_view(v);
    if (run.cancel == 1 && v.state == 1 && v.id == sv.job && usb_service::adopt_stop() != xyf::usbp::s_state) {
        run.cancel = 2;
        usb_service::job_view(v);
    }
    if (v.state == 1 && v.id == sv.job) {
        const bool phase = v.phase != run.job_phase;
        run.job_phase = v.phase;
        run.job_done = v.done;
        run.job_total = v.total;
        if (phase) { // #418: its own step (its MiB count, its own bar); a resumed setup passes the copy's at once
            setup_step(2, "Adding firmware to the library");
            setup_step(3, "Reading content");
        }
        return moved(phase);
    }
    if (v.id == sv.job && v.state == 2 && v.phase == 8) {
        if (usb_service::page_claim() || !xyf_boot::catalog()) return moved(false);
        read_found();
        sv.found = 2;
        sv.stage = sv_check;
        return 1;
    }
    if (run.cancel && v.error == 19) return stopped();
    char d[12];
    m::decimal(d, v.error);
    return fail("Failed: the content could not be read (", d, ").");
}
// #183: the build's base needs its content set (firmware/<base>/content.sha256, firmware.version): an OS 1.2.1 entry
// the web install adopted has none, so the adoption job's content mode makes it from the live official content first
// (a no-op when it is there); once it reads content, the screen is its own (title, the bytes read as the whole bar);
// then the build, its bar from the start.
const char* build_title XYF_DATA = 0;
uint32_t content_set() {
    if (usb_service::adopt_start(sv.base, usb_service::adopt_content) != s_ok)
        return fail(prefix(), "the base's content set could not be checked.");
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.stage = sv_content_set;
    sv.shown = 1; // #455: a long job before the plan
    build_title = run.title;
    run.job_phase = run.job_done = run.job_total = 0;
    return 1;
}
void reading_screen(bool on) { // a new job number: the screen drawn whole
    if (!run.reading == !on) return;
    run.reading = on ? 1u : 0u;
    run.title = on ? "Reading OP-XY 1.2.1 content" : build_title;
    run.job = (on ? 0x20000u : 0x10000u) + sv.serial;
    run.bar = run.bar_step = run.bar_since = 0;
}
uint32_t content_setting() {
    usb_service::JobView v;
    usb_service::job_view(v);
    if (run.cancel == 1 && v.state == 1 && v.id == sv.job && usb_service::adopt_stop() != xyf::usbp::s_state) {
        run.cancel = 2; // #291: its reading ends now (it starts again at the resume: one pass hashes it all)
        usb_service::job_view(v);
    }
    if (v.state == 1 && v.id == sv.job) {
        const bool phase = v.phase != run.job_phase || (v.total && !run.reading);
        if (v.total) reading_screen(true);
        run.job_phase = v.phase;
        run.job_done = v.done;
        run.job_total = v.total;
        return moved(phase);
    }
    if (v.id == sv.job && v.state == 2 && v.phase == 8) { // the window closed: the build (a boot once: the switch)
        if (usb_service::page_claim()) return moved(false);
        reading_screen(false);
        if (sv.cset == 1) { // #289: check()'s: back to the check
            sv.cset = 2;
#if defined(XYF_MENU_LOG)
            usb_service::menu_log_event("content set: written for", sv.base);
#endif
            sv.stage = sv_check;
            return 1;
        }
        if (sv.why == why_once) {
            sv.stage = sv_pack_scan; // #455: the content packs, then the switch (sv.next)
            return 1;
        }
        if (run.cancel) return stopped();
        return start_build(m::flag_saved);
    }
    reading_screen(false);
    if (run.cancel && v.error == 19) return stopped(); // (the check's own: before the plan, nothing changed)
    if (sv.cset == 1) { // #289: check()'s: skipped, whatever stopped it (a build asks again, and says why)
        sv.cset = 3;
        char d[12];
        m::decimal(d, v.error);
#if defined(XYF_MENU_LOG)
        usb_service::menu_log_event("content set: skipped, error", d, sv.base);
#endif
        sv.stage = sv_check;
        return 1;
    }
    if (sv.why == why_once && v.error == 15) { // mods' content installed: the switch uses the saved official list
        sv.stage = sv_pack_scan; // #455: the content packs first
        return 1;
    }
    if (v.error == 9) return fail(prefix(), "the base is not OP-XY 1.2.1 (mods need its content).");
    if (v.error == 15) return fail(prefix(), "mods' content is installed; the base has no content set.");
    char d[12];
    m::decimal(d, v.error);
    return fail("Failed: the base's content set could not be written (", d, ").");
}
uint32_t building() { // the mod job into the spare slot (STOP: job.cancel's stop)
    m::Page& p = the_page;
    usb_service::JobView v;
    usb_service::job_view(v);
    bool refused = false;
    if (run.cancel == 1 && v.state == 1 && v.id == sv.job) { // #291: paused, its output kept for the resume
        if (usb_service::job_stop() != s_ok) { // in the commit: it goes on to the plan's end, then the menu
            m::stop_later(run);
            sv.stay = 1;
            refused = true;
        }
        run.cancel = 2; // asked once
        usb_service::job_view(v);
    }
    if (v.state != 1 || v.id != sv.job) {
        if (v.state == 2 && v.id == sv.job && v.phase == 8) {
            copy(sv.slot, usb_service::job_target(), sizeof(sv.slot));
            sv.stage = sv_stamp;
            return 1;
        }
        if (v.state == 2 && v.id == sv.job && v.phase == 10 && run.cancel) return stopped(); // paused
        if (v.state == 2 && v.id == sv.job) m::job_ended(p, run.job_name, v.phase, v.error, v.status, v.debris);
        else m::say(p, m::line_error, "The build ended.");
        return fail(p.text);
    }
    const bool phase = v.phase != run.job_phase || v.commit != run.job_commit;
    run.job_phase = v.phase;
    run.job_done = v.done;
    run.job_total = v.total;
    run.job_commit = v.commit;
    return moved(refused || phase);
}
// The record the plan writes, into io.buffer (sv.length bytes; 0: fail said why): the inputs, the slot and stamp (the
// build's, else the record's), and the mods= line: the saved marks after a build of the saved selection, else as
// saved (the selected record read again).
uint32_t compose() {
    const m::Page& p = the_page;
    const bool listed = (sv.ops & xc::op_build) != 0;
    xg::Record r; // field by field: a struct copy is a memcpy call on Blackfin
    xg::clear(r, xg::present);
    copy(r.base, sv.base, sizeof(r.base));
    copy(r.profile, listed ? p.profile : rec.profile, sizeof(r.profile));
    copy(r.generation, listed ? p.generation : rec.generation, sizeof(r.generation));
    copy(r.built, listed ? sv.built : rec.built, sizeof(r.built));
    copy(r.slot, sv.slot, sizeof(r.slot));
    copy(r.stamp, sv.stamp, sizeof(r.stamp));
    r.unverified = sv.unverified;
    r.expanded = sv.expanded;
    r.count = sv.count;
    r.safe = sv.safe && r.slot[0] ? 1u : 0u; // as xg::parse reads it back
    char* const text = reinterpret_cast<char*>(io.buffer);
    uint32_t n = 0;
    if (listed) {
        if (!(sv.length = record_text(r, m::flag_saved))) return fail(prefix(), "the settings do not fit.");
        return 1;
    }
    uint32_t bytes = 0;
    const uint32_t code = read_record(false, bytes);
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code != s_ok) return fail(io.config_error ? io.config_error : "Failed: the settings could not be read.");
    // #289: no record yet (the setup saves its base): no mods
    const char* saved = rec.state == xg::present ? xg::value(text, bytes, "mods", n) : "";
    if (saved && rec.state == xg::present) text[saved - text + n] = 0;
    if (!saved || !(sv.length = encode_config(r, saved, false))) return fail(prefix(), "the settings do not fit.");
    return 1;
}
// One step of the page's own write (Pick). now: without waiting for the quiet moment (a converge writes a flip first).
// 0: nothing left to write; 1: waiting or writing; 2: it could not be written (pick.flipped stays).
uint32_t pick_step(bool now) {
    if (pick.stage == 1) { // the config job
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == pick.job) return 1;
        const bool done = v.id == pick.job && v.state == 2 && v.phase == 8;
        pick.stage = done ? 2u : 0u; // read back (pump, or a converge's check): the saved marks follow
        if (done) pick.safe = 0;
        if (!done) {
            if (!pick.flipped) pick.flipped = 2;
            return 2;
        }
    }
    if (!pick.flipped) return 0;
    if (!now && (pick.flipped == 2 || units() - pick.since < quiet_units)) return 1;
    const m::Page& p = the_page;
    if (io.step != s_done || usb_service::page_claim() || usb_service::page_serving() != s_ok) return 1; // the toggles
    if (io.incomplete || io.config_error || (!p.limit && m::chosen(p, false) + m::chosen(p, true))) {
        pick.flipped = 2;
        return 2;
    } // no complete list: nothing to save from. An empty page (no mods/ folder: no base read, limit 0) saves no mods
    uint32_t bytes = 0;
    if (rec.state != xg::present && rec.state != xg::none) {
        const uint32_t code = read_record(false, bytes);
        if (code == xyf::usbp::s_busy) return 1;
        if (code != s_ok) {
            pick.flipped = 2;
            return 2;
        }
    }
    const char* base = config_base();
    if (!base) {
        pick.flipped = 2;
        return 2;
    }
    // The selection and the inputs beside it; what is built (built=, slot=, stamp=) and safe mode (unless pick.safe) stay.
    const bool have = rec.state == xg::present;
    xg::Record r;
    xg::clear(r, xg::present);
    copy(r.base, base, sizeof(r.base));
    copy(r.profile, p.profile, sizeof(r.profile));
    copy(r.generation, p.generation, sizeof(r.generation));
    copy(r.built, have ? rec.built : "", sizeof(r.built));
    copy(r.slot, have ? rec.slot : "", sizeof(r.slot));
    copy(r.stamp, have ? rec.stamp : "", sizeof(r.stamp));
    r.unverified = p.unknown_ok || (have && rec.unverified && xg::same(rec.base, base)) ? 1u : 0u;
    r.expanded = p.expanded ? 1u : 0u;
    r.count = m::chosen(p, false) + m::chosen(p, true);
    r.safe = (pick.safe ? pick.safe == 2 : have && rec.safe) && r.slot[0] ? 1u : 0u; // #293: kept, all off too
    const uint32_t n = record_text(r, m::flag_on);
    const uint32_t code = n ? usb_service::config_store(reinterpret_cast<const char*>(io.buffer), n, "") : 1u;
    if (code == xyf::usbp::s_busy) return 1;
    if (code != s_ok) {
        pick.flipped = 2;
        return 2;
    }
    usb_service::JobView v;
    usb_service::job_view(v);
    pick.job = v.id;
    pick.stage = 1;
    pick.flipped = 0;
    return 1;
}
// #290: a pack_save's write at a quiet moment (as pick_step's): the record as saved (its mods= line) with pack_view, by
// the config job (the default unchanged). 0: nothing to write; 1: waiting or writing; 2: it failed (pack_dirty stays:
// the next pack_save, or a converge's record, writes it).
uint32_t packs_pick(bool now) {
    if (ppick.stage == 1) {
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == ppick.job) return 1;
        const bool done = v.id == ppick.job && v.state == 2 && v.phase == 8;
        ppick.stage = 0;
        if (!done) return 2;
        rec.state = xg::unread; // read back (pump): pack_view follows the file once nothing else is pending
        if (ppick.written == ppick.flips) pack_dirty = 0;
    }
    if (ppick.written == ppick.flips) return 0;
    if (!now && units() - ppick.since < quiet_units) return 1;
    if (reading() || usb_service::page_claim() || usb_service::page_serving() != s_ok) return 1;
    uint32_t bytes = 0, n = 0;
    const uint32_t code = read_record(false, bytes);
    if (code == xyf::usbp::s_busy) return 1;
    if (code != s_ok) return 2;
    const char* base = config_base();
    if (!base) return 2;
    const bool have = rec.state == xg::present;
    char* const text = reinterpret_cast<char*>(io.buffer);
    const char* saved = have ? xg::value(text, bytes, "mods", n) : "";
    if (!saved) saved = "";
    else if (have) text[saved - text + n] = 0;
    xg::Record r;
    xg::clear(r, xg::present);
    copy(r.base, base_next[0] ? base_next : have ? rec.base : base, sizeof(r.base));
    copy(r.profile, have ? rec.profile : "", sizeof(r.profile));
    copy(r.generation, have ? rec.generation : "", sizeof(r.generation));
    copy(r.built, have ? rec.built : "", sizeof(r.built));
    copy(r.slot, have ? rec.slot : "", sizeof(r.slot));
    copy(r.stamp, have ? rec.stamp : "", sizeof(r.stamp));
    r.unverified = have ? rec.unverified : 0u;
    r.expanded = have ? rec.expanded : 0u;
    r.safe = have ? rec.safe : 0u;
    r.count = have ? rec.count : 0u;
    const uint32_t length = encode_config(r, saved, false);
    if (!length) return 2;
    const uint32_t stored = usb_service::config_store(reinterpret_cast<const char*>(io.buffer), length, "");
    if (stored == xyf::usbp::s_busy) return 1;
    if (stored != s_ok) return 2;
    usb_service::JobView v;
    usb_service::job_view(v);
    ppick.job = v.id;
    ppick.stage = 1;
    ppick.written = ppick.flips;
    return 1;
}
// The fingerprint (xyf_converge.hpp): the exact selected record bytes, hashed with the default it converged to
// (sv.target). The config job writes it (quiet: no
// catalog fetch) only when the stored text differs. Unreadable: nothing stored (the next power-on converges again).
uint32_t mark() {
    uint32_t bytes = 0, got = 0, n = 0;
    auto& work = *static_cast<MetadataWork*>(usb_service::mods_metadata_work());
    uint32_t code = usb_service::page_serving();
    if (code == s_ok) code = config_io::read(io.config_scan, work.raw, bytes, usb_service::page_mount());
    if (code == xyf::usbp::s_busy) return moved(false);
    if (code == xyf::usbp::s_not_found) {
        code = s_ok;
        bytes = 0;
    }
    xyf_core::hash::Sha256 h;
    xyf_core::hash::Digest d;
    char want[xc::mark_max];
    uint8_t stored[xc::mark_max + 1];
    if (code == s_ok && h.update(work.raw, bytes) && h.finish(d))
        n = xc::mark_text(want, sizeof(want), d.bytes, sv.target, !xyf::mods_on());
    m::plan_complete(run); // #418: nothing left before the boot: every dot lit
    sv.stage = sv_boot;
    if (!n) return 1;
    code = fc::read_file(xc::mark_path, 0, false, stored, sizeof(stored), got, usb_service::page_mount());
    if (code == s_ok && xc::mark_same(want, n, stored, got)) return 1; // stored already: nothing written
    if (usb_service::mark_store(want, n) != s_ok) return 1;
    usb_service::JobView v;
    usb_service::job_view(v);
    sv.job = v.id;
    sv.stage = sv_marking;
    return 1;
}
// One step of the converge sequence (as pump; every storage request bounded by the file client, jobs in slices): the
// plan's operations in order (build, switch, record with the default), each a job that already skips what is done,
// on the progress screen, never on the Mods page. Nonzero: draw again (as pump).
uint32_t converge_follow() {
    m::Page& p = the_page;
    switch (sv.stage) {
    case sv_reading: // a flip not written yet: its list (the toggles) first, page hidden
        if (run.cancel) return stopped();
        if (io.step == s_idle) open();
        if (io.step != s_done) return moved(false);
        sv.stage = sv_check;
        return 1;
    case sv_check: { // a reading left behind closes first (pump), a job ends
        if (run.cancel) return stopped();
        if (pick.flipped && io.step != s_done) {
            sv.stage = sv_reading;
            return 1;
        }
        if (reading() || usb_service::page_claim()) return moved(false);
        if (usb_service::page_serving() != s_ok) return fail(prefix(), "no answer from storage.");
        const uint32_t write = pick_step(true); // the page's flip written first: the plan is of what is saved
        if (write == 2) return fail(io.config_error ? io.config_error : "Failed: the mods could not be saved.");
        const uint32_t packs = write ? 0u : packs_pick(true); // #290: a pack change too
        if (packs == 2) return fail(prefix(), "the content packs could not be saved.");
        return write || packs ? moved(false) : check();
    }
    case sv_listing: // the saved selection's build: the package list, page hidden
        if (run.cancel) return stopped();
        if (io.step == s_idle) open();
        if (io.step != s_done) return moved(false);
        if (p.line == m::line_error) return fail(p.text);
        if (p.saved_missing || selection(m::flag_saved, sv.base) != sv.count)
            return fail("Failed: saved mods are missing from the mod packages: see the Mods page.");
        if (const char* why = m::save_refusal(p)) return fail(why); // the toggles are the saved marks here
        usb_service::save_log_selection(sv.count, sv.expanded != 0, 0, 0);
        return content_set();
    case sv_build: return xyf::mods_on() ? building() : fail(prefix(), "this build has no mod building."); // #414
    case sv_adopting: return adopting();
    case sv_content_set: return content_setting();
    case sv_previous:
    case sv_upgrade: return previous_adding();
    case sv_finding: return finding();
    case sv_setup_marking: { // #289
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) return moved(false);
        if (v.id != sv.job || v.state != 2 || v.phase != 8) return fail(prefix(), "the setup could not start.");
        sv.setup = 1;
        sv.stage = sv_check;
        return 1;
    }
    case sv_pack_scan: return pack_scan_step();
    case sv_plan_mark: // #291: the plan unfinished from here (a resumed one says so already)
    case sv_unmark: { // #291: a failed plan ended (then sv_failed)
        if (usb_service::page_claim()) return moved(false);
        const bool mark = sv.stage == sv_plan_mark;
        if (mark && usb_service::plan_running()) {
            sv.marked = 1;
            sv.stage = sv_pack_step;
            return 1;
        }
        const char* text = mark ? xc::plan_running_text : xc::plan_failed_text;
        uint32_t n = 0;
        while (text[n]) ++n;
        const uint32_t code = usb_service::mark_store(text, n);
        if (code == xyf::usbp::s_busy) return moved(false);
        if (code != s_ok) { // unrecorded: the plan runs as before #291 (a failure keeps the record: it is resumed)
            sv.stage = mark ? sv_pack_step : sv_failed;
            return 1;
        }
        usb_service::JobView v;
        usb_service::job_view(v);
        sv.job = v.id;
        sv.stage = mark ? sv_plan_marking : sv_unmarking;
        return 1;
    }
    case sv_plan_marking:
    case sv_unmarking: {
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) return moved(false);
        const bool written = v.id == sv.job && v.state == 2 && v.phase == 8;
        if (sv.stage == sv_unmarking) {
            sv.marked = 0;
            sv.stage = sv_failed;
            return 1;
        }
        sv.marked = written ? 1u : 0u;
        sv.stage = sv_pack_step;
        return 1;
    }
    case sv_pack_step: return pack_step();
    case sv_pack_running: return pack_running();
    case sv_stamp:
        if (usb_service::page_claim()) return moved(false); // the commit's window closes
        usb_service::save_log_lap(xyf::save_log::p_stamp);
        entry_stamp(sv.slot, sv.stamp);
        if (io.why == xyf::usbp::s_busy) return moved(false);
        if (!sv.stamp[0]) {
            char d[12];
            m::decimal(d, io.why);
            return fail("Failed: the new Open-XY firmware could not be read back (", d, ").");
        }
        copy(sv.target, sv.slot, sizeof(sv.target));
        sv.stage = sv_switch;
        return 1;
    case sv_switch: { // the record made first: the switch's write window serves no reads
        // (a boot once starts here: a reading of the package list, as check() waits for it, ends first)
        if (usb_service::page_claim() || (sv.why == why_once && reading())) return moved(false);
        if (sv.why == why_once) { // #455: the pack lists its pack steps changed, saved with the default unchanged
            const uint32_t packs = packs_pick(true);
            if (packs == 2) return fail(prefix(), "the content packs could not be saved.");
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
        if (i == ~0u) return fail(prefix(), "the firmware is not in the library.");
        // #204: no record follows (a boot once, or no setup saved): the switch ends its own journal.
        const uint32_t started = sv.ops & xc::op_record ? usb_service::content_switch(sv.target) :
                                                          usb_service::content_switch_once(sv.target);
        if (started != s_ok) return fail(prefix(), "installing content could not start.");
        usb_service::JobView v;
        usb_service::job_view(v);
        sv.job = v.id;
        sv.stage = sv_switching;
        plan_step("Installing content", xyf::step_times::content_ms);
        run.save_stage = 1;
        run.job_done = run.job_total = 0;
        run.counted = 1; // its files
        if (run.cancel && !sv.stay) { // #291: STOP since the build: the switch and the record go on, then the menu
            m::stop_later(run);
            sv.stay = 1;
        }
        return 1;
    }
    case sv_switching: {
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) {
            const bool phase = v.done != run.job_done && !run.job_total;
            run.job_done = v.done;
            run.job_total = v.total;
            return moved(phase);
        }
        if (v.id == sv.job && v.state == 2 && v.phase == 8) {
            if (!run.job_total) run.job_total = 1; // #418: its files all done
            run.job_done = run.job_total;
            moved(false);
            sv.stage = sv_record;
            return 1;
        }
        if (v.id == sv.job && v.error == 15 && v.status == 5) // #507: xyf_content_job.hpp r_catalog: again cannot
            return fail("Installing content failed: another tool changed op1_factory.json.");
        return fail("Installing content failed: ", again(), " again repairs it.");
    }
    case sv_record: // the record, then the default (the config job)
        if (usb_service::page_claim()) return moved(false);
        if (!(sv.ops & xc::op_record)) { // #204: no record: a boot once boots (no fingerprint), else the fingerprint
            if (sv.why == why_once && !sv.ws_done && sv.target[0]) {
                if (!usb_service::settings_load()) return moved(false);
                if (usb_service::settings().workspaces) {
                    const uint32_t code = usb_service::workspace_swap(sv.target);
                    if (code == xyf::usbp::s_busy) return moved(false);
                    if (code != s_ok) return fail(prefix(), "the workspace could not be swapped.");
                    usb_service::JobView v;
                    usb_service::job_view(v);
                    sv.job = v.id;
                    sv.stage = sv_workspace;
                    return 1;
                }
                sv.ws_done = 1;
            }
            m::plan_complete(run); // #418: the plan done: every dot lit before the boot
            // #455: a boot once's plan with a record ("running") ends it first, else the next start resumes it
            sv.stage = sv.why != why_once ? sv_mark : sv.marked ? sv_once_mark : sv_boot;
            return 1;
        }
        if (usb_service::config_store(reinterpret_cast<const char*>(io.buffer), sv.length, sv.target) != s_ok)
            return fail(prefix(), "storage is busy.");
        {
            usb_service::JobView v;
            usb_service::job_view(v);
            sv.job = v.id;
        }
        sv.stage = sv_recording;
        plan_step("Saving settings", xyf::step_times::record_ms);
        run.save_stage = 2;
        run.job_done = 0; // #418: the record, one write
        run.job_total = run.counted = 1;
        return 1;
    case sv_recording: {
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) return moved(false);
        if (v.id == sv.job && v.state == 2 && v.phase == 8) {
            run.job_done = 1;
            m::plan_complete(run); // #418: the plan done: every dot lit before the boot
            sv.stage = sv_mark;
            rec.state = xg::unread; // as written: read again
            pack_dirty = 0; // #290: the record carried pack_view
            return 1;
        }
        return fail("Saving the settings failed: the previous setup is kept.");
    }
    case sv_once_mark: { // #455: no fingerprint (the default is not converged): a plain power-on converges again
        if (usb_service::page_claim()) return moved(false);
        const uint32_t code = usb_service::mark_store(xc::plan_once_text, sizeof(xc::plan_once_text) - 1);
        if (code == xyf::usbp::s_busy) return moved(false);
        sv.marked = 0;
        sv.stage = sv_boot;
        if (code != s_ok) return 1; // unrecorded: the next menu start resumes a plan with nothing left to do
        usb_service::JobView v;
        usb_service::job_view(v);
        sv.job = v.id;
        sv.stage = sv_marking; // written or not, it boots
        return 1;
    }
    case sv_workspace: { // #508: per-firmware workspace swap for sv.target
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) return moved(false);
        if (v.id != sv.job || v.state != 2 || v.phase != 8)
            return fail(prefix(), "the workspace could not be swapped.");
        sv.ws_done = 1;
        if (sv.why == why_once) {
            m::plan_complete(run);
            sv.stage = sv.marked ? sv_once_mark : sv_boot;
        } else sv.stage = sv_mark;
        return 1;
    }
    case sv_mark: // the record's window closed first
        if (usb_service::page_claim()) return moved(false);
        if (!sv.ws_done && sv.target[0]) {
            if (!usb_service::settings_load()) return moved(false);
            if (usb_service::settings().workspaces) {
                const uint32_t code = usb_service::workspace_swap(sv.target);
                if (code == xyf::usbp::s_busy) return moved(false);
                if (code != s_ok) return fail(prefix(), "the workspace could not be swapped.");
                usb_service::JobView v;
                usb_service::job_view(v);
                sv.job = v.id;
                sv.stage = sv_workspace;
                return 1;
            }
            sv.ws_done = 1;
        }
        if (run.cancel) sv.stay = 1; // #291: STOP in a step that went on: the menu, no boot
        if (!sv.noted) { // #293: the applied record first: a cut between leaves the fingerprint old (it converges again)
            const uint32_t noted = applied_note();
            if (noted == 2) return moved(false);
            sv.noted = 1;
            if (noted == 1) {
                sv.stage = sv_applying;
                return 1;
            }
        }
        return mark();
    case sv_applying: { // written or not, the fingerprint follows
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) return moved(false);
        sv.stage = sv_mark;
        return 1;
    }
    case sv_marking: { // written or not, it boots: a fingerprint not stored converges again
        usb_service::JobView v;
        usb_service::job_view(v);
        if (v.state == 1 && v.id == sv.job) return moved(false);
        m::plan_complete(run); // #418: nothing left before the boot: every dot lit
        sv.stage = sv_boot;
        return 1;
    }
    default: return 0;
    }
}
