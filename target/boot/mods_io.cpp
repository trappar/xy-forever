#include "boot/mods_io.hpp"
#include "platform/decimal.hpp"
#include "platform/hw.hpp"
#if defined(__bfin__) || defined(XYF_SIM)
#include "platform/clock.hpp"
#include "ui/step_times.hpp" // the steps' expected times
#include "boot/boot.hpp"
#include "records/state_write.hpp" // id_hash
#include "records/store.hpp"
#include "content/stock_recovery.hpp"
#include "link/file_client.hpp"
#include "link/file_engine.hpp"
#include "menu/usb_menu.hpp"
#include "ui/key_ui.hpp" // XYF_LAP (measuring builds)
#include "usb/usb_proto_ids.hpp"
#include "../../native/hash.hpp"
#include "../../native/text.hpp"
#include "records/config_io.hpp"
#include "boot/converge.hpp"
#include "boot/changes.hpp"
#include "content/content.hpp"
#include "records/save_log.hpp"
#include "../../native/json.hpp"
// See mods_io.hpp. Every storage request is one bounded file-client call; a request past its bound marks B's mount
// stale (op 9 before the next open closes what A held).
namespace xy_forever { namespace mods_io {
namespace {
namespace fc = file_client;
namespace m = xyf::mods;
using xyf::usbp::s_ok;
struct Io {
    uint32_t why;          // the status of a failed request
    uint32_t longest;      // the longest pump pass (ms)
    config_io::Scan config_scan;
    const char* config_error;
    char path[240];
};
Io io XYF_DATA = {};
Buffers& buffers() {
    static Buffers* pages XYF_DATA = nullptr;
    if (!pages) pages = &usb_menu::init_mods_buffers();
    return *pages;
}

// The cycle counter in 1024-cycle units (390.625 per ms; ms only for the longest-pass record).
using xyf::clock::cycles_div1024;
const uint32_t redraw_units = redraw_ms * 390u + redraw_ms * 5u / 8u;
const uint32_t quiet_units = quiet_ms * 390u + quiet_ms * 5u / 8u;
const uint32_t settle_units = 2 * quiet_units; // settle's bound
// io.path = the parts joined; false when it does not fit (the path is then cut: never used).
bool path_of(const char* const* parts, uint32_t count) {
    uint32_t n = 0;
    bool fits = true;
    for (uint32_t k = 0; k != count; ++k)
        for (const char* s = parts[k]; *s; ++s) {
            if (n + 1 >= sizeof(io.path)) {
                fits = false;
                break;
            }
            io.path[n++] = *s;
        }
    io.path[n] = 0;
    return fits;
}
void copy(char* out, const char* s, uint32_t room) {
    uint32_t n = 0;
    while (s[n] && n + 1 < room) {
        out[n] = s[n];
        ++n;
    }
    out[n] = 0;
}
uint32_t failed(const fc::Reply& r) {
    if (r.outcome == fc::link) usb_menu::page_mount() = fc::mounted_stale;
    return fc::status(r.outcome);
}
bool present(const char* path) {              // one stat; io.why set when A did not answer
    uint8_t record[fc::record_bytes];
    const fc::Reply r = fc::stat(path, record);                           // op 0x22
    if (r.outcome) {
        io.why = failed(r);
        return false;
    }
    io.why = s_ok;
    return r.value == 0;
}
// The whole small file into the document buffer (all of it: Open-XY 0.0.8's base services.txt is 3.3 KB).
bool read_text(const char* path, uint32_t& bytes) {
    auto& document = buffers().document;
    bytes = 0;
    io.why = fc::read_file(path, 0, false, document, sizeof(document), bytes, usb_menu::page_mount());
    return io.why == s_ok;
}
#include "mods_metadata.ipp"
uint32_t read_record(uint32_t& bytes, bool require_applied = false);
const char* config_startup();                       // mods_save.ipp
// The default library entry when it is a usable official image, else the first one (an official image whose only lack
// is its content counts too): the stock base whose content set a switch from the official content needs.
const char* base_entry() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c) return 0;
    const auto fits = [c](uint32_t i) {
        return i < c->count && (c->items[i].flags & (xyf::catalog::flag_usable | xyf::catalog::flag_content_missing)) &&
               c->items[i].kind == xyf::store::kind_official;
    };
    if (fits(c->default_index)) return c->items[c->default_index].id;
    for (uint32_t i = 0; i != c->count; ++i)
        if (fits(i)) return c->items[i].id;
    return 0;
}
#include "mods_save.ipp"              // the saved configuration and the converge sequence
#include "mods_usb.ipp"               // config.get, config.set
}

