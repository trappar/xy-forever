#include "xyf_mods_io.hpp"
#if defined(__bfin__) && defined(XYF_MODS_PAGE)
#include "xyf_clock.hpp"
#include "xyf_step_times.hpp" // #418: the steps' expected times
#include "xyf_boot.hpp"
#include "xyf_store.hpp"
#include "file_client.hpp"
#include "file_engine.hpp"
#include "usb_service.hpp"
#include "key_ui.hpp" // #416: XYF_LAP (measuring builds)
#include "usb_proto_ids.hpp"
#include "../native/hash.hpp"
#include "xyf_config_io.hpp"
#include "xyf_converge.hpp"
#include "xyf_mods_switch.hpp"
#include "xyf_changes.hpp"
#include "xyf_content.hpp"
#include "xyf_crc32.hpp"
#include "xyf_save_log.hpp"
#include "xyf_mods_store.hpp"
#include "xyf_package_record.hpp"
// See xyf_mods_io.hpp. The reading is a small state machine: one file-client call per step (a folder
// open, one entry, its close, one stat, or one whole small file), steps while the pass is under
// slice_ms. An open folder is held across passes and closed when the walk ends, fails or the page is
// left; a request past its bound marks B's mount stale (op 9 before the next open closes what A held).
namespace xy_forever { namespace mods_io {
namespace {
namespace fc = file_client;
namespace m = xyf::mods;
using xyf::usbp::s_ok;
#if defined(__bfin__)
#define XYF_DATA __attribute__((section(".data")))
#endif
enum Step : uint32_t {
    s_idle = 0,
    s_serving,
    s_mount,
    s_generations,
    s_store,
    s_base_list,
    s_base_native,
    s_services,
    s_packages,
    s_package_list,
    s_package_native,
    s_saved,
    s_done
};
enum Walk : uint32_t { walk_entry, walk_more, walk_done, walk_missing, walk_failed };
static const uint32_t max_candidates = 8;
struct Candidate {
    char name[32];
};
struct Io {
    uint32_t step, folder, why;                 // why: the status of a failed step
    uint32_t candidate_count, candidate_at, package_at;
    uint32_t drawn, longest, dirty;               // drawn: units() of the last redraw
    uint32_t job_units; // the job's start
    uint32_t waiting;                             // the reading waits for another job (page_claim)
    uint32_t newer, broken;                       // any unreadable native metadata while opening the list
    uint32_t development;                         // #204: development sets skipped (xyf dev's own)
    fc::NameScan metadata_scan;
    config_io::Scan config_scan;
    const char* config_error;
    uint32_t incomplete;                          // the reading ended with an error (the list is not all there)
    Candidate candidates[max_candidates];
    char path[240];
    uint8_t entry[fc::entry_bytes + 4];         // the last folder entry (walk_entry: its name at +11)
    uint8_t buffer[xyf_core::json::document_bytes];
};
m::Page the_page XYF_DATA = {};
Io io XYF_DATA = {};

// Inlined: a function called from several places of one function may be called through a register
// (-Os), which the builder's call audit rejects.
inline __attribute__((always_inline)) bool reading() { return io.step != s_idle && io.step != s_done; }
// The cycle counter in 1024-cycle units (390.625 per ms; ms only for the longest-pass record).
inline __attribute__((always_inline)) uint32_t units() {
    uint32_t low, high;
    __asm__ volatile("%0 = CYCLES; %1 = CYCLES2;" : "=d"(low), "=d"(high));
    return (low >> 10) | (high << 22);
}
const uint32_t slice_units = slice_ms * 390u + slice_ms * 5u / 8u,
               redraw_units = redraw_ms * 390u + redraw_ms * 5u / 8u;
const uint32_t quiet_units = quiet_ms * 390u + quiet_ms * 5u / 8u;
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
    if (r.outcome == fc::link) usb_service::page_mount() = fc::mounted_stale;
    return fc::status(r.outcome);
}
// One request of a walk over io.path (no callbacks: the builder's call audit takes direct calls only).
Walk walk() {
    if (!io.folder) {
        const fc::Reply r = fc::opendir(io.path);                         // op 0x2e
        if (r.outcome) {
            io.why = failed(r);
            return walk_failed;
        }
        if (!r.value || r.value == -1) {
            io.why = xyf::usbp::s_not_found;
            return walk_missing;
        }
        io.folder = uint32_t(r.value);
        return walk_more;
    }
    uint8_t* const entry = io.entry;
    const fc::Reply r = fc::readdir(io.folder, entry);                    // op 0x2f
    if (r.outcome) {
        io.folder = 0;
        io.why = failed(r);
        return walk_failed;
    }   // op 9 closes it at A
    const uint32_t got = fc::readdir_result(r.value);
    if (got == fc::folder_entry) {
        entry[11 + fc::max_name] = 0;
        return walk_entry;
    }
    const fc::Reply c = fc::closedir(io.folder);                          // op 0x30
    io.folder = 0;
    if (c.outcome) {
        io.why = failed(c);
        return walk_failed;
    }
    if (got == fc::folder_end) return walk_done;
    io.why = xyf::usbp::s_storage;
    return walk_failed;
}
void each_generation(const char* name) {
    if (!m::generation_token(name)) return;
    uint32_t at = io.candidate_count;
    if (at == max_candidates) {                  // full: replace the oldest when this one is newer
        if (m::compare_generation(name, io.candidates[at - 1].name) <= 0) return;
        --at;
    } else ++io.candidate_count;
    while (at && m::compare_generation(name, io.candidates[at - 1].name) > 0) {
        io.candidates[at] = io.candidates[at - 1];
        --at;
    }
    copy(io.candidates[at].name, name, 32);
}
const char* entry_name() { return reinterpret_cast<const char*>(io.entry + 11); }
// The candidate generation's folder (mods/<generation>/, #124), or a file of one of its packages, into io.path.
bool generation_path(const char* prefix, const char* package, const char* file) {
    const Candidate& c = io.candidates[io.candidate_at];
    const char* parts[8] = {root, "/", c.name, package[0] ? "/" : "", prefix, package, file[0] ? "/" : "", file};
    return path_of(parts, 8);
}
bool package_path(uint32_t index, const char* file) {
    const m::Package& p = the_page.packages[index];
    return generation_path(p.kind == m::kind_extension ? "ext-" : "", m::text_at(the_page, p.id), file);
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
// The whole small file into io.buffer (all of it: Open-XY 0.0.8's base services.txt is 3.3 KB, past read_bytes).
bool read_text(const char* path, uint32_t& bytes) {
    bytes = 0;
    io.why = fc::read_file(path, 0, false, io.buffer, sizeof(io.buffer), bytes, usb_service::page_mount());
    return io.why == s_ok;
}
#include "xyf_mods_metadata.ipp"
// #204: the name of an Open-XY entry whose content is installed while another entry is the default (xyf dev booted it
// once: the next plain start converges back to the saved setup), else 0.
const char* booted_once() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    for (uint32_t i = 0; c && i != c->count; ++i)
        if (i != c->default_index && c->items[i].kind == xyf::store::kind_open_xy &&
            (c->items[i].flags & xyf::catalog::flag_usable) &&
            !(c->items[i].flags & xyf::catalog::flag_content_missing))
            return c->items[i].name;
    return 0;
}
void finish(const char* error) {              // the list is final
    if (io.folder) {
        fc::closedir(io.folder);
        io.folder = 0;
    }
    io.step = s_done;
    io.incomplete = error ? 1u : 0u;
    the_page.view = m::View::list;
    if (error) m::say(the_page, m::line_error, error);
    else if (io.newer || io.broken)
        m::say(the_page, m::line_info,
               io.newer ? "Some packages need a newer XY Forever." : "Some packages have invalid manifest.json.");
    else if (const char* once = booted_once())
        m::say(the_page, m::line_info, "Booted once: ", once, "; the next start returns to the saved mods.");
    else the_page.line = m::line_none;
    io.dirty = 1;
}
void lost() {
    finish(io.why == xyf::usbp::s_storage ? "Could not read the mod packages (storage error)." :
                                            "Could not read the mod packages: no answer from storage.");
}
// The next base candidate, or the end.
void next_candidate() {
    ++io.candidate_at;
    if (io.candidate_at >= io.candidate_count) {
        finish(io.newer                             ? "The mod packages need a newer XY Forever." :
               io.broken                            ? "The mod packages have invalid manifest.json." :
               io.candidate_count != io.development ? "No complete mod package set found." :
                                                      0);
        return;
    }
    io.step = s_store;
}
uint32_t read_record(bool toggles, uint32_t& bytes, bool require_applied = false);
const char* config_base();                       // xyf_mods_save.ipp
void entry_stamp(const char* id, char* out);
// One step of the reading.
#include "xyf_mods_read.ipp"

// Build: the default library entry as base when it is a usable official image, else the first one.
// An official image whose only lack is the official content (a mod set's content is installed) is
// a base too: mods.apply then reads the saved official catalog.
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
#include "xyf_mods_save.ipp"              // the saved configuration and the converge sequence
#include "xyf_mods_usb.ipp"               // config.get, config.set (#26)
}

m::Page& page() { return the_page; }

void open() {
    m::Page& p = the_page;
    if (rec.state == xg::failed) rec.state = xg::unread;   // try the record again
    p.kind_page = p.detail = false;              // #187: back on Mods itself
    if (p.view == m::View::list && p.shown) return;   // kept for this boot
    if (io.folder) return;                       // (never: pump closes it when the page is left)
    restart_config_lookup();
    m::reset(p);
    io.step = s_serving;
    io.candidate_count = io.package_at = io.newer = io.broken = io.development = 0;
    io.dirty = 1;
    io.waiting = 0;
    m::say(p, m::line_info, "Reading mod packages...");
}

// The page's flips (Pick): each row's toggle, Mod memory and unknown bases, as one number that any flip changes.
uint32_t toggles() {
    const m::Page& p = the_page;
    uint32_t h = (p.expanded ? 1u : 0u) | (p.unknown_ok ? 2u : 0u);
    for (uint32_t r = 0; r != p.shown; ++r) h = h * 33u + (p.packages[p.rows[r]].flags & m::flag_on);
    return h;
}
void flipped() {
    ch_due = 1;
    pick.flipped = 1;
    pick.since = units();
}

m::Effect key(uint32_t k, bool pressed) {
    const uint32_t before = toggles();
    const m::Effect effect = m::key(the_page, k, pressed);
    if (toggles() != before) flipped();          // saved at the next quiet moment
    return effect;
}

void prepare() {
    if (io.step == s_idle && sv.stage == sv_idle) open();
}

const char* memory_flip() {
    const char* why = m::flip_memory(the_page, io.step == s_done);
    if (!why) flipped();
    return why;
}

bool saving() { return pick.stage == 1; }
bool unsaved() { return pick.flipped || pick.stage || ppick.written != ppick.flips || ppick.stage == 1; }
bool workspace_mismatch() {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (!c || c->default_index >= c->count) return false;
    return usb_service::workspace_needs_swap(c->items[c->default_index].id);
}

uint32_t pump(bool shown) {
    const uint32_t begin = units();
    shown = shown || sv.stage == sv_reading || sv.stage == sv_listing || sv.stage == sv_pack_scan || // (#293: its
            // refusal) the sequence reads the list, page hidden,
            remote.stage == 1; // as does config.set (#26)
    XYF_LAP(lap_mods_entry);
    const uint32_t stage_was = sv.stage;
    uint32_t redraw = converge_follow();
    XYF_LAP_AT(lap_mods_stage, stage_was); // #416: a plan's step
    // #289: once A serves the library and the record is read: the first start's setup when it is due (no official
    // entry, or its record says it is running), whatever opened the menu; the menu stays. Else the start's own checks
    // (#178, #334, #289: no record and no default, the content cleanup, the base's content set) without applying
    // settings or booting. The menu log says which.
    if (!sv.looked && sv.stage == sv_idle && !reading() && xyf_boot::catalog() && !usb_service::page_claim() &&
        usb_service::page_serving() == s_ok && (rec.state == xg::none || rec.state == xg::present)) {
        sv.looked = 1;
        read_found(); // #407: the Firmware page's content fact
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        const char* base = config_base();
        if (setup_due()) {
#if defined(XYF_MENU_LOG)
            usb_service::menu_log_event("setup: due:", base ? "it was not finished" : "no OS in the library");
#endif
            converge_begin(why_adopt);
            redraw = 1;
        } else {
#if defined(XYF_MENU_LOG)
            usb_service::menu_log_event("setup: not due:", base ? base : "no OS", "is in the library");
#endif
            if (usb_service::plan_running()) { // #291: a plan STOP or a cut left unfinished: it goes on now
#if defined(XYF_MENU_LOG)
                usb_service::menu_log_event("plan: unfinished:", "it goes on");
#endif
                converge_begin(why_resume);
                redraw = 1;
            } else if (base && ((rec.state == xg::none && c->default_index >= c->count) || cset_due(base))) {
                converge_begin(why_tidy);
                redraw = 1;
            }
        }
    }
    // The saved configuration, once the menu runs and again after a failed sequence.
    uint32_t bytes = 0;
    if ((rec.state == xg::unread || pick.stage == 2) && sv.stage == sv_idle && !reading() &&
        !usb_service::page_claim() && usb_service::page_serving() == s_ok) {
        const uint32_t code = read_record(false, bytes);
        if (code != s_ok && code != xyf::usbp::s_busy) {
            rec.state = xg::failed;
            pick.stage = 0;
        } else if (code == s_ok && shown && io.step == s_done && !redraw)
            redraw = 1; // the saved marks moved (the page: "saved")
        if (code == s_ok) applied_read(bytes); // #293: once per boot
    }
    if (ap.state == ap_unread && (rec.state == xg::present || rec.state == xg::none) && sv.stage == sv_idle &&
        !reading() && !usb_service::page_claim() && usb_service::page_serving() == s_ok) {
        uint32_t bytes = 0; // #293: the applied record's read was busy: the record (its view) and it again
        if (read_record(false, bytes) == s_ok) applied_read(bytes);
    }
    XYF_LAP_AT(lap_mods_rest, 1);
    applied_pump();
    XYF_LAP_AT(lap_mods_rest, 2);
    if (sv.stage == sv_idle) pick_step(false); // a flip saved once quiet (the reading below may wait for it)
    if (sv.stage == sv_idle && pick.stage != 1) packs_pick(false); // #290: a pack change, as a flip
    // While another job owns the slot or its window closes, the reading sends nothing (a request
    // then met a stale folder handle or waited out A's bound). A's handles end with that window: the folder
    // is forgotten, not closed, and the reading starts again from the top once the job is over.
    XYF_LAP_AT(lap_mods_rest, 3);
    const bool busy = reading() && usb_service::page_claim();
    if (busy) {
        io.folder = io.metadata_scan.folder = 0;
        restart_config_lookup();
    }
    if (!shown && reading()) { // left mid-way: close the folder, read again next time
        if (io.folder) {
            fc::closedir(io.folder);
            io.folder = 0;
        }
        fc::close_name_scan(io.metadata_scan, usb_service::page_mount());
        restart_config_lookup();
        io.step = s_idle;
    }
    if (shown && busy && !io.waiting) {
        m::reset(the_page);
        io.step = s_serving;
        io.candidate_count = io.package_at = io.newer = io.broken = io.development = 0;
        io.waiting = 1;
        io.dirty = 1;
        m::say(the_page, m::line_info, "Busy: a build or content change is running.");
    } else if (shown && reading() && io.waiting && !busy) {
        io.waiting = 0;
        io.dirty = 1;
        m::say(the_page, m::line_info, "Reading mod packages...");
    }
    uint32_t end = begin;
    if (shown && busy) {
        end = units();
        if (io.dirty) {
            io.dirty = 0;
            redraw = 1;
        }
    } else if (shown && reading()) {
        do {
            step();
            end = units();
        } while (reading() && end - begin < slice_units);
        if (io.dirty && (!reading() || end - io.drawn >= redraw_units)) {
            io.dirty = 0;
            redraw = 1;
        }
    } else {
        end = units();
        if (shown && io.dirty) { // #187: the changes list's dots moved (changes_marks)
            io.dirty = 0;
            redraw = 1;
        }
    }
    const uint32_t pass = xyf::clock::ms_from_units(end - begin);
    if (pass > io.longest) io.longest = pass;
    if (redraw) { io.drawn = end; }
    return redraw;
}

uint32_t longest_ms() { return io.longest; }

bool menu_state(xyf::menu::State& a) {
    const m::Page& p = the_page;
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const bool listed = io.step == s_done && p.view == m::View::list, have = rec.state == xg::present;
    // The plan of the saved inputs (xyf_converge.hpp) as far as the catalog tells: built= of the saved selection (its
    // mods= names), the slot's stamp as the record says while the slot is in the library (the sequence reads it).
    const char* base = config_base();
    char want[sizeof(rec.built)];
    want[0] = 0;
    if (have && base) xg::built_text(want, sizeof(want), base, rec.generation, rec_set, rec.count, rec.expanded != 0);
    const uint32_t def = c ? c->default_index : ~0u, slot = have ? index_of(rec.slot) : ~0u;
    const xc::Inputs in = {base ? base : "",      want,
                           have ? rec.count : 0u, have ? rec.expanded : 0u,
                           have ? rec.safe : 0u,  !xyf::mods_on() || is_user(base)};
    const xc::Actual act = {&rec,
                            slot != ~0u ? rec.stamp : "",
                            c && def < c->count ? c->items[def].id : "",
                            installed(index_of(in.base)),
                            installed(slot),
                            installed(def),
                            0};
    const bool read = have || rec.state == xg::none;
    const uint32_t ops = read ? xc::plan(in, act).ops : 0u;
    const bool unsaved = pick.flipped || pick.stage; // a flip not written yet: PLAY writes it, then converges
    // #293: the changes list (xyf_changes.hpp), its rows for the menu; a provisional applied record kept once the plan
    // of the saved inputs is empty (written at a quiet moment), else what differs is not known
    if (ap.state == ap_provisional && read && c && sv.stage == sv_idle && !pick.stage) {
        if (!ops && !unsaved && !in.off) { // #393: mods off applies none of the record's mods: not written
            ap.state = ap_present;
            ap.write = ap.bytes ? 1u : 0u;
        } else ap.state = ap_unknown;
    }
    if (ch_due || units() - ch_units >= redraw_units) { // at most every redraw_ms, and at once after a change
        ch_due = 0;
        ch_units = units();
        changes_compute(base, pick_planned(in, act, read, ops), unsaved);
        changes_marks();
    }
    const xch::List& l = changes_list;
    bool rows_moved = a.changes_count != xch::total(l) || a.changes_shown != l.count;
    for (uint32_t i = 0; i != l.count; ++i) {
        const char* t = xch::title(l.rows[i]);
        const char* v = xch::value(l.rows[i]);
        if (!rows_moved && (!xg::same(t, change_titles[i]) || !xg::same(v, change_values[i]))) rows_moved = true;
        change_titles[i] = t;
        change_values[i] = v;
        change_keeps[i] = xch::keep(l.rows[i]); // (the same for the same title and value)
    }
    a.changes_count = xch::total(l);
    a.changes_shown = l.count;
    a.change_titles = change_titles;
    a.change_values = change_values;
    a.change_keeps = change_keeps;
    if (a.changes_selected >= l.count) a.changes_selected = l.count ? l.count - 1 : 0;
    a.pending = mods_io::unsaved() || ops || io.config_error || xch::total(l); // #470: a pack change too
    // #293 (B7): why a boot is refused, known before any step: the saved mods cannot be built (refusal_build: Continue
    // out of safe mode, Restore Open-XY), or the packs to unpack do not fit on the disk (the Content page's figure).
    const char* refusal = listed && have && in.count && !in.off ? m::save_refusal(p) : 0;
    a.refusal_build = refusal;
    a.refusal_disk = usb_service::disk_refusal(); // the packs to unpack: global, whatever the base
    a.continue_note = io.config_error ? io.config_error : safe_saved() ? 0 : refusal;
    char next[sizeof(label)];
    next[0] = 0;
    if (io.config_error) copy(next, "Saved configuration unavailable", sizeof(next));
    else if (have || unsaved) {
        const uint32_t n = listed ? m::chosen(p, false) + m::chosen(p, true) : rec.count;
        const uint32_t b = index_of(in.base);
        xg::Out o = {next, next + sizeof(next) - 1, true};
        if (in.off) xg::put(o, c && b < c->count ? c->items[b].name : "OP-XY"); // #393: the base, as it boots
        else if (have && rec.safe) {
            xg::put(o, c && b < c->count ? c->items[b].name : "OP-XY");
            xg::put(o, " (safe mode)");
        } else if (n) {
            xg::put(o, "Open-XY - ");
            xg::put_number(o, n);
            xg::put(o, n == 1 ? " mod - " : " mods - ");
            xg::put(o, c && b < c->count ? c->items[b].version : "?");
        } else xg::put(o, c && b < c->count ? c->items[b].name : "OP-XY");
        *o.at = 0; // #293: no "(to apply)" or "(rebuild)": the Changes row counts what the next boot changes
    }
    a.continue_label = next[0] ? label : 0;
    const uint32_t memory = m::memory_row(p, io.step == s_done); // the Settings row
    const bool memory_pending = xch::find(l, xch::k_memory, 0) != 0, // #293: the list's mark
        row_moved = memory != a.memory || memory_pending != a.memory_pending;
    a.memory = memory;
    a.memory_pending = memory_pending;
    bool same_text = true;
    for (uint32_t i = 0; i != sizeof(label) && same_text; ++i) {
        same_text = label[i] == next[i];
        if (!next[i]) break;
    }
    if (!same_text)
        for (uint32_t i = 0; i != sizeof(label); ++i) label[i] = next[i];
    // The safe-mode row while the saved setup has mods: "Boot without mods", or in safe mode the way back.
    char row[sizeof(safe_text)];
    row[0] = 0;
    if (!in.off && have && (rec.count || rec.safe) && rec.slot[0]) { // #293: safe mode, every mod off, restores
        xg::Out o = {row, row + sizeof(row) - 1, true};
        if (rec.safe) {
            xg::put(o, "Restore Open-XY (");
            if (rec.count) xg::put_number(o, rec.count);
            xg::put(o, !rec.count ? "no mods)" : rec.count == 1 ? " mod)" : " mods)");
        } else xg::put(o, "Boot without mods");
        *o.at = 0;
    }
    a.safe_label = row[0] ? safe_text : 0;
    a.safe_restore = have && rec.safe && !in.off;
    the_page.safe = a.safe_restore; // #187: the Mods page's header
    bool same_row = true;
    for (uint32_t i = 0; i != sizeof(safe_text) && same_row; ++i) {
        same_row = safe_text[i] == row[i];
        if (!row[i]) break;
    }
    if (!same_row)
        for (uint32_t i = 0; i != sizeof(safe_text); ++i) safe_text[i] = row[i];
    bool home_moved = false;
#if defined(XYF_SETTING_OPTIONS)
    { // #187: home's values (the base the next boot starts, how many mods are on) and its dots, by the list's rows
        const uint32_t b = index_of(in.base);
        const xyf::catalog::Item* firmware = c && b < c->count ? &c->items[b] : 0;
        const bool known = listed || read;
        const uint32_t on = listed ? m::chosen(p, false) + m::chosen(p, true) : have ? rec.count : 0u;
        uint32_t marks = 0;
        for (uint32_t i = 0; i != l.count; ++i) {
            const uint32_t k = l.rows[i].kind;
            marks |= k == xch::k_base || k == xch::k_base_delete ? 1u << xyf::menu::item_firmware :
                     k == xch::k_delete || k == xch::k_pack      ? 1u << xyf::menu::item_content :
                     k == xch::k_memory ? (1u << xyf::menu::item_mods | 1u << xyf::menu::item_settings) :
                                          1u << xyf::menu::item_mods; // a mod, safe mode, the saved setup
        }
        // the base the last boot applied (the Firmware page's "running"), else the next one
        const char* was = base_applied();
        const uint32_t r = was ? index_of(was) : b;
        const xyf::catalog::Item* running = c && r < c->count ? &c->items[r] : firmware;
        uint32_t doomed = 0, deletable = 0; // the Firmware page's delete marks, and the rows m4 can mark
        for (uint32_t i = 0; c && i != c->count && i != 32; ++i) {
            if (pack_marked(c->items[i].id)) doomed |= 1u << i;
            if (!base_kept(i)) deletable |= 1u << i;
        }
        home_moved = firmware != a.firmware || known != a.mods_known || on != a.mods_on || marks != a.home_marks ||
                     running != a.running || doomed != a.base_marks || deletable != a.base_deletable;
        a.base_marks = doomed;
        a.base_deletable = deletable;
        a.firmware = firmware;
        a.differ = found_differ;
        a.running = running;
        a.base_off = 0; // the add-ons a picked base turns off: with base switching (#188)
        a.mods_known = known;
        a.mods_on = on;
        a.home_marks = marks;
    }
#endif
    return !same_text || !same_row || row_moved || rows_moved || home_moved;
}

void converge_begin(uint32_t why, uint32_t doubt) { // never the page: the list, its toggles and views stay as they are
    if (sv.stage != sv_idle) return;
    sv.why = why;
    sv.doubt = why == why_power_on ? doubt : 0u;
    sv.ops = sv.length = sv.adopted = sv.failed = sv.previous = sv.found = sv.no_stock = sv.upgrade = 0;
    sv.cset = sv.setup = sv.setup_at = sv.ask = 0;
    sv.marked = sv.stay = sv.stopping = sv.noted = sv.ws_done = 0;
    // #455: the plan worked out before its progress screen shows (pack_scan_step), but for the sequences that stay in
    // the menu and are long before any plan: the setup, the start's checks, a resume, saving startup firmware
    sv.shown = why == why_adopt || why == why_tidy || why == why_resume || why == why_persist ? 1u : 0u;
    sv.looked = 1;
    ++sv.serial;
    sv.reason[0] = 0;
    sv.stage = sv_check; // a flip not written yet is written first (converge_follow)
    m::Progress& r = run; // the progress screen from its first frame
    r.job = 0x10000u + sv.serial;
    r.job_phase = r.job_done = r.job_total = r.job_commit = 0;
    r.bar = r.bar_step = r.bar_since = 0;
    r.save = m::save_on;
    r.save_stage = 0;
    r.cancel = 0;
    r.reading = r.mb = r.fixed = 0;
    r.step_now = r.steps = r.counted = r.plan_now = r.plan_steps = 0;
    r.plan_before = r.plan_weight = r.plan_total = 0;
    r.title = why == why_safe     ? "Booting without mods" :
              why == why_restore  ? "Restoring Open-XY" :
              why == why_power_on ? "Checking the saved setup" :
              why == why_adopt    ? "First start" :
              why == why_tidy     ? "Checking OP-XY 1.2.1 content" :
              why == why_once     ? "Booting once" :
              why == why_persist  ? "Saving startup firmware" :
              why == why_resume   ? "Finishing stopped changes" :
                                    "Applying changes";
    r.head = r.title;
    r.job_name[0] = 0;
    r.note[0] = 0;
    io.job_units = units();
    usb_service::save_log_begin(); // the save-time log starts at the key
    if (io.step == s_done && !io.incomplete) the_page.line = m::line_none; // a held list: the last result line goes
}

bool converging() { return sv.stage != sv_idle && sv.stage != sv_failed; }
bool saving_startup() { return sv.why == why_persist && converging(); }

// At sv_boot: the menu stays (converge_note), no boot: the setup, the start's checks, a resumed plan (#291), a STOP
// in a step that went on to the end.
bool stays() {
    return sv.why == why_adopt || sv.why == why_tidy || sv.why == why_resume || sv.why == why_persist || sv.stay;
}

// #204: entry id booted once with its own content: the content packs' steps (#455), the switch (always: a rebuilt entry
// keeps its id), then the boot.
// #284: the stock base's content set first (#183's job, as before a build; at once when it is there): a switch from
// the official content needs it, and an OP-XY that never saved mods has none.
uint32_t converge_once(const char* id, bool content) {
    const uint32_t i = index_of(id);
    if (i == ~0u) return xyf::usbp::s_not_found;
    if (!(xyf_boot::catalog()->items[i].flags & (xyf::catalog::flag_usable | xyf::catalog::flag_content_missing)))
        return xyf::usbp::s_state; // no os.ldr
    converge_begin(why_once);
    usb_service::save_log_drop(); // no record follows: the switch writes its own line in the save-time log
    copy(sv.target, id, sizeof(sv.target));
    // #455: the content packs are global: their steps first (pack_scan_step: saved as a pack change, the default
    // unchanged), then the switch; a user's firmware has none (its files as they are), nor a content set before it,
    // nor a boot by name (!content: library.boot refuses an entry whose content is not installed)
    const bool own = content && !is_user(id);
    sv.ops = own ? uint32_t(xc::op_switch) : 0u;
    sv.next = sv_switch;
    sv.stage = sv_pack_scan;
    const char* base = base_entry();
    if (!base || !own) return s_ok;
    copy(sv.base, base, sizeof(sv.base));
    content_set(); // sv_content_set, or failed with the build's reason (the menu says it; mode 0 reports it)
    return s_ok;
}

uint32_t converge_entry() { return sv.why == why_once ? index_of(sv.target) : ~0u; }

const m::Progress& progress() { return run; }
bool progress_shown() { return converging() && sv.shown; } // #455
bool booting() { return converging() && !stays(); } // #456
const m::Progress& progress_now() {
    if (converging()) m::progress(run, xyf::clock::ms_from_units(units() - io.job_units));
    return run;
}

m::Effect progress_key(uint32_t k, bool pressed) { return m::progress_key(run, k, pressed); }

uint32_t converge_state() {
    if (sv.stage == sv_boot && stays()) return converge_note; // #178: added; the menu stays (#291: a resume, a STOP)
    return sv.stage == sv_idle   ? uint32_t(converge_idle) :
           sv.stage == sv_boot   ? uint32_t(converge_boot) :
           sv.stage == sv_failed ? uint32_t(converge_failed) :
                                   uint32_t(converge_running);
}

const char* converge_reason(bool* passes) { // at sv_boot only why_adopt's line (converge_note): what it did
    if (passes) *passes = sv.stage == sv_boot; // a note (a failure stays), but "No OS found" asks for one
    if (sv.stage != sv_boot) return sv.reason;
    if (sv.stay) return "Stopped after the changes."; // #291
    if (sv.why == why_resume) return "Stopped changes applied.";
    if (sv.why == why_persist) return ""; // #413: nothing to confirm (the host boots it next)
    if (sv.why == why_adopt) { // #407: what boots now, and where OS 1.2.1 is
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        const uint32_t p = index_of(previous_id), s = index_of(adopt_id);
        xg::Out o = {sv.reason, sv.reason + sizeof(sv.reason) - 1, true};
        if (p != ~0u) {
            xg::put(o, c->items[p].name);
            if (c->items[p].version[0]) xg::put(o, " "), xg::put(o, c->items[p].version);
            xg::put(o, " boots by default; ");
            xg::put(o, s != ~0u ? "OP-XY 1.2.1 is on Firmware." : "no OP-XY 1.2.1 in upgrade/.");
        } else if (s != ~0u) xg::put(o, "OP-XY 1.2.1 is in the library and is the default.");
        else {
            xg::put(o, "No OS found: put OP-XY 1.2.1 in upgrade/, then start again.");
            if (passes) *passes = false;
        }
        *o.at = 0;
        return sv.reason;
    }
    return sv.adopted == 2 ? "OP-XY 1.2.1 is in the library and is the default." :
           sv.adopted == 1 ? "OP-XY 1.2.1 is the default." :
           sv.cset == 2    ? "OP-XY 1.2.1's content list is in the library." :
                             "";
}

void converge_done() {
    // A save never changes settings: Menu at power-on stays as the user set it.
    if (sv.stage == sv_boot && sv.why == why_persist && sv.stay) { // STOP after commit: a note, the host stops
        sv.failed = 1;
        copy(sv.reason, "Stopped after saving. Check Firmware before booting.", sizeof(sv.reason));
    }
    sv.ask = sv.stage == sv_boot && sv.why == why_adopt; // #289: the setup ended: its record "done" next
    if (sv.stage == sv_boot || sv.stage == sv_failed) sv.stage = sv_idle;
    usb_service::plan_progress(0, 0, ""); // #290: no plan runs
}

bool setup_ended() {
    const bool ended = sv.ask;
    sv.ask = 0;
    return ended;
}

uint32_t converge_request(uint32_t mode, const char* id, bool content) {
    if (sv.stage != sv_idle || usb_service::page_claim()) return xyf::usbp::s_busy;
    if (usb_service::page_serving() != s_ok) return xyf::usbp::s_link;
    if (mode == 1) {
        converge_begin(why_apply);
        return s_ok;
    }
    if (usb_service::content_unfinished()) return xyf::usbp::s_busy; // the menu's replay first
    if (mode == 3) {
        if (pick.flipped || pick.stage || ppick.stage || ppick.written != ppick.flips) return xyf::usbp::s_busy;
        const uint32_t i = index_of(id);
        if (i == ~0u) return xyf::usbp::s_not_found;
        if (!is_base(i) || xg::same(id, "xyf-dev")) return xyf::usbp::s_state;
        converge_begin(why_persist);
        copy(sv.target, id, sizeof(sv.target));
        return s_ok;
    }
    return converge_once(id, content);
}

void converge_report(ConvergeView& v) {
    usb_service::JobView j;
    usb_service::job_view(j);
    v.state = sv.stage == sv_boot && !stays() ? 3u : converging() ? 1u : sv.failed ? 2u : 0u;
    v.job = j.state ? j.id : 0u;
    v.reason = v.state == 2 ? sv.reason : "";
}

uint32_t config_view(ConfigView& v) { return remote_view(v); }

void base_pick(uint32_t index) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (sv.stage != sv_idle || !c || index >= c->count) return;
    copy(base_next, c->items[index].id, sizeof(base_next)); // shown at once (config_base); saved once quiet
    ++ppick.flips;
    ppick.since = units();
}

