// XY Forever USB service (usb_menu.hpp): the menu's log (its RAM and lines, its file, diag.menu_log, its job lines).
#include "menu/usb_menu_menu_log.hpp"
#include "platform/packet_engine.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_workspace.hpp"
namespace usb_service {

namespace mlg = xyf::menu_log;
static_assert(sizeof(mlg::Log) <= menu_log_bytes, "the menu log fits its slot");
static mlg::Log& mlog() { return *XYF_PTR(mlg::Log*, menu_log_area); }
static volatile U32 menu_log_on XYF_DATA = 0; // begin() ran this boot
static U32 menu_log_ms XYF_DATA = 0; // the last line's time
static U32 menu_log_started XYF_DATA = 0; // the file read and the boot's first lines written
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
}
namespace xy_forever { namespace usb_menu {
// ---- the menu log's file, diag.menu_log and the jobs' lines -----------------------------------------------
// The file (menu_log.hpp) is read once A serves and written whole only at safe points, each request bounded
// (file_client, as FILE_WRITE): once read, at once (the boot's decision kept early; storage.space's startup readiness
// waits for it, so a host's first storage steps never meet it); then with the menu quiet (storage ready, no job, transfer, write window or close, no line for
// quiet_ms and no command for 300 ms; gap_ms since the last write, retry_ms after a failure), in a window of its own
// closed at once; and before a boot into a firmware (menu_log_leave), before that path's own close. A restart into
// the menu writes nothing: the next boot carries the RAM log on (menu_log.hpp carry).
// During a job only while a boot plan runs (its lines are the ones a cut must keep): at each step's first pass
// with a window open, then every plan_ms (in steps over passes, see menu_log_steps), riding the
// write window the plan's job already holds (writes_due; nothing left out between its passes): no window of its own,
// no close, no command item but the write entry (a_serving's would end the job's window). Never while a job writes a
// stored file (file_client::blob_open: A refuses the log's requests; a later pass has it closed), nor during a pack
// import: A keeps its managed-blob state between the import's requests, and the import answers every other request busy;
// its step's line is kept by the next step's write. Other jobs add no flash
// writes; their lines become durable after them. A write's .part and rename follow the config job's cut rules: a cut
// leaves the old file, or only the .part, which load() takes.
const U32 menu_log_quiet_ms = 2000, menu_log_command_ms = 300, menu_log_gap_ms = 10000, menu_log_retry_ms = 60000,
          menu_log_plan_ms = 2000;
U32 menu_log_flush_ms XYF_DATA = 0;
U32 menu_log_first_ms XYF_DATA = 0; // the start write could go since then (it waits for the packs)
bool menu_log_packs XYF_DATA = false; // the packs were read in the pass before
U32 menu_log_failed XYF_DATA = 0;
U32 menu_log_try_ms XYF_DATA = 0;
U32 menu_log_plan_step XYF_DATA = 0; // the plan step the file last had
U32 menu_log_job_id XYF_DATA = 0, menu_log_job_state XYF_DATA = 0, menu_log_job_phase XYF_DATA = 0;

void menu_log_number(const char* a, U32 v, const char* b = "") {
    char text[12];
    decimal_text(text, v);
    menu_log_add(false, a, text, b, "");
}
void menu_log_begin() {
    mlg::Log& l = mlog();
    mlg::carry(l); // a restart into the menu: the last boot's lines (no write on the restart's path)
    menu_log_on = 1;
    menu_log_add(false, "start: XY Forever", version_label(), "", "");
    if (!xyf::packet_engine::start(XYF_PTR(uint8_t*, readback_buffer))) // nothing is staged yet
        menu_log_add(false, "crypto: the packet engine failed its check: code only", "", "", "");
    if (l.loaded) menu_log_number("log: this is boot", l.boot, "(the last boot's lines carried over the restart)");
}
void menu_log_event(const char* a, const char* b, const char* c, const char* d) { menu_log_add(false, a, b, c, d); }
void menu_log_event(const char* a, const char* b, const char* c) { menu_log_event(a, b, c, ""); }
void menu_log_event(const char* a, const char* b) { menu_log_event(a, b, "", ""); }
void menu_log_shown(const char* a, const char* b, const char* c, const char* d) { menu_log_add(true, a, b, c, d); }
// A long wait's line (key_ui_where.ipp), into RAM only. None for the log's own requests: a slow write of the file would
// add a line, which asks for the next write, and so on without an end.
U32 menu_log_own XYF_DATA = 0; // the log's file is being read or written
void menu_log_waited(uint32_t code, uint32_t ms) {
    if (menu_log_own) return;
    char text[32] = "wait: ";
    U32 n = xyf::where::label(text, 6, 4, code);
    for (const char* s = " took "; *s; ++s) text[n++] = *s;
    n += decimal_text(text + n, ms);
    for (const char* s = " ms"; *s; ++s) text[n++] = *s;
    text[n] = 0;
    menu_log_add(false, text, "", "", "");
}
// The file read whole (else its .part); unreadable or absent: a new file. A link or busy answer: again later.
void menu_log_load() {
    mlg::Log& l = mlog();
    uint32_t bytes = 0;
    U32 code = file_client::mount_ready(mounted);
    if (code == P::s_ok)
        code = file_client::read_file(mlg::path, 0, false, reinterpret_cast<uint8_t*>(l.out), mlg::file_max, bytes,
                                      mounted);
    if (code == P::s_not_found)
        code = file_client::read_file(mlg::part_path, 0, false, reinterpret_cast<uint8_t*>(l.out), mlg::file_max, bytes,
                                      mounted);
    if (code == P::s_link || code == P::s_busy) return;
    menu_log_number("log: this is boot", mlg::load(l, l.out, code == P::s_ok ? bytes : 0u));
}
// The write's steps (file_client::write_file's, a request or so each): its folder, the .part opened "wb" and written a
// piece at a time, closed, read back whole against its CRC-32; the old file removed, the .part renamed onto it.
// a plan's write takes them in steps (menu_log_steps, at most menu_log_step_ms a pass), so the menu loop runs and
// the progress screen draws meanwhile; it rides the plan job's window, whose holder keeps every other a_serving away.
// The jobs wait for its end (menu_log_saving, home_pump): A refuses a link to a blob while B holds any file open. A
// keepalive still out (a slow request) is no reason to stop: the next request waits for its answer.
// Wherever a write ended, its .part may be the only copy (menu.txt already removed): the next one publishes it first.
// A write whose handles went (an op 8 or 9 since its last step: file_client::mount_epoch; the plan's job ended, which
// closes its window) is dropped: the next write starts again. The menu's own writes (quiet, before a boot) run whole:
// their window is their own, and the menu's other storage readers (a_serving's command item) would end it between
// passes. opened: this write entered A's window (its end closes it).
enum MenuLogStep : U32 { mw_idle, mw_open, mw_write, mw_close, mw_check, mw_unlink, mw_rename };
struct MenuLogWrite {
    U32 step, to, n, at, crc, epoch;
    int fd;
    bool opened;
};
MenuLogWrite menu_log_writing XYF_DATA = {mw_idle, 0, 0, 0, 0, 0, -1, false};
const U32 menu_log_step_ms = 28; // no job's slice in the same pass
bool menu_log_saving() { return menu_log_writing.step != mw_idle; }
U32 menu_log_written(U32 code) { // a write's end: its status
    mlg::Log& l = mlog();
    MenuLogWrite& w = menu_log_writing;
    w.step = mw_idle;
    w.fd = -1;
    menu_log_flush_ms = now();
    if (code != P::s_ok) {
        ++l.failures;
        if (!menu_log_failed) menu_log_number("log: menu.txt not written, status", code);
        menu_log_failed = 1;
        return code;
    }
    l.durable = w.to;
    ++l.flushes;
    menu_log_failed = 0;
    return code;
}
// The write started (s_ok: its steps follow), or why not (nothing to write: s_ok with no steps). riding: in a window a
// job holds (A serves it: no a_serving, whose command item would end that window).
U32 menu_log_start(bool riding) {
    mlg::Log& l = mlog();
    MenuLogWrite& w = menu_log_writing;
    if (!l.loaded || l.durable == mlg::end(l)) return P::s_ok;
    if (!riding && !a_serving()) return P::s_link;
    w.opened = !writes_due;
    w.to = l.durable;
    const U32 code = enter_writes();
    if (code != P::s_ok) {
        w.opened = false;
        return menu_log_written(code);
    }
    w.to = mlg::end(l);
    w.n = mlg::assemble(l);
    w.crc = xyf::crc::update(0, reinterpret_cast<const uint8_t*>(l.out), w.n);
    w.at = 0;
    w.fd = -1;
    w.step = mw_open;
    w.epoch = file_client::mount_epoch();
    return P::s_ok;
}
// Drops a write in progress (its .part stays: the next write, or load(), takes it when menu.txt is missing).
void menu_log_drop() {
    MenuLogWrite& w = menu_log_writing;
    if (w.step == mw_idle) return;
    if (w.fd >= 0 && w.epoch == file_client::mount_epoch() && mounted == 1) file_client::close(w.fd);
    w.step = mw_idle;
    w.fd = -1;
}
// The write's steps for a slice (all of them: whole): s_busy while steps are left, s_cancelled when it was dropped, else
// its status. The steps are file_client::write_file's: open "wb" (folders made when missing), piece_max writes, close,
// the whole file read back against its CRC-32; then the old file unlinked (A never renames onto a file), the rename.
U32 menu_log_steps(bool whole = false) {
    namespace fc = file_client;
    MenuLogWrite& w = menu_log_writing;
    const uint8_t* data = reinterpret_cast<const uint8_t*>(mlog().out);
    const U32 start = now();
    U32 code = P::s_busy;
    while (code == P::s_busy) {
        if (w.epoch != fc::mount_epoch() || mounted == fc::mounted_stale) { // A's handles and window went: dropped
            w.step = mw_idle;
            w.fd = -1;
            return P::s_cancelled;
        }
        uint32_t error = 0, n = 0, back = 0;
        switch (w.step) {
        case mw_open:
            fc::change(0x26u, mlg::folder, error, mounted); // mkdir (it may exist)
            code = fc::rename(mlg::part_path, mlg::path, error, mounted); // s_state: menu.txt is there
            if (code != P::s_ok && code != P::s_state && code != P::s_not_found) break;
            code = fc::open_write(mlg::part_path, w.fd, mounted); // op 0x29 "wb"
            w.step = mw_write;
            break;
        case mw_write: {
            const U32 k = w.n - w.at < fc::piece_max ? w.n - w.at : fc::piece_max;
            code = fc::write_more(w.fd, data + w.at, k, n, mounted); // op 0x2b
            if ((w.at += n) == w.n) w.step = mw_close;
            break;
        }
        case mw_close:
#if defined(XYF_SIM)
            if (!whole && menu_link::usb_link_up() && ::xyf_sim::log_kept_open()) return code;
#endif
            code = fc::close_write(w.fd, mounted);
            w.fd = -1;
            w.step = mw_check;
            break;
        case mw_check: // read back to EOF (the open window)
            code = fc::read_crc(mlg::part_path, w.n, n, back, mounted);
            if (code == P::s_ok && (n != w.n || back != w.crc)) code = P::s_crc;
            w.step = mw_unlink;
            break;
        case mw_unlink:
            fc::change(0x25u, mlg::path, error, mounted); // (missing: fine)
            w.step = mw_rename;
            break;
        default:
            code = fc::rename(mlg::part_path, mlg::path, error, mounted);
            writes_due = 1;
            writes_ms = now();
            if (code == P::s_ok) return menu_log_written(code);
        }
        if (code == P::s_ok) code = P::s_busy;
        if (code == P::s_busy) w.epoch = fc::mount_epoch(); // (open_write may mount)
        if (code == P::s_busy && !whole && now() - start >= menu_log_step_ms) return code;
    }
    if (w.fd >= 0 && mounted == 1) fc::close(w.fd);
    return menu_log_written(code);
}
// The whole file written now (a boot or a restart next). Status; opened as menu_log_start's.
U32 menu_log_flush(bool& opened) {
    menu_log_drop();
    const U32 code = menu_log_start(false);
    opened = menu_log_writing.opened;
    if (code != P::s_ok || menu_log_writing.step == mw_idle) return code;
    return menu_log_steps(true);
}
// A job's start, phase changes (milestones) and result, from job_view: every job, started from USB or the menu.
void menu_log_jobs() {
    if (job_state == job_none) return;
    static const char* const kinds[5] = {"job", "content switch", "record write", "content adoption/cleanup",
                                         "workspace swap"};
    const char* kind = kinds[job_kind < 5 ? job_kind : 0];
    if (job_kind == 1 && cslot().verify_stock) kind = "stock recovery";
    if (job_kind == 4 && wslot().mods) kind = "mods swap";
    JobView v;
    job_view(v);
    char id[12];
    decimal_text(id, v.id);
    if (v.id != menu_log_job_id) {
        const char* what = job_kind == 1 ? cslot().job.target :
                           job_kind == 2 ? gslot().path :
                           job_kind == 4 ? wslot().target :
                                           "";
        menu_log_add(false, "job", id, kind, what);
        menu_log_job_id = v.id;
        menu_log_job_state = job_busy;
        menu_log_job_phase = ~0u;
    }
    if (v.state == job_busy && v.phase != menu_log_job_phase) {
        menu_log_job_phase = v.phase;
        char text[40];
        U32 n = 0;
        for (const char* name = "phase "; *name; ++name) text[n++] = *name;
        n += decimal_text(text + n, v.phase);
        text[n] = 0;
        menu_log_add(false, "job", id, "at", text);
    }
    if (v.state != job_busy && menu_log_job_state == job_busy) {
        menu_log_job_state = v.state;
        const bool failed = v.error || v.phase == U32(xc::phase_failed);
        char text[40];
        U32 n = 0;
        for (const char* s = failed ? "FAILED: error " : "done"; *s; ++s) text[n++] = *s;
        if (failed) {
            n += decimal_text(text + n, v.error);
            for (const char* s = ", status "; *s; ++s) text[n++] = *s;
            n += decimal_text(text + n, v.status);
        }
        text[n] = 0;
        menu_log_add(false, "job", id, text, failed && job_kind == 1 ? cslot().job.detail : "");
    }
}
// Every home_pump pass (outside a boot probe): the jobs' lines, then a load or write once quiet.
// Whether the menu is quiet for its own write (as a host's file.write_staged would be accepted: storage_held: no job,
// recovery scan, probe or window close), with nothing held across passes.
bool menu_log_quiet() {
    return xyf_boot::storage_view() == xyf::menu::storage_ready && menu_link::usb_idle() && !closing &&
           !job_running() XYF_AND_NOT_MTP_BUSY && !uploading() && !file_client::left_out() &&
           !storage_held(P::t_file_write);
}
static void menu_log_files() {
    const U32 t = now();
    if (!plan_steps_now) menu_log_plan_step = 0;
    MenuLogWrite& w = menu_log_writing;
    if (w.step != mw_idle) { // a plan's write, its next steps
        if (menu_log_steps() == P::s_ok) menu_log_plan_step = plan_step_now;
        return;
    }
    if (plan_steps_now && writes_due && job_running()) { // a plan's job holds its window (see above)
        if (!pack_import_active && mlog().loaded && mlog().durable != mlg::end(mlog()) && !closing &&
            mounted != file_client::mounted_stale && menu_link::usb_idle() && !uploading() XYF_AND_NOT_MTP_BUSY &&
            !file_client::left_out() && !file_client::blob_open() &&
            t - menu_log_flush_ms >= (menu_log_failed                     ? menu_log_retry_ms :
                                      plan_step_now != menu_log_plan_step ? 0u :
                                                                            menu_log_plan_ms)) {
            menu_log_start(true);
#if defined(XYF_SIM)
            ::xyf_sim::log("menu log: written in plan step %u at %u ms", plan_step_now, t);
#endif
        }
        return;
    }
    // As a host's file.write_staged would be accepted (storage_held: no job, recovery scan, probe or window close), with
    // no write window open (its own settle first) and nothing held across passes.
    if (writes_due || !menu_log_quiet()) return;
    mlg::Log& l = mlog();
    if (!l.loaded) {
        if (!menu_log_try_ms || t - menu_log_try_ms >= 1000u) { // once a second until A answers
            menu_log_try_ms = t | 1u;
            if (a_serving()) menu_log_load();
        }
        if (!l.loaded) return;
    }
    // The first write at once (the boot's decision kept early; storage.space waits for it), later ones once quiet.
    if (menu_log_started &&
        (l.durable == mlg::end(l) || t - rx_quiet_from < menu_log_command_ms || t - menu_log_ms < menu_log_quiet_ms ||
         t - menu_log_flush_ms < (menu_log_failed ? menu_log_retry_ms : menu_log_gap_ms)))
        return;
    // The packs are read first, for up to 2 s: on a volume without a checkpoint this write's window can take long (it
    // deletes what a power cut left half deleted), and home could not say meanwhile which packs there are.
    if (!menu_log_started && !xy_forever::mods_io::converging()) {
        if (!menu_log_first_ms) menu_log_first_ms = t | 1u;
        const U32 known = menu_log_packs;
        menu_log_packs = !content_reading();
        if (int32_t(t - menu_log_first_ms) < 2000 && !(known && menu_log_packs))
            return; // (a pass more: home draws them)
    }
    menu_log_started = 1;
    bool opened = false;
#if defined(XYF_SIM)
    ::xyf_sim::log("menu log: written at %u ms", t);
#endif
    menu_log_flush(opened); // whole (see menu_log_steps)
    if (opened) settle_writes(false); // closed at once (op 9: nothing is held, see above), no catalog fetch (the
    // library is unchanged), no `closing` (the saver and the page see no work)
}
void menu_log_turn() {
    if (!menu_log_on) return;
    menu_log_jobs();
    menu_log_own = 1;
    menu_log_files();
    menu_log_own = 0;
}
void menu_log_restart(const char* a, const char* b) {
    if (!menu_log_on) return;
    menu_log_add(false, a, b, "", "");
    mlog().restarting = 1;
}
void menu_log_leave(const char* a, const char* b) {
    if (!menu_log_on) return;
    menu_log_add(false, a, b, "", "");
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading() || storage_held(P::t_file_write)) return; // best effort
    bool opened = false;
    menu_log_own = 1;
    menu_log_flush(opened);
    if (opened) settle_writes(false); // closed before the boot or restart, as REBOOT's own close
    menu_log_own = 0;
}
// diag.menu_log: u32 from (an offset into this boot's lines). Reply: u32 status, u32 boot (0: the file not read
// yet), u32 at (the first byte's offset: past from when older lines were dropped), u32 end, u32 durable (this boot's
// bytes in the file), then this boot's lines from at (at most read_range_max - 16 bytes).
void menu_log_read(uint8_t seq, const uint8_t* payload, U32 length) {
    if (length != 4 || !menu_log_on) {
        status_only(P::t_menu_log, seq, length != 4 ? P::s_bad_request : P::s_state);
        return;
    }
    const mlg::Log& l = mlog();
    uint32_t at = 0;
    const U32 n = mlg::read(l, P::get32(payload), reinterpret_cast<char*>(files + 20), read_range_max - 16, at);
    P::put32(files, P::s_ok);
    P::put32(files + 4, l.loaded ? l.boot : 0u);
    P::put32(files + 8, at);
    P::put32(files + 12, mlg::end(l));
    P::put32(files + 16, l.durable);
    send(P::t_menu_log, seq, files, 20 + n);
}
}}
