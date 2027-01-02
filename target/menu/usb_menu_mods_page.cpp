// XY Forever USB service (usb_menu.hpp): The menu's hooks (the Mods page).
#include "menu/usb_menu_mods_page.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_recovery.hpp"
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_content.hpp"
#include "menu/usb_menu_pack_import.hpp"
#include "menu/usb_menu_pack_members.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_uninstall.hpp"
namespace xy_forever { namespace usb_menu {
uint32_t page_serving() { return a_serving() ? uint32_t(P::s_ok) : uint32_t(P::s_link); }
volatile uint32_t& page_mount() { return mounted; }
// page_busy only asks; the idle blob collector is not "busy" (it yields to whoever needs storage). page_claim
// is the ask of work about to use storage: it stops the collector first, then asks.
bool page_busy() { return recovery_pending || job_running_not_gc() || closing XYF_OR_MTP_BUSY; }
bool page_claim() {
    stop_idle_gc();
    return page_busy();
}
bool page_held() { return content_holds(); }
bool page_finishing() {
    const bool other = recovery_pending || pack_import_active || package_active || reporting || pack_holding ||
                       (false XYF_OR_MTP_BUSY);
    return page_busy() && !other && (job_state != job_busy || job_kind == 2);
}
mods_io::Buffers& init_mods_buffers() {
    // SDRAM survives a warm restart. Clear once per boot, even when the first use comes from USB.
    return *new (&slot().mods) mods_io::Buffers{};
}
void* mods_metadata_work() {
    stop_idle_gc(); // its scratch is the collector's index
    return XYF_PTR(void*, job_work_end - mods_metadata_bytes);
}
void save_log_begin() {
    xl::begin(save_times, xl::k_save, now(), xl::p_list);
    save_active = 1;
}
void save_log_lap(uint32_t part) {
    if (save_active) save_lap(part);
}
void save_log_drop() {
    if (save_active) {
        save_times.kind = xl::k_none;
        save_active = 0;
    }
}
void job_view(JobView& v) {                                             // as job_status
    if (job_kind == uninstall_kind) return uninstall_view(v);
    if (job_kind == 2) {                                                 // the config job
        const ConfigSlot& g = gslot();
        v.state = job_state;
        v.id = g.id;
        v.phase = g.step != cg_ended ? 0u : g.error ? U32(xc::phase_failed) : U32(xc::phase_done);
        v.done = g.step;
        v.total = cg_ended;
        v.error = g.step == cg_ended ? g.error : 0u;
        v.status = g.code;
        return;
    }
    if (job_kind == 3) return adopt_view(v);                             // the stock entry's adoption
    if (job_kind == 4) return workspace_view(v);                         // workspace swapper
    if (job_kind) {                                                      // a content switch (its own id)
        const ContentSlot& c = cslot();
        v.state = job_state;
        v.id = c.id;
        v.phase = content_phase(c);
        v.done = c.job.done;
        v.total = c.job.total;
        v.error = c.stage == cs_ended ? c.job.error : 0u;
        v.status = c.job.code;
        return;
    }
    v.state = job_none;
    v.id = v.phase = v.done = v.total = v.error = v.status = 0;
}
bool content_offer() { return recovery_offer == 1; }
const char* content_undo() {                                             // the menu's PLAY on the first row
    if (recovery_offer != 1) return 0;
    if (!menu_usb) return "Can't undo: USB is off.";
    // the previous entry back, as the default (a boot once's journal: no default)
    const U32 code = content_begin(recovery_record.previous, true, recovery_record.write_default != 0);
    return code == P::s_ok   ? "Installing content..." :
           code == P::s_busy ? "Busy: another change is running." :
           code == P::s_link ? "Storage doesn't answer." :
                               "Can't undo the change.";
}
uint32_t content_switch(const char* id) { return content_begin(id, true, false); }
uint32_t check_recovery() { return recovery_begin(); }
uint32_t factory_adopt() {
    if (content_unfinished()) return P::s_busy;
    const uint32_t code = content_begin("opxy-121", true, false);
    if (!code) cslot().job.stage = xc::st_adopt_factory;
    return code;
}
bool content_unfinished() { return journal_present || recovery_pending || recovery_offer; }
uint32_t content_switch_once(const char* id) {
    const U32 code = content_begin(id, true, false);
    if (code == P::s_ok) cslot().once = 1;
    return code;
}
uint32_t adopt_start(const char* id, uint32_t mode) { return adopt_begin(id, mode); }
// STOP while the base's content set is read (adopt_content, nothing written yet): it ends now (error 19, as a
// cancelled build's; the next start reads it again: one pass hashes the whole content, so it has nothing to resume).
// Past the reading (its writes, a few requests) it goes on to its end: s_state.
uint32_t adopt_stop() {
    AdoptSlot& a = aslot();
    if (job_state != job_busy || job_kind != 3 || (a.copy != adopt_content && a.copy != adopt_found))
        return P::s_not_found;
    if (a.step < cs_entry || a.step >= cs_window) return P::s_state;
    adopt_fail(a, U32(xyf::content::e_cancelled), P::s_cancelled);
    return P::s_ok;
}
uint32_t content_set_check(const char* id, const char*& why) {
    why = 0;
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    bool found = false;
    if (!official_121(id, found)) {
        why = "The base is not OP-XY 1.2.1, and has no content set.";
        return found ? P::s_refused : P::s_not_found;
    }
    char path[file_engine::max_path];
    join_name(path, firmware_root, id);
    join(path, path, "/content.sha256");
    const char* const probes[2] = {path, xc::record_old};
    for (U32 k = 0; k != 2; ++k) {
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(probes[k], record);
        if (r.outcome) {
            if (r.outcome == file_client::link) mounted = file_client::mounted_stale;
            return file_client::status(r.outcome);
        }
        if (k == 0 && r.value == 0) return P::s_ok;                        // the base has its content set
        if (k == 1 && r.value == 0) why = "Another firmware's content is installed, and the base has no content set.";
    }
    ContentSetWork& w = cwork();                                         // no job: its work area is free
    uint32_t got = 0;
    code = file_client::read_file(xyf::content::record_path, 0, true, w.page, xyf::content::head_bytes, got, mounted);
    if (code == P::s_ok) {
        xyf::content::State st;
        xyf::content::parse(w.page, got, st);
        if (st.kind != xyf::content::official)
            why = "Another firmware's content is installed, and the base has no content set.";
    } else if (code != P::s_not_found) return code;
    return why ? P::s_refused : P::s_ok; // the content as it is (the build reads it all)
}
bool official_copy_due() {
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading() || !a_serving()) return false;
    if (file_client::mount_ready(mounted) != P::s_ok) return false;
    const char* const probes[2] = {xyf::content::saved_catalog, xc::record_old};
    for (U32 k = 0; k != 2; ++k) {
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat(probes[k], record);
        if (r.outcome || r.value == 0 || r.error != file_client::enoent) return false;
    }
    uint32_t got = 0;
    const U32 code = file_client::read_file(xyf::content::record_path, 0, true, cwork().page, xyf::content::head_bytes,
                                            got, mounted);
    xyf::content::State st;
    st.kind = xyf::content::official;
    if (code == P::s_ok) xyf::content::parse(cwork().page, got, st);
    else if (code != P::s_not_found) return false;
    return st.kind == xyf::content::official;
}
uint32_t config_store(const char* text, uint32_t length, const char* default_id) {
    return config_begin(text, length, default_id);
}
uint32_t mark_store(const char* text, uint32_t length) {
    return config_begin(text, length, "", xyf::converge::mark_path);
}
bool os_version_due(const char* text) {
    char line[xyf::converge::os_version_max];
    uint8_t there[sizeof(line)];
    uint32_t got = 0;
    const U32 n = xyf::converge::os_version_line(text, line);
    const U32 code =
        file_client::read_file(xyf::converge::os_version_path, 0, false, there, sizeof(there), got, mounted);
    return code != P::s_link && code != P::s_busy &&
           !(code == P::s_ok && xyf::converge::mark_same(line, n, there, got));
}
uint32_t os_version_store(const char* text) {
    char line[xyf::converge::os_version_max];
    const U32 n = xyf::converge::os_version_line(text, line);
    return config_begin(line, n, "", xyf::converge::os_version_path);
}
bool plan_running() {
    namespace cv = xyf::converge;
    uint8_t text[sizeof(cv::plan_running_text)];
    uint32_t got = 0;
    U32 code = file_client::read_file(cv::mark_path, 0, false, text, sizeof(text), got, mounted);
    if (code == P::s_not_found) code = file_client::read_file(cv::mark_old, 0, false, text, sizeof(text), got, mounted);
    return code == P::s_ok && cv::plan_running(text, got);
}
void plan_progress(uint32_t step, uint32_t steps, const char* label) {
    plan_step_now = step;
    plan_steps_now = steps;
    U32 i = 0;
    for (; label && label[i] && i + 1 < sizeof(plan_label_now); ++i) plan_label_now[i] = label[i];
    for (; i != sizeof(plan_label_now); ++i) plan_label_now[i] = 0;
}
uint32_t pack_scan(xyf::packs::Actual& a) { return ::pack_scan(a); }
bool library_settling() { // the window closed first: that lists the library again
    if (writes_due) settle_begin();
    if (closing) return true;
    if (!file_client::library_touched || !a_serving()) return false; // else a close that could not list it
    file_client::library_touched = 0;
    return xyf_boot::refresh_catalog();
}
uint32_t pack_scan_now(xyf::packs::Actual& a) {
    U32 code = P::s_busy;
    for (U32 guard = 0; code == P::s_busy && guard != 4096; ++guard) code = ::pack_scan(a);
    return code;
}
uint32_t pack_job_start(uint32_t op, const xyf::packs::Pack& p, uint32_t link) { return ::pack_job_start(op, p, link); }
uint32_t firmware_set_aside(const char* name) { return usb_service::firmware_set_aside(name); }
uint32_t pack_bytes(const xyf::packs::Pack& p) {
    char path[file_engine::max_path];
    uint8_t record[file_client::record_bytes];
    if (p.kind != xyf::packs::k_archive || !join_name(path, inbox_packs, p.id)) return 0;
    if (file_client::mount_ready(mounted) != P::s_ok) return 0; // (stat is a raw request)
    const file_client::Reply st = file_client::stat(path, record);
    return st.outcome || st.value ? 0u : P::get32(record + 0x1c);
}
uint32_t pack_files(const xyf::packs::Pack& p) {
    if (p.kind != xyf::packs::k_retained && p.kind != xyf::packs::k_enabled) return 0;
    return file_client::mount_ready(mounted) == P::s_ok ? ContentIo().pack_files(p.id) : 0u;
}
bool pack_records_left(const char* id) {
    PackRecord r;
    return file_client::mount_ready(mounted) == P::s_ok && !pack_record_read(id, r);
}
void input_seen() { input_ms = now() | 1u; }
bool cleanup_defers() {
    U32 kib;
    return !journal_kept() && !import_paused() && !system_free(kib) && kib >= cleanup_reserve_kib;
}
bool cleanup_pending() { return cleanup_can(); }
bool cleanup_asked(bool take) { // not between two files of an MTP copy: the idle menu works meanwhile
    const bool copying = mtp_files_ms && now() - mtp_files_ms < 5000u;
    const bool asked = cleanup_due && (cleanup_ask == 2 || (cleanup_ask && !copying));
    if (take) cleanup_ask = 0;
    return asked;
}
bool import_paused() {
    ContentIo io;
    io.link = 0;
    char name[file_client::max_name + 1];
    uint32_t kind = 0;
    for (U32 i = 0; io.list_one(scratch_folder, i, name, kind) > 0; ++i)
        if (kind == 1 && resumable(name, true)) return true;
    return false;
}
bool pack_title(const xyf::packs::Pack& p, char* out, uint32_t room) {
    namespace xpk = xyf::packs;
    out[0] = 0;
    if (p.kind == xpk::k_archive) { return inbox_name(p.id, out, room); }
    if (p.kind != xpk::k_retained && p.kind != xpk::k_enabled && p.kind != xpk::k_foreign) return false;
    char path[file_engine::max_path], json[512];
    uint32_t got = 0;
    return join_name(path, p.kind == xpk::k_retained ? kept_packs : live_packs, p.id) &&
           join_name(path, path, "manifest.json") &&
           file_client::read_file(path, 0, false, reinterpret_cast<uint8_t*>(json), sizeof(json), got, mounted) ==
               P::s_ok &&
           xpk::manifest_text(json, got, "name", out, room) && out[0];
}
void pack_job_view(PackJobView& v) {
    const PackJob& j = pack_job;
    v.state = j.stage == pj_idle ? 0u : j.stage == pj_ended ? 2u : 1u;
    v.id = j.id;
    v.error = j.error;
    v.status = j.code;
    // an import's files (then, linked and its .tfw removed, all of them); a pack turned on or off its files
    // (one rename), a deleted one's as removed, a .tfw deleted one file, freeing space the blobs found and removed
    if (j.op == xyf::packs::op_import) {
        v.total = pack_import_total;
        v.done = j.stage == pj_import ? pack_import_count() : v.total;
    } else if (j.op == xyf::packs::op_collect) {
        const xyf::blob::Collect& g = slot().garbage;
        v.done = g.removed + j.removed;
        v.total = (j.stage == pj_collect && g.stage == 8 ? g.removed - g.cursor + g.found : g.removed) + j.removed;
    } else {
        v.total = j.files;
        v.done = j.stage == pj_ended ? j.files : j.removed < j.files ? j.removed : j.files;
    }
    v.members = j.op == xyf::packs::op_import ? pack_import_members : 0u;
    v.folder = j.folder;
}
uint32_t pack_job_stop() {
    PackJob& j = pack_job;
    if (j.stage == pj_import) { // a pause: what is extracted stays for the resume (usb_menu_pack_import.cpp)
        if (pack_import_active) {
            import_job().pause = true;
            import_job().cancelled = true;
        }
        return P::s_ok;
    }
    if (j.stage == pj_take) { // between two requests; the next plan takes it over again (the pack as found)
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.stage == pj_count) { // a firmware not moved yet: it stays whole
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.stage == pj_tree) { // the folders are in tmp/ already: the startup sweep goes on with them
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.sweep && (j.stage == pj_collect || j.stage == pj_sweep)) cleanup_due = cleanup_ask = 0; // the next start's
    if (j.stage == pj_sweep) {
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    if (j.stage == pj_collect) { // collected again whenever it is due
        GarbageIo io;
        io.link = 0;
        xyf::blob::Collect& g = slot().garbage;
        xyf::blob::collect_close(g, io);
        settle_begin();
        pack_job_end(pack_error, P::s_cancelled);
        return P::s_ok;
    }
    return pack_job_running() ? P::s_state : P::s_not_found; // one request each: it ends at its next pass
}
const char* content_line(uint32_t& kind) {
    ContentSlot& c = cslot();
    kind = line_stays;
    if (mods_io::converge_state() == mods_io::converge_failed) recovery_line = 0; // why it stopped says more
    static U32 offer_shown XYF_DATA = 0;
    if (!recovery_offer) offer_shown = 0;
    if (recovery_offer && offer_shown != recovery_offer && !job_running() && !closing) {
        const char* message = recovery_offer == 3 ? "An unfinished change needs a newer XY Forever." :
                              recovery_offer == 2 ? "An unfinished content change can't be read." :
                                                    "Files are missing: m2 goes back to ";
        char name[64];
        content_text(c, message,
                     recovery_offer == 1 ?
                         entry_label(name, sizeof(name), recovery_record.previous, "the earlier firmware") :
                         "");
        offer_shown = recovery_offer;
        return c.line;
    }
    if (job_kind != 1 || c.line_seq == content_line_shown) {
        // after the sequence's own line (the setup's, the first menu's checks'), over the menu
        if (!recovery_line || mods_io::converging() || job_running() || closing) return 0;
        const char* line = recovery_line;
        recovery_line = 0;
        return line;
    }
    content_line_shown = c.line_seq;
    kind = c.stage != cs_ended ? line_progress : line_stays; // a success's blank line, or a failure's
    return c.line;
}
}}