bool marks_wait() { return pack_any(xpk::in_deleted); }
const char* mod_switches() { return buffers().switches_view; }
bool mod_switches_known() { return switches_known; }
bool mod_switches_save(const char* text) {
    auto& switches_view = buffers().switches_view;
    if (xg::same(text, switches_view)) return true;
    if (!switches_known || rec.state == xg::failed) return false;
    copy(switches_view, text, sizeof(switches_view));
    pack_dirty = 1;
    if (sv.stage == sv_idle) pack_changed();
    else ch_due = 1; // the running plan's record has it
    return true;
}
bool save_now() { return sv.stage == sv_idle && packs_pick(true) == 1; }
bool unsaved() { return ppick.written != ppick.flips || ppick.stage == 1; }
bool start_looked() {
    return sv.looked || (rec.state != xg::unread && rec.state != xg::none && rec.state != xg::present);
}
bool workspace_mismatch() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || c->default_index >= c->count) return false;
    return usb_menu::workspace_needs_swap(c->items[c->default_index].id);
}
bool version_mismatch() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    char text[xc::os_version_max];
    return c && c->default_index < c->count && !usb_menu::page_claim() && usb_menu::page_serving() == s_ok &&
           usb_menu::os_version_due(version_text(c->default_index, text));
}

// workspace_view: whether a.workspace_due is known (read once SHIFT is down on home)
static uint32_t workspace_read XYF_DATA = 0;
bool workspace_view(xyf::menu::State& a) {
    const bool wanted = a.shift_held && a.screen == xyf::menu::Screen::main && !converging();
    if (wanted && (workspace_read || usb_menu::page_claim() || usb_menu::page_serving() != s_ok))
        return false; // known, or not yet (a job first)
    const bool was = a.workspace_due;
    a.workspace_due = wanted && workspace_mismatch();
    workspace_read = wanted;
    return a.workspace_due != was;
}

bool settling() { return sv.stage == sv_boot && sv.why == why_apply_stay && !sv.fresh; }
// The record and the packs as the plan left them, before home shows again: else it lists changes just made. Bounded: A
// may be gone, or a host's transfer may hold the storage.
static void settle() {
    if (!sv.settle_units) sv.settle_units = cycles_div1024() | 1u;
    const bool unread = rec.state == xg::unread || usb_menu::content_unread();
    if (unread && cycles_div1024() - sv.settle_units < settle_units) return;
    sv.fresh = ch_due = 1;
}

static bool page_wait XYF_DATA = false;
uint32_t pump() {
    const uint32_t begin = cycles_div1024();
    XYF_LAP(lap_mods_entry);
    const uint32_t stage_was = sv.stage;
    uint32_t redraw = converge_follow();
    window_follow();
    XYF_LAP_AT(lap_mods_stage, stage_was); // a plan's step
    // once A serves the library and the record is read: the first start's setup when it is due (no official
    // entry, or its record says it is running), whatever opened the menu; the menu stays. Else the start's own checks
    // (no record and no default, the content cleanup, the base's content set) without applying
    // settings or booting. The menu log says which.
    if (!sv.looked && sv.stage == sv_idle && xyf_boot::catalog() && !usb_menu::page_claim() &&
        usb_menu::page_serving() == s_ok && (rec.state == xg::none || rec.state == xg::present)) {
        sv.looked = 1;
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        const char* base = config_startup();
        if (setup_due()) {
            usb_menu::menu_log_event("setup: due:", base ? "it was not finished" : "no OS in the library");
            converge_begin(why_adopt);
            page_wait = !usb_menu::host_greeted();
            if (page_wait) usb_menu::menu_log_event("setup: waits for the install page");
            redraw = 1;
        } else {
            usb_menu::menu_log_event("setup: not due:", base ? base : "no OS", "is in the library");
            if (usb_menu::plan_running()) { // a plan STOP or a cut left unfinished: it goes on now
                usb_menu::menu_log_event("plan: unfinished:", "it goes on");
                converge_begin(why_resume);
                redraw = 1;
            } else if (base && ((rec.state == xg::none && c->default_index >= c->count) || cset_due(base) ||
                                recovery_due(base))) {
                converge_begin(why_tidy);
                redraw = 1;
            }
        }
    }
    // The saved configuration, once the menu runs and again after a failed sequence.
    uint32_t bytes = 0;
    if (rec.state == xg::unread && (sv.stage == sv_idle || settling()) && !usb_menu::page_claim() &&
        !usb_menu::page_held() && usb_menu::page_serving() == s_ok) {
        const uint32_t code = read_record(bytes);
        if (code != s_ok && code != xyf::usbp::s_busy && code != xyf::usbp::s_link) rec.state = xg::failed;
    }
    if (settling()) settle();
    XYF_LAP_AT(lap_mods_rest, 1);
    // the library's first firmware saved as picked, once installed (an upload: the plan that unpacks it saves it)
    if (sv.looked && sv.stage == sv_idle && !startup_next[0]) {
        const uint32_t first = first_firmware();
        if (first != ~0u && !(xyf_boot::catalog()->items[first].flags & xyf::catalog::flag_pending))
            startup_pick(first);
    }
    if (sv.stage == sv_idle) packs_pick(false); // a pack change, saved once quiet
    if (sv.looked && sv.stage == sv_idle && usb_menu::cleanup_asked(false) && !usb_menu::page_claim() &&
        usb_menu::page_serving() == s_ok && usb_menu::cleanup_asked(true)) {
        converge_begin(why_free);
        redraw = 1;
    }
    const uint32_t pass = xyf::clock::ms_from_units(cycles_div1024() - begin);
    if (pass > io.longest) io.longest = pass;
    return redraw;
}