void base_pick_id(const char* id) {
    const uint32_t i = index_of(id);
    if (is_base(i)) base_pick(i);
}

uint32_t boots_next(const char* id) {
    const uint32_t i = index_of(id);
    if (i == ~0u) return xyf::usbp::s_not_found;
    if (!is_base(i) || pack_marked(id)) return xyf::usbp::s_state;
    if (sv.stage != sv_idle) return xyf::usbp::s_busy;
    base_pick(i);
    return s_ok;
}

const char* base_mark(uint32_t index) {
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    if (sv.stage != sv_idle || !c || index >= c->count) return 0;
    const char* id = c->items[index].id;
    const bool marked = pack_marked(id);
    if (!marked)
        if (const char* why = base_kept(index)) {
#if defined(XYF_MENU_LOG)
            usb_service::menu_log_event("firmware: stays", id, why);
#endif
            return why;
        }
    const uint32_t code = pack_save(marked ? pack_keep : pack_delete, id);
    if (code) return code == xyf::usbp::s_busy ? "Busy: try again." : "Can't save the change.";
#if defined(XYF_MENU_LOG)
    usb_service::menu_log_event(marked ? "firmware: keep" : "firmware: delete", id);
#endif
    return 0;
}

uint32_t pack_save(uint32_t what, const char* name, bool found) {
    uint32_t n = 0;
    while (name[n] && n != 64) ++n;
    bool valid = n && n < 64 && name[n - 1] != '.' && name[n - 1] != ' ';
    for (uint32_t i = 0; valid && i != n; ++i) {
        const char c = name[i];
        valid = c >= 0x20 && c <= 0x7e && c != '/' && c != '\\' && c != ':' && c != ',' && c != '"';
    }
    if (!valid || what < pack_on || what > pack_keep) return xyf::usbp::s_bad_request;
    if (sv.stage != sv_idle) return xyf::usbp::s_busy;
    if (rec.state != xg::present && rec.state != xg::none) {
        if (rec.state == xg::failed) rec.state = xg::unread; // pump reads it again
        return xyf::usbp::s_busy;
    }
#if defined(XYF_TFW_CHECK)
    uint32_t had = 0;
    if (!pack_on_list(had)) { // the first save: the enabled packs stay on
        if (usb_service::page_claim()) return xyf::usbp::s_busy;
        const uint32_t code = usb_service::pack_scan_now(pk_actual);
        if (code) return code;
        for (uint32_t k = 0; k != pk_actual.count; ++k)
            if (pk_actual.packs[k].kind == xpk::k_enabled && !pack_edit(pe_on, pk_actual.packs[k].id))
                return xyf::usbp::s_too_large;
    }
#endif
    if (!pack_edit(what == pack_on   ? pe_on :
                   what == pack_off  ? (found ? pe_off_found : pe_off) :
                   what == pack_keep ? pe_unmark_only :
                                       pe_mark,
                   name))
        return xyf::usbp::s_too_large;
    ++ppick.flips;
    ppick.since = units();
    ch_due = 1;
    return s_ok;
}

