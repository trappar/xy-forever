// XY Forever USB service (usb_menu.hpp): the job of works that are renames, each step of which can run again after a cut.
#include "menu/usb_menu_rename_job.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
namespace usb_service {
const U32 rename_kind = 4;
static_assert(sizeof(RenameSlot) < 0x10000u, "the rename job fits in the config slot's region");
enum RenameStep : U32 { rn_enter_write = 0, rn_work, rn_closing, rn_ended };

int there(ContentIo& io, const char* p) {
    if (io.link || !storage_server::valid_path(p)) return -1;
    uint8_t record[file_client::record_bytes];
    const file_client::Reply r = file_client::stat(p, record);
    if (r.outcome) return io.fail(r);
    if (r.value == 0) return 0;
    return r.error == file_client::enoent ? 1 : -1;
}

static void rename_finish(RenameSlot& w, U32 error, U32 code) {
    w.error = error;
    w.code = code;
    w.step = rn_ended;
    job_finish(w.ended_ms);
}

U32 rename_begin(U32 work) {
    stop_idle_gc();
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    const U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    RenameSlot& w = rename_slot();
    w.io.link = 0;
    w.put.step = 0;
    w.step = rn_enter_write;
    w.work = work;
    w.error = w.code = w.at = w.which = w.length = 0;
    w.id = ++job_counter;
    w.started_ms = w.ended_ms = now();
    job_kind = rename_kind;
    job_state = job_busy;
    job_usb = 0;
    return P::s_ok;
}

static void rename_step(RenameSlot& w) {
    if (w.step == rn_enter_write) {
        const U32 code = enter_writes();
        if (code != P::s_ok) return rename_finish(w, code == P::s_link ? xc::e_link : xc::e_write, code);
        w.step = rn_work;
        return;
    }
    if (w.step == rn_work) {
        const int r = w.work == rw_parked ? parked_step(w) : test_mods_step(w);
        if (!r) return;
        if (r < 0) {
            w.error = w.io.lost() ? xc::e_link : xc::e_write;
            w.code = w.io.lost() ? P::s_link : P::s_storage;
        }
    }
    if (writes_due) settle_quiet = 1;
    settle_job();
    w.step = rn_closing;
}

void rename_pump() {
    RenameSlot& w = rename_slot();
    const U32 start = now();
    while (w.step < rn_closing && now() - start < job_slice_ms) rename_step(w);
    if (w.step == rn_closing && !closing) rename_finish(w, w.error, w.code);
}

const char* rename_name() {
    static const char* const names[3] = {"own-mods", "test-mods", "parked-workspaces"};
    return names[rename_slot().work];
}

void rename_view(JobView& v) {
    const RenameSlot& w = rename_slot();
    v.state = job_state;
    v.id = w.id;
    v.phase = w.step != rn_ended ? 0u : w.error ? U32(xc::phase_failed) : U32(xc::phase_done);
    v.done = w.step;
    v.total = rn_ended;
    v.error = w.step == rn_ended ? w.error : 0u;
    v.status = w.code;
}

void rename_status(uint8_t seq, U32 want) {
    const RenameSlot& w = rename_slot();
    JobView v;
    rename_view(v);
    const U32 values[11] = {
        w.id, v.phase, v.done, v.total, w.error, w.code, (w.step == rn_ended ? w.ended_ms : now()) - w.started_ms,
        0,    0,       0,      0};
    job_status_reply(seq, want, values, rename_name());
}
}