uint32_t longest_ms() { return io.longest; }

static bool packs_unread XYF_DATA = false; // as of menu_state's last pass
bool menu_state(xyf::menu::State& a) {
    auto& changes_list = buffers().changes_list;
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const bool have = rec.state == xg::present;
    // The plan of the saved inputs (converge.hpp) as far as the catalog tells.
    const char* base = config_startup();
    const uint32_t def = c ? c->default_index : ~0u;
    const xc::Inputs in = {base ? base : ""};
    const xc::Actual act = {&rec, c && def < c->count ? c->items[def].id : "", installed(index_of(in.startup)),
                            installed(def), 0};
    const bool read = have || rec.state == xg::none;
    const uint32_t ops = read && base ? xc::plan(in, act).ops : 0u;
    const bool waiting = unsaved(); // a change not written yet: PLAY writes it, then converges
    if (packs_unread != usb_menu::content_reading()) ch_due = 1; // the packs just read: their changes with them
    packs_unread = usb_menu::content_reading();
    if (ch_due || cycles_div1024() - ch_units >= redraw_units) { // at most every redraw_ms, and at once after a change
        ch_due = 0;
        ch_units = cycles_div1024();
        const bool review = a.screen == xyf::menu::Screen::changes;
        xch::Row selected, asked; // Review's selection, and the row a key just asked to undo, stay on their change
        xch::hold(selected, changes_list, a.changes_selected);
        xch::hold(asked, changes_list, a.entry);
        changes_compute(base, pick_planned(in, act, read, ops));
        const uint32_t to = xch::where(changes_list, selected);
        if (to != ~0u) a.changes_selected = to;
        if (review) a.entry = xch::where(changes_list, asked); // (gone: nothing to undo)
    }
    const xch::List& l = changes_list;
    const char* const last = last_startup();
    const uint32_t sum =
        xch::sum(l) ^ (last ? xyf::state_write::id_hash(last) : 0u); // (what a firmware row's undo picks)
    const bool rows_moved = a.changes != &l || sum != changes_sum;
    changes_sum = sum;
    a.changes = &l;
    a.change_was = last ? &c->items[index_of(last)] : 0;
    if (a.changes_selected >= l.count) a.changes_selected = l.count ? l.count - 1 : 0;
    a.pending = waiting || ops || io.config_error || xch::total(l); // a pack change too, a mod's
    // why a boot is refused, known before any step: the packs to unpack do not fit on the disk (the Content
    // page's figure).
    a.refusal_disk = usb_menu::disk_refusal(); // the packs to unpack: global, whatever the base
    a.continue_note = io.config_error;
    char next[sizeof(label)];
    next[0] = 0;
    if (io.config_error) copy(next, "Can't read the saved settings.", sizeof(next));
    else if (!base && have) copy(next, "choose a firmware", sizeof(next));
    else if (have || waiting) {
        const uint32_t b = index_of(in.startup);
        xg::Out o = {next, next + sizeof(next) - 1, true};
        xg::put(o, c && b < c->count ? c->items[b].name : "OP-XY"); // the base, as it boots
        *o.at = 0;
    }
    a.continue_label = next[0] ? label : 0;
    bool startable = false; // an empty library has nothing to choose
    for (uint32_t i = 0; c && i != c->count; ++i) startable |= is_base(i);
    a.unchosen = !base && have && startable;
    bool same_text = true;
    for (uint32_t i = 0; i != sizeof(label) && same_text; ++i) {
        same_text = label[i] == next[i];
        if (!next[i]) break;
    }
    if (!same_text)
        for (uint32_t i = 0; i != sizeof(label); ++i) label[i] = next[i];
    bool home_moved = false;
    { // home's values (the base the next boot starts) and which the next boot changes, by the list's rows
        const uint32_t b = index_of(a.picked[0] ? a.picked : in.startup); // a click not taken yet stays shown
        const xyf::catalog::Item* firmware = c && b < c->count ? &c->items[b] : 0;
        uint32_t marks = 0;
        for (uint32_t i = 0; i != l.count; ++i) {
            const uint32_t k = l.rows[i].kind;
            marks |= k == xch::k_mod || k == xch::k_mod_delete ? 1u << xyf::menu::item_mods :
                     k == xch::k_delete || k == xch::k_pack    ? 1u << xyf::menu::item_content :
                     k == xch::k_startup || k == xch::k_base_delete || k == xch::k_base_import ?
                                                              1u << xyf::menu::item_firmware :
                                                              0u; // other changes: on Review only
        }
        uint32_t doomed = 0, deletable = 0; // the Firmware page's delete marks, and the rows m2 can mark
        for (uint32_t i = 0; c && i != c->count && i != 32; ++i) {
            if (pack_marked(c->items[i].id)) doomed |= 1u << i;
            if (!base_kept(i)) deletable |= 1u << i;
        }
        home_moved =
            firmware != a.firmware || marks != a.home_marks || doomed != a.base_marks || deletable != a.base_deletable;
        a.base_marks = doomed;
        a.base_deletable = deletable;
        a.firmware = firmware;
        a.home_marks = marks;
    }
    return !same_text || rows_moved || home_moved;
}