const char* undo_change(uint32_t row, bool& done) {
    const xch::List& l = changes_list;
    done = false;
    if (row >= l.count || sv.stage != sv_idle) return 0;
    const xch::Row r = l.rows[row];
    m::Page& p = the_page;
    ch_due = 1;
    switch (r.kind) {
    case xch::k_mod: {
        if (io.step != s_done || r.ref >= p.count) return "Still reading the mod packages.";
        m::Package& k = p.packages[r.ref];
        k.flags = uint8_t(r.on ? (k.flags & ~m::flag_on) : (k.flags | m::flag_on));
        flipped();
        break;
    }
    case xch::k_memory:
        if (const char* why = memory_flip()) return why;
        break;
    case xch::k_safe:
        if (io.step != s_done) return "Still reading the mod packages.";
        pick.safe = r.on ? 1u : 2u;
        flipped();
        break;
    case xch::k_pack:
    case xch::k_delete: {
        const char* const* names = 0;
        const xpk::Actual* a = usb_service::content_packs(names);
        if (!a || r.ref >= a->count) return "Content packs: not read yet.";
        const xpk::Pack& k = a->packs[r.ref];
        uint32_t code = s_ok;
        if (r.kind == xch::k_delete) { // unmarked (by either name): its on or off as saved before (#413)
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
    case xch::k_base: { // #413: the base the last boot started, picked again (saved once quiet, as a pick)
        const char* was = base_applied();
        const uint32_t i = was ? index_of(was) : ~0u;
        if (i == ~0u) return "Can't find the firmware it was.";
        base_pick(i);
        break;
    }
    default: return "Nothing to undo: the next boot applies it.";
    }
    done = true;
    return undo_say(r);
}

bool pack_changing(uint32_t index) {
    return xch::find(changes_list, xch::k_pack, index) || xch::find(changes_list, xch::k_delete, index);
}

bool pack_marked(const char* name) {
    uint32_t n = 0;
    const char* marks = pack_value("deleted", n);
    return n && xpk::listed(marks, n, name);
}

void pack_unmark(const char* name) {
    if (sv.stage != sv_idle || (rec.state != xg::present && rec.state != xg::none) || !pack_marked(name)) return;
    if (!pack_edit(pe_unmark_only, name)) return;
    ++ppick.flips;
    ppick.since = units();
    ch_due = 1;
}

void pack_found_as(const char* tfw, const char* id) {
    uint32_t n = 0;
    if (sv.stage != sv_idle || (rec.state != xg::present && rec.state != xg::none)) return;
    const char* on = pack_on_list(n);
    if (!on || !xpk::listed(on, n, tfw) || !pack_edit(pe_rename, id, tfw)) return;
    ++ppick.flips;
    ppick.since = units();
    ch_due = 1;
}

void pack_marks_tidy(const xpk::Actual& a) {
    if (a.overflow || !xyf_boot::catalog()) return; // (a firmware's mark: its library read first)
    uint32_t n = 0;
    const char* marks = pack_value("deleted", n);
    char* const list = pack_marks; // (pack_unmark rewrites pack_view)
    for (uint32_t i = 0; i != n; ++i) list[i] = marks[i];
    list[n] = 0;
    for (uint32_t at = 0; at < n;) {
        uint32_t e = at;
        while (e < n && list[e] != ',') ++e;
        list[e] = 0;
        bool there = index_of(list + at) != ~0u; // a firmware's mark (the Firmware page's)
        for (uint32_t k = 0; k != a.count && !there; ++k)
            there =
                xg::same(a.packs[k].id, list + at) || (a.packs[k].source[0] && xg::same(a.packs[k].source, list + at));
        if (!there) pack_unmark(list + at);
        at = e + 1;
    }
}

bool pack_found_off(const char* id) {
    uint32_t n = 0;
    const char* off = pack_value("off", n);
    return n && xpk::listed(off, n, id);
}

bool pack_wanted(const char* id, const char* source, bool enabled) {
    uint32_t n = 0;
    const char* on = pack_on_list(n);
    if (!on) return enabled;
    return xpk::listed(on, n, id) || (source[0] && xpk::listed(on, n, source));
}

uint32_t config_set(uint32_t flags, const char* mods, uint32_t crc, const char*& reason) {
    return remote_set(flags, mods, crc, reason);
}
uint32_t config_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, uint32_t crc,
                          const char*& reason) {
    return remote_set_packs(flags, base, mods, packs, crc, reason);
}
}}
#endif
