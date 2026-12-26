// XY Forever USB service (usb_menu.hpp): per-firmware workspace swapping.
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
namespace usb_service {
// Pure rename(..., over=false) swaps of the workspace files (xw::file_names) between /fat32/projects/ and
// /fat32/xy-forever/workspaces/<id>/, journaled in /yaffs2/xy-forever/workspace-state.json. The same job swaps the mods of
// a build tried once (ws_mods: usb_menu_test_mods.cpp).

const U32 ws_kind = 4;
static_assert(sizeof(WorkspaceSlot) < 0x10000u, "workspace swapper fits in config slot region");
enum WorkspaceStep : U32 {
    ws_read = 0,
    ws_probe_fat,
    ws_enter_write,
    ws_write,
    ws_park_dirs,
    ws_park_file,
    ws_restore_dir,
    ws_restore_file,
    ws_mods,
    ws_close,
    ws_closing,
    ws_ended
};

// Narrow workspace IO: never widens storage_server::own_area.
static int ws_mkdir(ContentIo& io, const char* p) {
    if (io.link || !storage_server::workspace_mkdir_allowed(p)) return -1;
    const file_client::Reply r = file_client::mkdir(p);
    if (r.outcome) return io.fail(r);
    if (r.value >= 0) return 0;
    if (r.error != file_client::eexist) return -1;
    uint8_t record[file_client::record_bytes];
    const file_client::Reply q = file_client::stat(p, record);
    if (q.outcome) return io.fail(q);
    return q.value == 0 && (P::get32(record + 8) & 0xf000u) == 0x4000u ? 0 : -1;
}
static int ws_unlink(ContentIo& io, const char* p) {
    if (io.link || !storage_server::workspace_file_allowed(p)) return -1;
    const file_client::Reply r = file_client::unlink(p);
    if (r.outcome) return io.fail(r);
    return r.value >= 0 ? 0 : r.error == file_client::enoent ? 1 : -1;
}
static int ws_rmdir(ContentIo& io, const char* p) {
    if (io.link || !storage_server::workspace_rmdir_allowed(p)) return -1;
    const file_client::Reply r = file_client::rmdir(p);
    if (r.outcome) return io.fail(r);
    return r.value >= 0 ? 0 : r.error == file_client::enoent ? 1 : -1;
}
// Remove /fat32/xy-forever/workspaces/<id> (the workspace files and the folder) if present.
// Ignores missing/unmountable /fat32 so firmware deletion never fails when FAT32 is unavailable;
// returns false only when the link to A is lost.
bool workspace_remove_parked(ContentIo& io, const char* id) {
    char dir[file_engine::max_path];
    if (!xw::parked_dir(dir, sizeof(dir), id) || !storage_server::workspace_rmdir_allowed(dir)) return true;
    uint8_t record[file_client::record_bytes];
    const file_client::Reply st = file_client::stat(dir, record);
    if (st.outcome) {
        io.fail(st);
        return false;
    }
    if (st.value != 0) return true; // ENOENT or /fat32 unavailable
    char file[file_engine::max_path];
    for (U32 which = 0; which != xw::file_count; ++which) {
        if (xw::parked_file(file, sizeof(file), id, which)) ws_unlink(io, file);
        if (io.lost()) return false;
    }
    ws_rmdir(io, dir);
    return !io.lost();
}
static int ws_rename(ContentIo& io, const char* from, const char* to) {
    if (io.link || !storage_server::workspace_file_allowed(from) || !storage_server::workspace_file_allowed(to))
        return -1;
    return io.rename(from, to, false);
}
int ws_there(ContentIo& io, const char* p) {
    if (io.link || !storage_server::valid_path(p)) return -1;
    uint8_t record[file_client::record_bytes];
    const file_client::Reply r = file_client::stat(p, record);
    if (r.outcome) return io.fail(r);
    if (r.value == 0) return 0;
    return r.error == file_client::enoent ? 1 : -1;
}

static void workspace_finish_now(WorkspaceSlot& w, U32 error, U32 code) {
    w.error = error;
    w.code = code;
    w.step = ws_ended;
    job_finish(w.ended_ms);
}

static U32 ws_begin(const char* target) {
    stop_idle_gc();
    if (job_running() || closing XYF_OR_MTP_BUSY || uploading()) return P::s_busy;
    if (!a_serving()) return P::s_link;
    const U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    WorkspaceSlot& w = wslot();
    w.io.link = 0;
    w.put.step = 0;
    w.step = ws_read;
    w.length = w.error = w.code = w.which = 0;
    w.only_if_exists = w.mods = w.swap = w.to_test = 0;
    w.write_next = ws_close;
    xw::copy_id(w.target, target);
    w.from[0] = w.to[0] = w.text[0] = 0;
    w.id = ++job_counter;
    w.started_ms = w.ended_ms = now();
    job_kind = ws_kind;
    job_state = job_busy;
    job_usb = 0;
    return P::s_ok;
}
U32 workspace_begin(const char* target, bool only_if_exists) {
    if (!xw::valid_id(target)) return P::s_bad_request;
    const U32 code = ws_begin(target);
    if (code == P::s_ok) wslot().only_if_exists = only_if_exists ? 1u : 0u;
    return code;
}
U32 test_mods_begin(bool test) {
    const U32 code = ws_begin(test ? "test-mods" : "own-mods");
    if (code != P::s_ok) return code;
    WorkspaceSlot& w = wslot();
    w.mods = 1;
    w.to_test = test ? 1u : 0u;
    w.write_next = ws_mods;
    w.step = ws_enter_write;
    return code;
}

static void workspace_step(WorkspaceSlot& w) {
    const U32 failed = w.step;
    switch (w.step) {
    case ws_read: {
        uint32_t bytes = 0;
        U32 code = file_client::read_file(xw::state_path, 0, false, reinterpret_cast<uint8_t*>(w.text), xw::max_text,
                                          bytes, mounted);
        const bool live = code == P::s_ok;
        if (code == P::s_not_found)
            code = file_client::read_file(xw::state_old, 0, false, reinterpret_cast<uint8_t*>(w.text), xw::max_text,
                                          bytes, mounted);
        if (code == P::s_not_found) {
            if (w.only_if_exists) return workspace_finish_now(w, 0, 0);
            w.length = xw::format_active(w.text, sizeof(w.text), w.target);
            if (!w.length) return workspace_finish_now(w, xc::e_write, P::s_bad_request);
            w.write_next = ws_close;
            w.step = ws_enter_write;
            return;
        }
        if (code != P::s_ok) return workspace_finish_now(w, code == P::s_link ? xc::e_link : xc::e_read, code);
        xw::Record r;
        xw::parse(w.text, bytes, r);
        if (r.state == xw::st_newer) return workspace_finish_now(w, 0, 0); // newer schema: never overwrite
        if (r.state == xw::st_invalid) {
            if (w.only_if_exists) return workspace_finish_now(w, 0, 0);
            w.length = xw::format_active(w.text, sizeof(w.text), w.target);
            if (!w.length) return workspace_finish_now(w, xc::e_write, P::s_bad_request);
            w.write_next = ws_close;
            w.step = ws_enter_write;
            return;
        }
        if (r.state == xw::st_active) {
            if (xyf_core::json::same(r.entry, w.target)) {
                if (live) return workspace_finish_now(w, 0, 0); // no-op: zero writes
                w.length = xw::format_active(w.text, sizeof(w.text), w.target);
                w.write_next = ws_close;
                w.step = ws_enter_write;
                return;
            }
            xw::copy_id(w.from, r.entry);
            xw::copy_id(w.to, w.target);
            w.length = xw::format_phase(w.text, sizeof(w.text), false, w.from, w.to);
            w.write_next = ws_park_dirs;
            w.step = ws_probe_fat;
            return;
        }
        if (r.state == xw::st_parking) {
            xw::copy_id(w.from, r.from);
            xw::copy_id(w.to, w.target);
            if (live && xyf_core::json::same(r.to, w.target)) {
                w.length = 0;
                w.write_next = ws_park_dirs;
                w.step = ws_probe_fat;
                return;
            }
            w.length = xw::format_phase(w.text, sizeof(w.text), false, w.from, w.to);
            w.write_next = ws_park_dirs;
            w.step = ws_probe_fat;
            return;
        }
        // st_restoring: if target changed mid-restore, park partially-restored r.to first.
        if (xyf_core::json::same(r.to, w.target)) {
            xw::copy_id(w.from, r.from);
            xw::copy_id(w.to, r.to);
            w.length = live ? 0u : xw::format_phase(w.text, sizeof(w.text), true, w.from, w.to);
            w.write_next = ws_restore_dir;
            w.step = ws_probe_fat;
            return;
        }
        xw::copy_id(w.from, r.to);
        xw::copy_id(w.to, w.target);
        w.length = xw::format_phase(w.text, sizeof(w.text), false, w.from, w.to);
        w.write_next = ws_park_dirs;
        w.step = ws_probe_fat;
        return;
    }
    case ws_probe_fat: {
        // Never brick booting if /fat32 is absent, unmountable, or read-only: skip swap gracefully
        // before modifying workspace-state.json or opening a write window.
        if (!storage_server::workspace_mkdir_allowed(xw::fat_root)) return workspace_finish_now(w, 0, 0);
        uint8_t record[file_client::record_bytes];
        const file_client::Reply r = file_client::stat("/fat32", record);
        if (r.outcome) return workspace_finish_now(w, xc::e_link, P::s_link);
        if (r.value != 0) return workspace_finish_now(w, 0, 0);
        w.step = ws_enter_write;
        return;
    }
    case ws_enter_write: {
        const U32 code = enter_writes();
        if (code != P::s_ok) return workspace_finish_now(w, code == P::s_link ? xc::e_link : xc::e_write, code);
        w.step = w.length ? ws_write : w.write_next;
        return;
    }
    case ws_write: {
        const int r =
            xyf::records::replace(w.put, w.io, xw::state_path, reinterpret_cast<const uint8_t*>(w.text), w.length);
        if (r == xyf::records::replace_more) return;
        if (r > 0) w.step = w.write_next;
        break;
    }
    case ws_park_dirs: {
        char dir[file_engine::max_path];
        if (xw::parked_dir(dir, sizeof(dir), w.from) && !ws_mkdir(w.io, xw::fat_root) &&
            !ws_mkdir(w.io, xw::parked_root) && !ws_mkdir(w.io, dir)) {
            w.which = 0;
            w.step = ws_park_file;
        }
        break;
    }
    case ws_park_file: {
        if (w.which == xw::file_count) {
            w.length = xw::format_phase(w.text, sizeof(w.text), true, w.from, w.to);
            if (w.length) {
                w.write_next = ws_restore_dir;
                w.step = ws_write;
            }
            break;
        }
        const char* live = xw::live_files[w.which];
        const int st = ws_there(w.io, live);
        if (st < 0) break;
        if (st == 1) { // ENOENT: normal, skip
            ++w.which;
            return;
        }
        char parked[file_engine::max_path];
        if (xw::parked_file(parked, sizeof(parked), w.from, w.which) && ws_unlink(w.io, parked) >= 0 &&
            !ws_rename(w.io, live, parked)) {
            ++w.which;
            return;
        }
        break;
    }
    case ws_restore_dir:
        if (!ws_mkdir(w.io, xw::live_root)) {
            w.which = 0;
            w.step = ws_restore_file;
        }
        break;
    case ws_restore_file: {
        if (w.which == xw::file_count) {
            w.length = xw::format_active(w.text, sizeof(w.text), w.to);
            if (w.length) {
                w.write_next = ws_close;
                w.step = ws_write;
            }
            break;
        }
        char parked[file_engine::max_path];
        if (!xw::parked_file(parked, sizeof(parked), w.to, w.which)) break;
        const int st = ws_there(w.io, parked);
        if (st < 0) break;
        if (st == 1) { // ENOENT: normal, skip
            ++w.which;
            return;
        }
        const char* live = xw::live_files[w.which];
        if (ws_unlink(w.io, live) >= 0 && !ws_rename(w.io, parked, live)) {
            ++w.which;
            return;
        }
        break;
    }
    case ws_mods: {
        const int r = test_mods_step(w);
        if (!r) return;
        if (r > 0) w.step = ws_close;
        break;
    }
    case ws_close:
        if (writes_due) settle_quiet = 1;
        settle_job();
        w.step = ws_closing;
        return;
    default: return;
    }
    if (w.step == failed) {
        w.error = w.io.lost() ? xc::e_link : xc::e_write;
        w.code = w.io.lost() ? P::s_link : P::s_storage;
        if (writes_due) settle_quiet = 1;
        settle_job();
        w.step = ws_closing;
    }
}

void workspace_pump() {
    WorkspaceSlot& w = wslot();
    const U32 start = now();
    while (w.step < ws_closing && now() - start < job_slice_ms) workspace_step(w);
    if (w.step == ws_closing && !closing) workspace_finish_now(w, w.error, w.code);
}

void workspace_view(JobView& v) {
    const WorkspaceSlot& w = wslot();
    v.state = job_state;
    v.id = w.id;
    v.phase = w.step != ws_ended ? 0u : w.error ? U32(xc::phase_failed) : U32(xc::phase_done);
    v.done = w.step;
    v.total = ws_ended;
    v.error = w.step == ws_ended ? w.error : 0u;
    v.status = w.code;
}

void workspace_status(uint8_t seq, U32 want) {
    const WorkspaceSlot& w = wslot();
    const U32 phase = w.step != ws_ended ? 0u : w.error ? U32(xc::phase_failed) : U32(xc::phase_done);
    const U32 values[11] = {
        w.id, phase, w.step, ws_ended, w.error, w.code, (w.step == ws_ended ? w.ended_ms : now()) - w.started_ms,
        0,    0,     0,      0};
    job_status_reply(seq, want, values, w.target);
}

// Whether id is currently the active (or mid-park/restore) workspace in workspace-state.json.
bool workspace_is_active(const char* id) {
    if (!id || !id[0]) return false;
    char text[xw::max_text + 1];
    uint32_t bytes = 0;
    U32 code = file_client::read_file(xw::state_path, 0, false, reinterpret_cast<uint8_t*>(text), xw::max_text, bytes,
                                      mounted);
    if (code == P::s_not_found)
        code = file_client::read_file(xw::state_old, 0, false, reinterpret_cast<uint8_t*>(text), xw::max_text, bytes,
                                      mounted);
    if (code != P::s_ok) return false;
    xw::Record r;
    xw::parse(text, bytes, r);
    if (r.state == xw::st_active) return xyf_core::json::same(r.entry, id);
    if (r.state == xw::st_parking) return xyf_core::json::same(r.from, id);
    if (r.state == xw::st_restoring) return xyf_core::json::same(r.to, id);
    return false;
}

bool ws_needs_swap(const char* id) {
    if (!id || !id[0]) return false;
    settings_load();
    if (!settings().workspaces) return false;
    if (!a_serving() || job_running() || closing) return false;
    if (file_client::mount_ready(mounted) != P::s_ok) return false;
    char text[xw::max_text + 1];
    uint32_t bytes = 0;
    const U32 code = file_client::read_file(xw::state_path, 0, false, reinterpret_cast<uint8_t*>(text), xw::max_text,
                                            bytes, mounted);
    if (code != P::s_ok) return true;
    xw::Record r;
    xw::parse(text, bytes, r);
    return xw::needs_converge(true, true, r, id);
}
}