bool library_read(xyf::menu::State& a) {
    const uint32_t was = changes_sum;
    ch_due = 1; // its rows name firmwares by their place in the library
    menu_state(a);
    return changes_sum == was;
}

void converge_begin(uint32_t why, uint32_t doubt) {
    if (sv.stage != sv_idle) return;
    sv.why = why;
    sv.doubt = why == why_power_on ? doubt : 0u;
    sv.ops = sv.length = sv.adopted = sv.failed = sv.previous = sv.found = sv.no_stock = sv.upgrade = 0;
    sv.verified = sv.migrated = sv.waiting = sv.cset = sv.setup = sv.setup_at = sv.ask = 0;
    sv.marked = sv.stay = sv.stopping = sv.ws_done = sv.tm_done = sv.os_done = sv.os_marked = sv.late = sv.held =
        sv.freed = sv.followed = sv.unrepaired = sv.fresh = sv.settle_units = sv.once = 0;
    sv.plan_steps = sv.step_now = 0; // the last sequence's: factory_save counts a step before any scan sets them
    sv.mods = sv.mod_deletes = 0;
    // the plan worked out before its progress screen shows (pack_scan_step), but for the sequences that stay in
    // the menu and are long before any plan: the setup, the start's checks, a resume, saving startup firmware
    sv.shown = why == why_adopt || why == why_tidy || why == why_resume || why == why_persist ? 1u : 0u;
    sv.looked = 1;
    ++sv.serial;
    sv.reason[0] = 0;
    sv.stage = sv_check; // a change not written yet is written first (converge_follow)
    m::Progress& r = run; // the progress screen from its first frame
    r.job = 0x10000u + sv.serial;
    r.job_phase = r.job_done = r.job_total = 0;
    r.bar = 0;
    r.save = m::save_on;
    r.save_stage = 0;
    r.cancel = 0;
    r.setup = why == why_adopt;
    r.reading = r.mb = r.fixed = 0;
    r.step_now = r.steps = r.counted = r.plan_now = r.plan_steps = 0;
    r.plan_before = r.plan_weight = r.plan_total = 0;
    r.title = why == why_power_on ? "Checking the saved setup" :
              why == why_adopt    ? "Setting up XY Forever" :
              why == why_tidy     ? "Checking OP-XY 1.2.1 content" :
              why == why_once     ? "Booting once" :
              why == why_persist  ? "Saving startup firmware" :
              why == why_resume   ? "Finishing stopped changes" :
              why == why_import   ? "Importing firmware" :
              why == why_free     ? "Freeing space" :
                                    "Applying changes";
    r.head = r.title;
    r.note[0] = 0;
    usb_menu::save_log_begin(); // the save-time log starts at the key
}

bool setup_or_plan() { return converging() || (!sv.looked && xyf_boot::catalog() && rec.state != xg::failed); }
bool converging() { return sv.stage != sv_idle && sv.stage != sv_failed; }
bool saving_startup() { return sv.why == why_persist && converging(); }

// At sv_boot: the menu stays (converge_note), no boot: the setup, the start's checks, a resumed plan, SHIFT + m4, a
// STOP in a step that went on to the end.
bool stays() {
    return sv.why == why_adopt || sv.why == why_tidy || sv.why == why_resume || sv.why == why_persist ||
           sv.why == why_import || sv.why == why_free || sv.why == why_apply_stay || sv.stay;
}

// entry id booted once with its own content: the content packs' steps, the switch (always: a rebuilt entry
// keeps its id), then the boot.
// the stock base's content set first (the content set's job, as before a build; at once when it is there): a switch from
// the official content needs it, and an OP-XY that never saved mods has none.
uint32_t converge_once(const char* id, bool content) {
    const uint32_t i = index_of(id);
    if (i == ~0u) return xyf::usbp::s_not_found;
    if (!(xyf_boot::catalog()->items[i].flags & (xyf::catalog::flag_usable | xyf::catalog::flag_content_missing)))
        return xyf::usbp::s_state; // no os.ldr
    if (pack_marked(id)) return xyf::usbp::s_state; // marked for deletion: the plan would delete it (as startup_check)
    converge_begin(why_once);
    usb_menu::save_log_drop(); // no record follows: the switch writes its own line in the save-time log
    copy(sv.target, id, sizeof(sv.target));
    // the content packs are global: their steps first (pack_scan_step: saved as a pack change, the default
    // unchanged), then the switch; a user's firmware has none (its files as they are), nor a content set before it,
    // nor a boot by name (!content: library.boot refuses an entry whose content is not installed)
    const bool own = content && !is_user(id);
    sv.ops = own ? uint32_t(xc::op_switch) : 0u;
    sv.next = sv_switch;
    sv.stage = sv_pack_scan;
    const char* base = base_entry();
    if (!base || !own || !cset_due(base)) return s_ok;
    copy(sv.base, base, sizeof(sv.base));
    content_set(); // sv_content_set, or failed with the build's reason (the menu says it; mode 0 reports it)
    return s_ok;
}

uint32_t converge_entry() { return sv.why == why_once ? index_of(sv.target) : ~0u; }

const m::Progress& progress() { return run; }
bool importing() { return sv.why == why_import && converging(); }
bool progress_shown() { return converging() && sv.shown; }
bool page_waits() { return page_wait; }
void page_wait_end(const char* why) {
    if (page_wait) usb_menu::menu_log_event("setup: the wait for the page ended:", why);
    page_wait = false;
}
bool booting() { return converging() && !stays(); }
const m::Progress& progress_now() {
    if (converging()) m::progress(run, xyf::clock::ms());
    return run;
}

m::Effect progress_key(uint32_t k, bool pressed) { return m::progress_key(run, k, pressed); }

uint32_t converge_state() {
    if (settling()) return converge_running;
    if (sv.stage == sv_boot && stays()) return converge_note; // added; the menu stays (a resume, a STOP)
    return sv.stage == sv_idle   ? uint32_t(converge_idle) :
           sv.stage == sv_boot   ? uint32_t(converge_boot) :
           sv.stage == sv_failed ? uint32_t(converge_failed) :
                                   uint32_t(converge_running);
}

void converge_before_once() { sv.once = 1; }
bool converge_goes_on() { return sv.stage == sv_boot && sv.once && !run.cancel; }

const char* converge_reason(bool* passes) { // at sv_boot only why_adopt's line (converge_note): what it did
    if (passes) *passes = sv.stage == sv_boot; // a note (a failure stays)
    if (sv.stage != sv_boot) return sv.reason;
    if (sv.why == why_apply_stay && (sv.once ? converge_goes_on() : !(sv.stay && run.cancel)))
        return ""; // the changes are gone from home
    if (sv.stay || sv.once) return sv.reason[0] && !run.cancel ? sv.reason : "Stopped after the changes.";
    if (sv.why == why_resume) return "Stopped changes applied.";
    if (sv.why == why_persist || sv.why == why_import || sv.why == why_free)
        return ""; // nothing to confirm (the host says it)
    if (sv.why == why_adopt) { // what boots now, and where OS 1.2.1 is
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        const uint32_t p = index_of(previous_id), s = index_of(adopt_id);
        xg::Out o = {sv.reason, sv.reason + sizeof(sv.reason) - 1, true};
        if (p != ~0u) {
            xg::put(o, c->items[p].name);
            if (c->items[p].version[0]) xg::put(o, " "), xg::put(o, c->items[p].version);
            xg::put(o, " starts next, ");
            xg::put(o, s != ~0u ? "OP-XY 1.2.1 is on Firmware." : "no OP-XY 1.2.1 found.");
        } else if (s != ~0u) xg::put(o, "OP-XY 1.2.1 is in the library and starts next.");
        else { xg::put(o, "Add firmware anytime: stock recovery is optional."); }
        *o.at = 0;
        return sv.reason;
    }
    return sv.adopted == 2 ? "OP-XY 1.2.1 is in the library and starts next." :
           sv.adopted == 1 ? "OP-XY 1.2.1 starts next." :
           sv.cset == 2    ? "OP-XY 1.2.1's content is checked." :
                             "";
}

void converge_done() {
    // A save never changes settings: Menu at power-on stays as the user set it.
    if (sv.stage == sv_boot && sv.why == why_persist && sv.stay) { // STOP after commit: a note, the host stops
        sv.failed = 1;
        copy(sv.reason, "Stopped after saving: check Firmware, then boot.", sizeof(sv.reason));
    }
    sv.ask = sv.stage == sv_boot && sv.why == why_adopt; // the setup ended: its record "done" next
    if (sv.stage == sv_boot || sv.stage == sv_failed) sv.stage = sv_idle;
    usb_menu::plan_progress(0, 0, ""); // no plan runs
}

bool setup_ended() {
    const bool ended = sv.ask;
    sv.ask = 0;
    if (ended && index_of(adopt_id) == ~0u) page_wait_end("no OP-XY 1.2.1 found"); // home's line says so
    return ended;
}

uint32_t converge_request(uint32_t mode, const char* id, bool content) {
    if (const uint32_t again = usb_menu::must_repeat()) return again;
    if (sv.stage != sv_idle || usb_menu::page_claim()) return xyf::usbp::s_busy;
    if (usb_menu::page_serving() != s_ok) return xyf::usbp::s_link;
    key_ui::take_clicks(); // a click while the request closed A's write window
    if (mode == 1) {
        converge_begin(why_apply);
        return s_ok;
    }
    if (usb_menu::content_unfinished()) return xyf::usbp::s_busy; // the menu's replay first
    if (mode == 3) {
        if (ppick.stage || ppick.written != ppick.flips) return xyf::usbp::s_busy;
        const uint32_t i = index_of(id);
        if (i == ~0u) return xyf::usbp::s_not_found;
        if (!is_base(i) || xg::same(id, "xyf-dev")) return xyf::usbp::s_state;
        converge_begin(why_persist);
        copy(sv.target, id, sizeof(sv.target));
        return s_ok;
    }
    return converge_once(id, content);
}

// Not OP-XY 1.2.1, which may replace its entry: that stays the start's plan's.
uint32_t import_request(const char* id) {
    if (sv.stage != sv_idle || usb_menu::page_claim() || usb_menu::content_unfinished()) return xyf::usbp::s_busy;
    if (usb_menu::page_serving() != s_ok) return xyf::usbp::s_link;
    const uint32_t i = index_of(id);
    if (i == ~0u) return xyf::usbp::s_not_found;
    const auto& item = xyf_boot::catalog()->items[i];
    bool allowed = item.flags & xyf::catalog::flag_pending;
#if defined(XYF_SIM) || defined(XYF_BLE_REHEARSAL)
    // Only the supervised storage test can unpack an installed entry's duplicate without a boot plan.
    // The importer still checks the installed OS and factory list. Never apply unrelated saved changes.
    bool trial = true;
    XYF_SIM_ONLY(trial = xyf_sim::ble_rehearsal());
    if (trial && (item.flags & xyf::catalog::flag_duplicate) &&
        (item.flags & (xyf::catalog::flag_usable | xyf::catalog::flag_content_missing)) &&
        item.kind == xyf::store::kind_official && (xg::same(id, "opxy-125") || xg::same(id, "opxy-126")))
        allowed = true;
#endif
    if (!allowed || xg::same(id, adopt_id) || pack_marked(id)) return xyf::usbp::s_state;
    const uint32_t ready = fc::mount_ready(usb_menu::page_mount()); // (a stat is a raw request)
    if (ready != s_ok) return ready;
    const bool saved = present(xyf::content::managed_list);
    if (io.why != s_ok) return io.why;
#if defined(XYF_SIM) || defined(XYF_BLE_REHEARSAL)
    if (!saved && (item.flags & xyf::catalog::flag_duplicate)) return xyf::usbp::s_state;
#endif
    converge_begin(why_import);
    sv.unsaved = !saved;
    sv.import_job = 0; // once started (converge_report)
    copy(sv.target, id, sizeof(sv.target));
    return s_ok;
}

void converge_report(ConvergeView& v) {
    usb_menu::JobView j;
    usb_menu::job_view(j);
    v.state = sv.stage == sv_boot && !stays() ? 3u : converging() ? 1u : sv.failed ? 2u : 0u;
    v.job = sv.why == why_import && v.state ? sv.import_job : j.state ? j.id : 0u;
    v.reason = v.state == 2 ? sv.reason : "";
}

uint32_t config_view(ConfigView& v) { return remote_view(v); }

void startup_pick(uint32_t index) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (sv.stage != sv_idle || !c || index >= c->count || pack_marked(c->items[index].id)) return; // m2 undoes it first
    copy(startup_next, c->items[index].id, sizeof(startup_next)); // shown at once (config_startup); saved once quiet
    pack_changed();
}

uint32_t startup_hash() {
    const char* id = config_startup();
    return id && index_of(id) != ~0u ? xyf::state_write::id_hash(id) : 0u;
}

void startup_pick_id(const char* id) {
    const uint32_t i = index_of(id);
    if (is_base(i)) startup_pick(i);
}

uint32_t startup_check(const char* id) {
    const uint32_t i = index_of(id);
    if (i == ~0u) return xyf::usbp::s_not_found;
    if (!is_base(i) || pack_marked(id)) return xyf::usbp::s_state;
    if (sv.stage != sv_idle) return xyf::usbp::s_busy;
    return s_ok;
}

uint32_t startup(const char* id) {
    const uint32_t code = startup_check(id);
    if (code == s_ok) startup_pick(index_of(id));
    return code;
}

const char* base_mark(uint32_t index) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (sv.stage != sv_idle || !c || index >= c->count) return 0;
    const char* id = c->items[index].id;
    const bool marked = pack_marked(id);
    if (!marked)
        if (const char* why = base_kept(index)) {
            usb_menu::menu_log_event("firmware: stays", id, why);
            return why;
        }
    const uint32_t code = pack_save(marked ? pack_keep : pack_delete, id);
    if (code) return code == xyf::usbp::s_busy ? "Busy: try again." : "Can't save the change.";
    usb_menu::menu_log_event(marked ? "firmware: keep" : "firmware: delete", id);
    return 0;
}

uint32_t pack_save(uint32_t what, const char* name, bool found) {
    if (!xpk::name_ok(name, xyf_core::text::length(name)) || what < pack_on || what > pack_keep)
        return xyf::usbp::s_bad_request;
    if (sv.stage != sv_idle) return xyf::usbp::s_busy;
    if (rec.state != xg::present && rec.state != xg::none) {
        if (rec.state == xg::failed) rec.state = xg::unread; // pump reads it again
        return xyf::usbp::s_busy;
    }
    if (!buffers().choice.list.saved) { // the first save: the enabled packs stay on
        const char* const* names = 0;
        const xpk::Actual* a = usb_menu::content_unread() ? 0 : usb_menu::content_packs(names);
        if (!a) { // the Sound packs page has not read them
            if (usb_menu::page_claim()) return xyf::usbp::s_busy;
            auto& pk_actual = buffers().pk_actual;
            const uint32_t code = usb_menu::pack_scan_now(pk_actual);
            if (code) return code;
            a = &pk_actual;
        }
        for (uint32_t k = 0; k != a->count; ++k)
            if (a->packs[k].kind == xpk::k_enabled && !pack_edit(pe_on, a->packs[k].id)) return xyf::usbp::s_too_large;
    }
    if (!pack_edit(what == pack_on   ? pe_on :
                   what == pack_off  ? (found ? pe_off_found : pe_off) :
                   what == pack_keep ? pe_unmark_only :
                                       pe_mark,
                   name))
        return xyf::usbp::s_too_large;
    pack_changed();
    return s_ok;
}

const char* undo_all(bool& done) {
    auto& changes_list = buffers().changes_list;
    const char* why = 0;
    done = false;
    for (uint32_t i = changes_list.count; i--;) { // the startup firmware last: a delete mark on the earlier one first
        if (!xch::keep(changes_list.rows[i])) continue;
        bool one = false;
        const char* const said = undo_change(i, one, true);
        done = done || one;
        if (!one && said) why = said;
    }
    return why;
}

const char* undo_change(uint32_t row, bool& done, bool all) {
    const xch::List& l = buffers().changes_list;
    done = false;
    if (row >= l.count || sv.stage != sv_idle) return 0;
    const xch::Row r = l.rows[row];
    ch_due = 1;
    switch (r.kind) {
    case xch::k_pack:
    case xch::k_delete: {
        const char* const* names = 0;
        const xpk::Actual* a = usb_menu::content_packs(names);
        if (!a || r.ref >= a->count) return xyf::menu::note_packs_unread;
        const xpk::Pack& k = a->packs[r.ref];
        uint32_t code = s_ok;
        if (r.kind == xch::k_delete) { // unmarked (by either name): its on or off as saved before
            code = pack_save(pack_keep, k.id);
            if (!code && k.source[0] && pack_marked(k.source)) code = pack_save(pack_keep, k.source);
        } else if (r.on) { // off again, by either name
            code = pack_save(pack_off, k.id, k.kind == xpk::k_foreign);
            if (!code && k.source[0]) code = pack_save(pack_off, k.source);
        } else code = pack_save(pack_on, k.id);
        if (code) return code == xyf::usbp::s_busy ? "Busy: try again." : "Can't save the pack change.";
        break;
    }
    case xch::k_base_delete: { // the delete mark taken away: the firmware stays
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        const uint32_t code = c && r.ref < c->count ? pack_save(pack_keep, c->items[r.ref].id) : xyf::usbp::s_not_found;
        if (code) return code == xyf::usbp::s_busy ? "Busy: try again." : "Can't save the change.";
        break;
    }
    case xch::k_mod:
        if (const char* why = usb_menu::mod_undo(r.ref, !r.on)) return why;
        break;
    case xch::k_mod_delete:
        if (const char* why = usb_menu::mod_keep(r.ref, all)) return why;
        break;
    case xch::k_startup: { // the base the last boot started, picked again (saved once quiet, as a pick)
        const char* was = last_startup();
        const uint32_t i = was ? index_of(was) : ~0u;
        if (i == ~0u) return "Can't find the earlier firmware.";
        if (pack_marked(was)) return xyf::menu::note_marked_first;
        startup_pick(i);
        break;
    }
    case xch::k_base_import: return xyf::menu::note_import;
    default: return xyf::menu::note_applies;
    }
    done = true;
    return undo_say(r);
}

void packs_changing(bool* changes, uint32_t count) {
    const xch::List& l = buffers().changes_list;
    for (uint32_t i = 0; i != count; ++i) changes[i] = false;
    for (uint32_t i = 0; i != l.count; ++i)
        if ((l.rows[i].kind == xch::k_pack || l.rows[i].kind == xch::k_delete) && l.rows[i].ref < count)
            changes[l.rows[i].ref] = true;
}
uint32_t packs_edition() { return (changes_sum ^ ppick.flips) * 2u + (sv.stage == sv_idle ? 1u : 0u); }

bool pack_marked(const char* name) {
    // A mark written by an older build cannot remove the protected entry or unset startup.
    if (xg::same(name, adopt_id)) {
        const uint32_t stock = index_of(adopt_id);
        if (stock != ~0u && base_kept(stock)) return false;
    }
    return pack_lists(name) & xpk::in_deleted;
}

void pack_unmark(const char* name) {
    if (sv.stage != sv_idle || (rec.state != xg::present && rec.state != xg::none) || !pack_marked(name)) return;
    if (!pack_edit(pe_unmark_only, name)) return;
    pack_changed();
}

void pack_found_as(const char* tfw, const char* id) {
    if (sv.stage != sv_idle || (rec.state != xg::present && rec.state != xg::none)) return;
    if (!(pack_lists(tfw) & xpk::in_packs)) return;
    pack_rename(id, tfw);
    pack_changed();
}

void pack_marks_tidy(const xpk::Actual& a) {
    if (a.overflow || !xyf_boot::catalog()) return; // (a firmware's mark: its library read first)
    const xpk::Index& by_name = buffers().by_name;
    if (pack_any(xpk::in_deleted)) xpk::index_packs(buffers().by_name, a);
    each_name(xpk::in_deleted, [&a, &by_name](const char* name) {
        const bool there =
            index_of(name) != ~0u || xpk::names_one(by_name, a, name); // a firmware's mark (the Firmware page's)
        if (!there && !usb_menu::pack_records_left(name)) pack_unmark(name); // (its delete is not over)
    });
}

bool pack_found_off(const char* id) { return pack_lists(id) & xpk::in_off; }

bool pack_wanted(const char* id, const char* source, bool enabled) {
    if (!buffers().choice.list.saved) return enabled;
    return (pack_lists(id) | pack_lists(source)) & xpk::in_packs;
}

uint32_t config_set(uint32_t flags, const char* mods, const char*& reason) { return remote_set(flags, mods, reason); }
uint32_t config_set_mods(uint32_t flags, const char* mods, const char*& reason) {
    const uint32_t code = remote_set(flags, "", reason);
    return code == xyf::usbp::s_ok ? usb_menu::mods_switch(mods, reason) : code;
}
uint32_t config_packs(uint32_t from, char* out, uint32_t room, PacksView& v) {
    return remote_packs(from, out, room, v);
}
uint32_t config_edit_packs(const char* edits, const char*& reason) { return remote_edit_packs(edits, reason); }
uint32_t config_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, const char*& reason) {
    return remote_set_packs(flags, base, mods, packs, reason);
}
}}
#endif
