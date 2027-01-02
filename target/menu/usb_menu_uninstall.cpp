// XY Forever USB service (usb_menu.hpp): The uninstall.
#include "menu/usb_menu_uninstall.hpp"
#include "platform/decimal.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_pack_list.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_content.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_recovery.hpp"
#include "content/pack_plan.hpp"
#include "content/stock_recovery.hpp"
#include "platform/copy.hpp"
#include "ui/ble_blocked.hpp"
namespace usb_service {

// Keep the confirmed identity outside the shared job slot. Checking again must never
// silently substitute another OS or turn a complete stock restore into a partial one.
struct RestoreChoice {
    U32 job, checked, os, content, target, token;
    uint8_t sha[32];
    char label[96];
};
static RestoreChoice choice XYF_BOOT_ZERO = {};
U32 uninstall_choice(U32 id) {
    if (id != choice.job) return 0;
    if (uninstall_active()) return 1;
    if (!choice.checked) return 7;
    if (!choice.target && choice.os) return 8;
    if (choice.target == 1) return choice.content ? 2u : 6u;
    return choice.target == 2 ? 3u : choice.target == 3 ? 5u : 4u;
}

UninstallJob uninstall_job XYF_BOOT_ZERO = {};
// The whole check found less than names and sizes promised: until one finds everything, each preview is a whole check.
static bool look_doubted XYF_DATA = false;
constexpr char root_image_path[] = "/yaffs2/os.ldr", open_xy_folder[] = "/yaffs2/open-xy";
// The stock recovery job checks every known source for 1.2.1. Only when no
// exact copy survives do we try the previous and upgrade entries by their manifest hashes.
enum : U32 { uninstall_stock, uninstall_previous, uninstall_upgrade, uninstall_source_count };
const char* const uninstall_sources[] = {xyf::stock_recovery::os, "/yaffs2/xy-forever/firmware/previous/os.ldr",
                                         "/yaffs2/xy-forever/firmware/upgrade/os.ldr"};
const char* const check_ids[] = {xa::previous_id, xa::upgrade_id};
bool uninstall_active() { return uninstall_job.step != un_idle && uninstall_job.step != un_failed; }
bool uninstall_owned() { return uninstall_active() || (uninstall_job.step == un_failed && job_kind == uninstall_kind); }
void uninstall_check_close(U32 id) {
    if (id == uninstall_job.id && uninstall_job.preview && uninstall_active()) uninstall_job.closed = true;
}
bool uninstall_check_closed() { return uninstall_job.closed && uninstall_job.preview && uninstall_active(); }
static void uninstall_stage(UninstallStep next, const char* detail) {
    uninstall_job.step = next;
    uninstall_job.detail = detail;
    uninstall_job.at = 0;
}
static void uninstall_tree(const char* root) {
    Tree& t = slot().uninstall.tree;
    join(t.path, root, "");
    t.root = xt::length(root);
    t.at = t.left = t.single = 0;
}
// head, the OS's name, tail: the step's line (in JobSlot's said, until the one after the next).
static const char* named(UninstallJob& u, const char* head, const char* tail = "") {
    const char* const parts[3] = {head, u.name, tail};
    char* out = slot().uninstall.said[u.said_at ^= 1u];
    U32 at = 0;
    for (const char* t : parts)
        for (; *t && at + 1 < sizeof(slot().uninstall.said[0]); ++t) out[at++] = *t;
    out[at] = 0;
    return out;
}
// A complete restore lacks restore_short bytes: "Free 62.4 MiB for stock files".
static const char* space_detail(UninstallJob& u) {
    char size[16];
    xyf::size_text_up(size, xyf::packs::kib(restore_short));
    char* const out = slot().uninstall.said[u.said_at ^= 1u];
    join(out, "Free ", size, " for stock files");
    return out;
}
// head, the OS's name, tail: a text of its end (in JobSlot's end).
static const char* end_text(UninstallJob& u, const char* head, const char* tail) {
    const char* const parts[3] = {head, u.name, tail};
    U32 at = 0;
    for (const char* t : parts)
        for (; *t && at + 1 < sizeof(slot().uninstall.end); ++t) slot().uninstall.end[at++] = *t;
    slot().uninstall.end[at] = 0;
    return slot().uninstall.end;
}
// The end in an owner's words (UninstallJob::said_*), from the step and the code; the detail is the log's and the
// wire's. Before un_restore nothing has changed; before un_flash the boot partition has not.
static void uninstall_says(UninstallJob& u, U32 code) {
    const UninstallStep step = u.step;
    const bool none = u.from == uninstall_source_count;
    u.said_title = "uninstall failed";
    u.said_next =
        u.preview ? "Open this page again to check again." : "XY Forever is still installed: uninstall again.";
    if (u.os_written) {
        u.said_title = end_text(u, "", " installed");
        u.said_end = step == un_sync ? "Some XY Forever files may be left." : "Some XY Forever files are left.";
        u.said_next = "Turn the OP-XY off and on to start it.";
        return;
    }
    if (code == P::s_link) {
        u.said_end = "Storage doesn't answer.";
        u.said_next = "Turn the OP-XY off and on, then uninstall.";
    } else if (code == P::s_too_large) {
        char size[16];
        xyf::size_text_up(size, xyf::packs::kib(restore_short));
        join(slot().uninstall.end, "Not enough space: free ", size, ".");
        u.said_end = slot().uninstall.end;
    } else if (content_unfinished()) {
        u.said_end =
            step < un_restore ? "The last content change isn't finished." : end_text(u, "Can't restore ", "'s files.");
        u.said_next = "Boot first, then uninstall.";
    } else if (step < un_check && (code == P::s_refused || code == P::s_not_found)) {
        u.said_end = "Some system files are missing or wrong.";
        u.said_next = "Reinstall OP-XY 1.2.1: hold COM at power-on.";
    } else if (step < un_restore && none && code != P::s_storage) {
        u.said_end = u.os ? "OP-XY 1.2.1's factory files are missing." : "There is no OS to restore.";
        u.said_next = "Add OP-XY 1.2.1's .tfw on the website.";
    } else if (step < un_restore) {
        u.said_end = code == P::s_sha || code == P::s_refused ? "The files to restore have changed." :
                                                                "Can't read the files to restore.";
    } else if (step < un_workspace) u.said_end = end_text(u, "Can't restore ", "'s files.");
    else if (step < un_root_check) u.said_end = "Can't restore the workspace.";
    else u.said_end = end_text(u, "Can't install ", ".");
    if (!must_repeat()) return;
    if (step == un_flash) u.said_end = "The OP-XY can't start as it is.";
    u.said_next = 0; // the line every page has then (again_text)
}
static void uninstall_fail(U32 code, const char* detail) {
    auto& u = uninstall_job;
    uninstall_says(u, code);
    menu_log_event(u.preview    ? "uninstall: check failed:" :
                   u.os_written ? "uninstall: ended:" :
                                  "uninstall: failed:",
                   detail, u.said_end);
    if (u.fd >= 0 && !u.io.lost()) u.io.close(u.fd);
    u.fd = -1;
    u.code = code;
    u.ended = now();
    result.put_ok = put_expected = 0;
    job_kind = uninstall_kind;
    if (cslot().copies.bytes && !u.io.lost() && !cslot().io.lost() && !closing && !uninstall_close_failed &&
        mounted != file_client::mounted_stale && file_client::mount_ready(mounted) == P::s_ok &&
        enter_writes() == P::s_ok) {
        job_state = job_busy;
        return uninstall_stage(un_discard, detail);
    }
    settle_begin();
    job_state = job_ended;
    uninstall_stage(un_failed, detail);
}
U32 uninstall_begin(bool preview, U32 token, bool look) {
    if (token && token != choice.token) return P::s_refused;
    if (!menu_usb) return P::s_refused; // the stock service identity gate did not open
    stop_idle_gc();
    if (uninstall_active() || recovery_pending || job_running() || closing || uploading() ||
        file_client::left_out() XYF_OR_MTP_BUSY || xy_forever::mods_io::converging())
        return P::s_busy;
    if (!a_serving()) return P::s_link;
#if defined(XYF_BLE_GATED)
    if (const U32 refused = preview ? U32(P::s_ok) : xy_forever::usb_menu::bluetooth_uninstall(false)) return refused;
#endif
    const U32 code = file_client::mount_ready(mounted);
    if (code != P::s_ok) return code;
    auto& u = uninstall_job;
    u.id = ++job_counter;
    u.started = now();
    cslot().copies.reset();
    u.preview = preview;
    u.look = preview && look && !look_doubted;
    u.complete = u.closed = u.os = u.back = u.page = false;
    u.token = token;
    if (preview) {
        choice.job = u.id;
        choice.checked = choice.token = choice.target = choice.os = choice.content = 0;
        choice.label[0] = 0;
    } else choice.job = choice.token = 0;
    u.ended = u.code = u.crc = u.skip = u.io.link = u.from = u.differs = u.bytes = u.steps = u.mods = u.removed = 0;
    u.stock = true;
    u.stock_id = xa::stock_id;
    u.manager = u.root_image = u.content = u.dismissed = u.own_mods = u.os_written = false;
    u.said_title = u.said_end = u.said_next = 0;
    u.name[0] = 0;
    uninstall_close_failed = false;
    u.fd = -1;
    result.put_ok = put_expected = 0;
    job_kind = uninstall_kind;
    job_state = job_busy;
    job_usb = 0;
    uninstall_stage(un_root, "Checking device files");
    return P::s_ok;
}
void restore_command(uint8_t seq, const uint8_t* payload, U32 length) {
    if (length != 4 || P::get32(payload) > 2) return (void)status_only(P::t_restore_status, seq, P::s_bad_request);
    if (P::get32(payload)) {
        const U32 code = uninstall_begin(true, 0, P::get32(payload) == 2);
        if (code) return (void)status_only(P::t_restore_status, seq, code);
    }
    uint8_t p[124];
    const U32 fields[] = {
        P::s_ok,     uninstall_active() ? choice.job : 0u, choice.checked, choice.os, choice.content, choice.target,
        choice.token};
    for (U32 i = 0; i < 7; ++i) P::put32(p + 4 * i, fields[i]);
    bool more = true;
    for (U32 i = 0; i < sizeof(choice.label); ++i) {
        more = more && choice.label[i];
        p[28 + i] = more ? choice.label[i] : 0;
    }
    result.last_status = P::s_ok;
    send(P::t_restore_status, seq, p, sizeof(p));
}
// Legacy clients confirm without a preview. Continue the page's in-flight check as
// their uninstall job, without interrupting a recovery write.
bool uninstall_check_yield(const uint8_t* payload, U32 length) {
    return length == 4 && P::get32(payload) == 1 && uninstall_active() && uninstall_job.preview &&
           !uninstall_job.closed;
}
void uninstall_command(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = P::s_bad_request;
    if (uninstall_check_yield(payload, length)) {
        code = P::s_ok;
#if defined(XYF_BLE_GATED)
        code = xy_forever::usb_menu::bluetooth_uninstall(true);
#endif
        if (!code) {
            uninstall_job.preview = false;
            choice.job = choice.token = 0;
        }
    } else if ((length == 4 || length == 8) && P::get32(payload) == 1) {
        const U32 token = length == 8 ? P::get32(payload + 4) : 0;
        code = length == 8 && !token ? U32(P::s_refused) : uninstall_begin(false, token);
    }
    if (code) {
        status_only(P::t_uninstall_start, seq, code);
        return;
    }
    uint8_t p[24] = {};
    P::put32(p + 4, uninstall_job.id);
    const char* serial = unit_serial();
    for (U32 i = 0; i < 16 && serial[i]; ++i) p[8 + i] = serial[i];
    send(P::t_uninstall_start, seq, p, sizeof(p));
}
// The running stage (1-based, step_times.hpp uninstall_ms) and how far it is: usb_menu_service.hpp uninstall_progress.
U32 uninstall_at(uint32_t& done, uint32_t& total, uint32_t& unit) {
    const auto& u = uninstall_job;
    done = total = unit = 0;
    const bool bytes = u.step == un_read || u.step == un_root_read || u.step == un_copy || u.step == un_back ||
                       u.step == un_hash_stage || u.step == un_flash;
    if (bytes) {
        done = u.at;
        total = u.stock || u.step != un_read ? u.bytes : 0; // a previous image's size: known once read
        unit = 2;
    }
    if (u.step == un_checking || u.step == un_switching) { // the recovery files checked, the content restored
        const ContentSlot& c = cslot();
        done = c.job.done;
        total = c.job.total;
        unit = c.verify_stock || c.restore_stock ? 2u : 1u; // (a switch: its files)
    } else if (u.step == un_tidying) { // the official content checked
        JobView v;
        adopt_view(v);
        done = v.done;
        total = v.total;
        unit = 2;
    } else if (u.step == un_fat_remove || u.step == un_count || u.step == un_remove) { // XY Forever's files
        done = u.removed;                                      // (the user drive's before the count)
        total = u.step == un_remove ? slot().uninstall.walk.files : 0;
        unit = 1;
    } else if (u.step == un_publish || u.step == un_leftovers || u.step == un_sync || u.step == un_done)
        done = total = 1; // the stage's end
    switch (u.step) {
    case un_checking: return 2;
    case un_source:
    case un_read: return 3;
    case un_restore:
    case un_switching: return 4;
    case un_tidy:
    case un_tidying: return 5;
    case un_workspace:
    case un_workspacing: return 6;
    case un_root_check:
    case un_root_read:
    case un_make:
    case un_copy: return 7;
    case un_back:
    case un_publish: return 8;
    case un_close:
    case un_hash_stage: return 9;
    case un_flash: return 10;
    case un_fat_remove:
    case un_count:
    case un_remove:
    case un_leftovers:
    case un_sync:
    case un_done: return 11;
    default: return 1;
    }
}
void uninstall_view(JobView& v) {
    const auto& u = uninstall_job;
    v.id = u.id;
    v.phase = u.step == un_done        ? xc::phase_done :
              u.step == un_failed      ? xc::phase_failed :
              u.step < un_restore      ? xc::phase_inputs :
              u.step <= un_workspacing ? xc::phase_content :
                                         xc::phase_finish;
    uint32_t unit;
    uninstall_at(v.done, v.total, unit);
    v.error = u.code ? (u.code == P::s_link ? xc::e_link : xc::e_verify) : 0u;
    v.status = u.code;
    v.state = u.step == un_done || u.step == un_failed ? job_ended : job_busy;
}
// It waits for a content job of its own, whose steps count as its (uninstall_turn adds them once that ends); or for any.
static bool content_waited(const UninstallJob& u) { return u.step == un_checking || u.step == un_switching; }
static bool job_waited(const UninstallJob& u) {
    return content_waited(u) || u.step == un_tidying || u.step == un_workspacing;
}
void uninstall_status(uint8_t seq, U32 want) {
    const auto& u = uninstall_job;
    if (want && want != u.id) {
        status_only(P::t_job_status, seq, P::s_not_found);
        return;
    }
    JobView v;
    uninstall_view(v);
    uint8_t p[80] = {};
    const U32 fields[] = {v.id,
                          v.phase,
                          v.done,
                          v.total,
                          v.error,
                          v.status,
                          (u.ended ? u.ended : now()) - u.started,
                          u.steps + (content_waited(u) ? cslot().job.steps : 0u)};
    for (U32 i = 0; i < sizeof(fields) / sizeof(*fields); ++i) P::put32(p + 4 + 4 * i, fields[i]);
    for (U32 i = 0; i < 31 && u.detail[i]; ++i) p[48 + i] = u.detail[i];
    send(P::t_job_status, seq, p, sizeof(p));
}
void uninstall_writes(U32 sectors, bool back) {
    static U32 drawn XYF_DATA = 0;
    auto& u = uninstall_job;
    if (u.step != un_flash) return;
    const bool turned = back && !u.back;
    if (turned) {
        u.back = true;
        u.detail = named(u, "Verifying ");
        u.at = 0;
    }
    const U32 bytes = sectors > u.bytes >> 9 ? u.bytes : sectors << 9;
    if (back == u.back && bytes > u.at) u.at = bytes;
    if (!turned && now() - drawn < 200u) return; // a frame takes time from the write
    drawn = now();
    key_ui::job_view();
}
static bool uninstall_close() {
    auto& u = uninstall_job;
    const int fd = u.fd;
    u.fd = -1;
    return u.io.close(fd) == 0;
}
// Check directory-entry types (stat follows links) before opening any path for writing or
// walking the manager tree. An existing upload is unlinked before open so a hardlink is safe too.
static void uninstall_list(UninstallJob& u) {
    char name[file_client::max_name + 1];
    uint32_t kind = 0;
    const bool root = u.step == un_root;
    const int found = u.io.list_one(root ? "/yaffs2" : xa::root, u.skip++, name, kind);
    if (found < 0) return uninstall_fail(P::s_storage, "Can't list device files");
    if (found) {
        if (root && xt::same(name, "os.ldr")) {
            if (kind != 0) return uninstall_fail(P::s_refused, "Root OS is not a regular file");
            u.root_image = true;
        }
        if (root && xt::same(name, "content")) {
            if (kind != 1) return uninstall_fail(P::s_refused, "Invalid content folder");
            u.content = true;
        }
        if (root && xt::same(name, "open-xy")) u.mods = kind + 1;
        if (root && xt::same(name, "xy-forever")) {
            if (kind != 1) return uninstall_fail(P::s_refused, "Invalid XY Forever folder");
            u.manager = true;
        }
        if (!root && xt::same(name, "tmp") && kind != 1)
            return uninstall_fail(P::s_refused, "Invalid temporary folder");
        return;
    }
    if (root && !u.content) return uninstall_fail(P::s_not_found, "Missing content folder");
    u.skip = 0;
    u.step = root && u.manager ? un_tmp : un_check;
}
// Use the same content eligibility checks for the preview and the confirmed job.
// A verified OS by itself cannot switch back to a deleted managed factory set.
// A legacy device already in the official state can still use its live files.
static U32 uninstall_plan(UninstallJob& u) {
    u.live_stock = u.live_previous = false;
    u.from = u.os ? uninstall_stock : uninstall_previous;
    if (u.os && u.complete) return P::s_ok;
    uint32_t got = 0;
    const U32 code = file_client::read_file(xc::record_path, 0, true, files, xc::head_bytes, got, mounted);
    if (code == P::s_ok) {
        xc::State state;
        xc::parse(files, got, state);
        u.live_stock = state.kind == xc::official;
        u.live_previous = state.kind == xc::installed && xt::same(state.entry, xa::previous_id);
    } else if (code == P::s_not_found) {
        xyf::managed_asset::File old;
        if (u.io.stat_asset(xc::record_old, old) != 1) return P::s_storage;
        u.live_stock = true;
    } else return code;
    if (!u.os) return P::s_ok;
    xyf::managed_asset::File file;
    if (u.live_stock) {
        const int migrated = u.io.stat_asset(xc::managed_list, file);
        if (migrated < 0) return P::s_storage;
        if (migrated) return P::s_ok;
        const int original = u.io.stat_asset(xc::original_list, file);
        if (original < 0) return P::s_storage;
        if (!original) return P::s_ok;
    } else {
        const char* ids[] = {"opxy-121", "opxy-121-stock"};
        for (const char* id : ids) {
            bool found = false;
            if (!official_121(id, found)) continue;
            char path[file_engine::max_path];
            if (!join(path, xc::firmware, id, "/content.sha256")) return P::s_storage;
            const int listed = u.io.stat_asset(path, file);
            if (listed < 0) return P::s_storage;
            if (listed) continue;
            u.stock_id = id;
            return P::s_ok;
        }
    }
    u.from = uninstall_previous;
    return P::s_ok;
}
static void uninstall_restore(UninstallJob& u) {
    if (u.from == uninstall_upgrade || (!u.stock && u.live_previous))
        return uninstall_stage(un_workspace, named(u, "Restoring ", " workspace"));
    if (u.stock && !u.complete && u.live_stock) {
        u.step = un_tidy;
        return;
    }
    job_state = job_ended; // hand the slot to the content job
    const U32 code =
        u.stock && u.complete ? restore_begin() : content_begin(u.stock ? u.stock_id : xa::previous_id, true, true);
    if (code) return uninstall_fail(code, named(u, "Can't restore ", " content"));
    u.step = un_switching;
}
#if defined(XYF_UNINSTALL_REHEARSAL)
// the uninstall rehearsal (xyf-build --xyf-uninstall-rehearsal; the product's verifier refuses it): un_flash
// skips the stock boot write, and only it, with the staged stock OS checked as the write would have it. The tree is
// then removed and the restart (uninstall_restart) opens the menu: XY Forever, still in the boot partition, runs the
// first start there. Strictly less than the uninstall: no stock call of its own.
static __attribute__((noinline)) void uninstall_rehearsal() {
    menu_log_event("uninstall: rehearsal:", "the stock boot write skipped");
#if defined(XYF_SIM)
    ::xyf_sim::log("uninstall: rehearsal: the stock boot write skipped");
#endif
}
#endif
// What the check found, for the owner to confirm: target 0 none, 1 OS 1.2.1, 2 the previous entry, 3 the upgrade entry.
static void uninstall_offer(const UninstallJob& u, U32 target) {
    choice.job = u.id;
    choice.checked = 1;
    choice.os = u.os;
    choice.content = u.complete;
    choice.target = target;
    choice.token = target ? u.id : 0;
    for (U32 i = 0; i != 32; ++i) choice.sha[i] = u.sha[i];
    choice.label[0] = 0;
    if (target) join(choice.label, u.name, "");
}
// The whole check of a confirmed uninstall found another result than the owner confirmed. Nothing has changed yet: the
// job ends, and the new result is what its page (or a client's next check) offers.
static void uninstall_reoffer(UninstallJob& u, U32 target, U32 code, const char* detail) {
    uninstall_offer(u, target);
    look_doubted = true;
    u.dismissed = u.page;
    uninstall_fail(code, detail);
}
bool uninstall_reoffered(U32 id) {
    const auto& u = uninstall_job;
    return u.page && u.id == id && u.step == un_failed && choice.job == id;
}
// the next copy (un_source), after one missing or not stock 1.2.1. None left: the uninstall fails, saying there
// is no OS to restore (or that the stock copy there differs).
static void uninstall_next_source(UninstallJob& u, bool differs) {
    u.differs |= differs;
    if (u.stock) return uninstall_fail(P::s_sha, "Stock OS changed; check again");
    if (++u.from == uninstall_source_count) {
        const U32 code = !u.os && u.differs ? P::s_sha : P::s_not_found;
        const char* const why = u.os      ? "Add 1.2.1 .tfw for factory files" :
                                u.differs ? "No verified OS to restore" :
                                            "No OS to restore";
        if (u.token) return uninstall_reoffer(u, 0, code, why);
        if (u.preview) uninstall_offer(u, 0);
        return uninstall_fail(code, why);
    }
    u.step = un_source;
}
// u.name: library entry id's name as the Firmware page shows it (its catalog name and version), else fallback.
// False: no such entry.
static bool uninstall_name(UninstallJob& u, const char* id, const char* fallback) {
    const xyf::catalog::Item* item = catalog_item(id);
    U32 at = 0;
    for (U32 i = 0; item && i != sizeof(item->name) && item->name[i] && at + 1 < sizeof(u.name); ++i)
        u.name[at++] = item->name[i];
    if (at && item->version[0] && at + 1 < sizeof(u.name)) u.name[at++] = ' ';
    for (U32 i = 0; at && i != sizeof(item->version) && item->version[i] && at + 1 < sizeof(u.name); ++i)
        u.name[at++] = item->version[i];
    if (!at)
        for (const char* p = fallback; *p && at + 1 < sizeof(u.name); ++p) u.name[at++] = *p;
    u.name[at] = 0;
    return item != 0;
}
// the previous entry, when no stock copy checked: its name ("Open-XY 0.0.8"; "Previous OS" without one), its
// SHA-256 from its manifest. Not in the library: false, the next copy (none: nothing to restore).
static bool uninstall_previous_entry(UninstallJob& u) {
    const char* fallback = u.from == uninstall_upgrade ? "Upgrade OS" : "Previous OS";
    if (!uninstall_name(u, check_ids[u.from - uninstall_previous], fallback)) return false;
    return record_sha(xa::check_manifests[u.from - uninstall_previous], u.sha, &u.bytes);
}
// The answer of a check: whether OS 1.2.1 and its factory set are there. Then the copy to restore (un_source).
static void uninstall_found(UninstallJob& u, bool os, bool content) {
    u.os = os;
    u.complete = content;
    if (restore_short) return uninstall_fail(P::s_too_large, space_detail(u));
    const U32 code = uninstall_plan(u);
    if (code) return uninstall_fail(code, "Can't check content state");
    u.step = un_source;
}
static void uninstall_look(UninstallJob& u) {
    const U32 r = look_step();
    if (r == xc::x_more) return;
    if (r != xc::x_done) return uninstall_fail(P::s_storage, "Stock recovery check failed");
    if (!stock_look.unsure) return uninstall_found(u, stock_look.os, stock_look.content);
    u.look = false;
    u.step = un_check;
}
// the library entry id whose workspace should be restored before uninstall wipes /yaffs2/xy-forever/.
static const char* uninstall_workspace_id(const UninstallJob& u) {
    if (!u.stock) return check_ids[u.from - uninstall_previous];
    return !catalog_item("opxy-121") && catalog_item("opxy-121-stock") ? "opxy-121-stock" : "opxy-121";
}
// /yaffs2/firmware.version as the stock updater left it: OS 1.2.1's, or that of upgrade/'s OS when it is the one restored.
static bool uninstall_version(UninstallJob& u) {
    namespace cv = xyf::converge;
    char text[cv::os_version_max], line[cv::os_version_max];
    const xyf::catalog::Item* item = u.from == uninstall_upgrade ? catalog_item(check_ids[1]) : nullptr;
    cv::os_version(text, item ? item->kind : 0u, item ? item->version : "1.2.1");
    if (!xy_forever::usb_menu::os_version_due(text)) return true;
    if (enter_writes() != P::s_ok) return false;
    const U32 n = cv::os_version_line(text, line);
    xyf::records::Replace put;
    put.step = 0;
    int r = xyf::records::replace_more;
    for (U32 k = 0; k != 16 && r == xyf::records::replace_more; ++k)
        r = xyf::records::replace(put, u.io, cv::os_version_path, reinterpret_cast<const uint8_t*>(line), n, files,
                                  file_client::piece_max);
    return r == xyf::records::replace_done;
}
// Open-XY's files in user/: a mod's own settings (<id>.cfg) and a player's (<id>.g0, <id>.g1). Stock has none so named.
static bool mod_setting(const char* name) {
    U32 n = 0;
    while (name[n] && name[n] != '.') {
        const char c = name[n++];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return n && (xt::same(name + n, ".cfg") || xt::same(name + n, ".g0") || xt::same(name + n, ".g1"));
}
// The OS's logs/log_*.txt: other firmware's lines are among them.
static bool os_log(const char* name) {
    const U32 n = xt::length(name);
    return n > 8 && name[0] == 'l' && name[1] == 'o' && name[2] == 'g' && name[3] == '_' &&
           xt::same(name + n - 4, ".txt");
}
// The next file of user/ (settings) or of logs/. tree_done: none left.
static U32 uninstall_files(UninstallJob& u, bool settings) {
    const char* const folder = settings ? "/yaffs2/user" : "/yaffs2/logs";
    char name[file_client::max_name + 1], path[file_engine::max_path];
    uint32_t kind = 0;
    const int found = u.io.list_one(folder, u.skip, name, kind);
    if (found <= 0) return found ? tree_failed : tree_done;
    if (kind || !(settings ? mod_setting(name) : os_log(name)) || !join_name(path, folder, name)) ++u.skip;
    else if (tree_change(0x25u, path) != P::s_ok) return tree_failed;
    return tree_more;
}
// A build's record that open-xy.com copied to the top beside os.ldr. Another tool's file of that name stays: Open-XY's
// says its format in the first line or two.
static U32 uninstall_record(UninstallJob& u, const char* path, const char* format) {
    uint8_t head[64];
    const int fd = u.io.open(path, false);
    if (fd == -2) return P::s_ok;
    if (fd < 0) return u.io.lost() ? P::s_link : P::s_ok; // (a folder)
    const int n = u.io.read(fd, head, sizeof(head));
    if (u.io.close(fd) || n < 0) return P::s_storage;
    if (!xt::contains_ignoring_case(reinterpret_cast<const char*>(head), U32(n), format)) return P::s_ok;
    return tree_change(0x25u, path);
}
// What else an untouched OP-XY does not have, one change a call: only over the OS just written and read back. With
// stock 1.2.1: Open-XY's folder, settings and build records, the logs, an empty content/dlc/. Always the two OS images
// at the top (the dev menu's install file, and the OS before XY Forever). With the complete factory set too, last: the
// dev-menu marker. A cut before it leaves stock 1.2.1 with the dev menu.
static U32 uninstall_leftovers(UninstallJob& u) {
    U32 step = tree_done, code = P::s_ok;
    switch (u.at) {
    case 0:
        if (!u.stock || !u.mods) break;
        if (u.mods != 2) code = tree_change(0x25u, open_xy_folder); // (a link: itself)
        else { uninstall_tree(open_xy_folder); }
        break;
    case 1:
        if (u.stock && u.mods == 2) step = tree_step(slot().uninstall.tree, files, true);
        u.skip = 0;
        break;
    case 2:
        if (u.stock) step = uninstall_files(u, true);
        if (step == tree_done) u.skip = 0;
        break;
    case 3:
        if (u.stock) step = uninstall_files(u, false);
        break;
    case 4:
        if (u.stock) code = tree_change(0x27u, "/yaffs2/content/dlc");
        if (code == P::s_state) code = P::s_ok; // packs in it
        break;
    case 5:
        if (u.stock) code = uninstall_record(u, "/yaffs2/layout.json", "\"opxy-layout/1\"");
        break;
    case 6:
        if (u.stock) code = uninstall_record(u, "/yaffs2/build.json", "\"opxy-kit-build/1\"");
        break;
    case 7: code = tree_change(0x25u, "/yaffs2/previous-os.ldr"); break;
    case 8: code = tree_change(0x25u, root_image_path); break;
    default:
#if !defined(XYF_UNINSTALL_REHEARSAL)
        if (u.stock && u.complete) code = tree_change(file_engine::remove_marker, "");
#endif
        return code == P::s_ok || code == P::s_not_found ? tree_done : tree_failed;
    }
    if (step == tree_failed || (code != P::s_ok && code != P::s_not_found)) return tree_failed;
    if (step == tree_done) ++u.at;
    return tree_more;
}
static void uninstall_step(UninstallJob& u) {
    if (uninstall_check_closed() && (u.step != un_checking || job_state != job_busy)) {
        if (u.step == un_looking) look_stop();
        return uninstall_fail(P::s_cancelled, "Check stopped");
    }
    switch (u.step) {
    case un_discard:
        if (cslot().copies.discard(u.io)) return;
        settle_begin();
        job_state = job_ended;
        u.step = un_failed;
        return;
    case un_root:
    case un_tmp: return uninstall_list(u);
    case un_check: {
        if (u.look && look_begin()) {
            u.step = un_looking;
            return;
        }
        u.look = false;
        job_state = job_ended;
        const U32 code = recovery_begin();
        if (code)
            return uninstall_fail(code, content_unfinished() ? "Finish or undo the switch first" :
                                                               "Can't check stock recovery");
        restore_short = 0;
        cslot().check_space = true;
        uninstall_stage(un_checking, "Checking stock recovery");
        return;
    }
    case un_looking: return uninstall_look(u);
    case un_checking:
        if (job_state == job_busy) return;
        if (uninstall_close_failed || !recovery_checked || cslot().job.stage != xc::st_done)
            return uninstall_fail(P::s_storage, "Stock recovery check failed");
        job_kind = uninstall_kind;
        job_state = job_busy;
        if (file_client::mount_ready(mounted) != P::s_ok) return uninstall_fail(P::s_storage, "Can't reopen storage");
        u.manager = true; // checking can save recovery files, even on an otherwise clean device
        if (recovery_os && recovery_content) look_doubted = false;
        return uninstall_found(u, recovery_os != 0, recovery_content != 0);
    case un_source: {
        if (u.look && !u.preview) { // a client's start took this look over: the whole check first
            u.look = false;
            u.step = un_check;
            return;
        }
        u.stock = u.from < uninstall_previous;
        if (u.stock) uninstall_name(u, "", "OP-XY 1.2.1");
        else if (!uninstall_previous_entry(u)) return uninstall_next_source(u, false);
        for (U32 i = 0; u.stock && i != 32; ++i) u.sha[i] = stock_os_sha256[i];
        if (u.look) {
            xyf::managed_asset::File file;
            const int missing = u.stock ? 0 : u.io.stat_asset(uninstall_sources[u.from], file);
            if (missing < 0) return uninstall_fail(P::s_storage, "Can't read OS file");
            const bool good =
                u.stock || (!missing && file.size && file.size <= image_capacity && (!u.bytes || file.size == u.bytes));
            if (!good) return uninstall_next_source(u, !missing);
            uninstall_offer(u, u.from + 1);
            job_state = job_ended;
            u.step = un_idle;
            return;
        }
        u.fd = u.io.open(uninstall_sources[u.from], false);
        if (u.fd < 0 && u.fd != -2) return uninstall_fail(P::s_storage, "Can't read OS file");
        if (u.fd < 0) return uninstall_next_source(u, false);
        u.crc = 0;
        u.bytes = u.stock ? stock_os_bytes : image_capacity; // the previous image: as many bytes as it has, up to it
        put_hash().reset();
        uninstall_stage(un_read, named(u, "Checking "));
        return;
    }
    case un_read:
    case un_root_read:
    case un_back: {
        const bool source = u.step == un_read;
        const uint8_t* piece;
        const int got = u.io.read_on(u.fd, piece);
        if (got < 0)
            return u.io.lost() ? uninstall_fail(P::s_link, "Lost storage link reading OS") :
                                 uninstall_fail(P::s_storage, "Can't read OS file");
        const U32 n = U32(got);
        bool match = n <= u.bytes - u.at;
        if (match && source) {
            xyf::bytes::copy(staged + u.at, piece, n);
            put_hash().update(piece, n);
            u.crc = xyf::crc::update(u.crc, piece, n);
        } else if (match) {
            for (U32 i = 0; match && i < n; ++i) match = piece[i] == staged[u.at + i];
        }
        if (match && n) {
            u.at += n;
            return;
        }
        if (source && !u.stock) u.bytes = u.at; // the previous image, all of it: its hash says if it is
        match = match && u.at == u.bytes;
        if (!uninstall_close()) return uninstall_fail(P::s_storage, "Can't close OS file");
        if (source) {
            xyf_core::hash::Digest d;
            const bool same = put_hash().finish(d) && match && sha_equal(d.bytes, u.sha);
            if (!same) return uninstall_next_source(u, true); // the next copy (a library entry's too)
            for (U32 i = 0; i < 32; ++i) put_sha[i] = d.bytes[i];
            if (validate_image(u.bytes, true, u.stock ? nullptr : u.sha)) return uninstall_next_source(u, true);
            const U32 target = u.from + 1;
            if (u.preview) {
                uninstall_offer(u, target);
                job_state = job_ended;
                u.step = un_idle;
                return;
            }
            if (u.token && (target != choice.target || U32(u.complete) != choice.content || U32(u.os) != choice.os ||
                            !sha_equal(u.sha, choice.sha) || !xt::same(u.name, choice.label)))
                return uninstall_reoffer(u, target, P::s_refused, "Restore changed; check again");
            uninstall_stage(un_restore, named(u, "Restoring ", " content"));
        } else if (u.step == un_root_read) {
            uninstall_stage(match ? un_close : un_make, match ? "Preparing boot writer" : named(u, "Restoring "));
        } else {
            if (!match) return uninstall_fail(P::s_sha, "Root OS verification failed");
            uninstall_stage(un_publish, named(u, "Publishing "));
        }
        return;
    }
    case un_restore: return uninstall_restore(u);
    case un_switching:
        if (job_state == job_busy) return;
        if (uninstall_close_failed) return uninstall_fail(P::s_storage, "Storage close failed");
        if (cslot().job.code == P::s_too_large) return uninstall_fail(P::s_too_large, space_detail(u));
        if (cslot().job.stage != xc::st_done)
            return uninstall_fail(P::s_storage, named(u, "", " content: restore failed"));
        job_kind = uninstall_kind;
        job_state = job_busy;
        if (!u.stock) return uninstall_stage(un_workspace, named(u, "Restoring ", " workspace"));
        u.step = un_tidy;
        return;
    case un_tidy: {
        job_state = job_ended;
        const U32 code = adopt_begin(u.stock_id, adopt_uninstall_tidy);
        if (code) return uninstall_fail(code, named(u, "Can't check ", " content"));
        uninstall_stage(un_tidying, named(u, "Checking ", " content"));
        return;
    }
    case un_tidying:
        if (job_state == job_busy) return;
        if (uninstall_close_failed) return uninstall_fail(P::s_storage, "Storage close failed");
        if (aslot().error)
            return uninstall_fail(aslot().code ? aslot().code : U32(P::s_storage),
                                  named(u, "", " content: check failed"));
        job_kind = uninstall_kind;
        job_state = job_busy;
        uninstall_stage(un_workspace, named(u, "Restoring ", " workspace"));
        return;
    case un_workspace: { // restore u.from's workspace if workspace-state.json exists (even if workspaces is off)
        const char* target = uninstall_workspace_id(u);
        job_state = job_ended;
        // The owner's mods first, should a test's still be in their place: xy-forever/, which holds them, goes next
        U32 code = u.own_mods ? U32(P::s_not_found) : xy_forever::usb_menu::test_mods_swap(false);
        u.own_mods = true;
        if (code == P::s_not_found) code = workspace_begin(target, true);
        if (code) return uninstall_fail(code, named(u, "Can't restore ", " workspace"));
        u.step = un_workspacing;
        return;
    }
    case un_workspacing:
        if (job_state == job_busy) return;
        if (uninstall_close_failed) return uninstall_fail(P::s_storage, "Storage close failed");
        if (wslot().error)
            return uninstall_fail(wslot().code ? wslot().code : U32(P::s_storage),
                                  named(u, "", " workspace: restore failed"));
        job_kind = uninstall_kind;
        job_state = job_busy;
        if (wslot().mods) {
            u.step = un_workspace;
            return;
        }
        uninstall_stage(un_root_check, named(u, "Checking os.ldr for "));
        return;
    case un_root_check:
        if (!u.root_image) {
            u.step = un_make;
            return;
        }
        if (!a_serving() || file_client::mount_ready(mounted) != P::s_ok ||
            (u.fd = u.io.open(root_image_path, false)) < 0)
            return uninstall_fail(P::s_storage, "Can't open root OS file");
        u.step = un_root_read;
        return;
    case un_make: {
        file_engine::upload_name(slot().uninstall.upload, u.bytes, u.crc);
        U32 code = enter_writes();
        if (!code) code = file_client::mount_ready(mounted);
        if (code) return uninstall_fail(code, "Can't open storage for writes");
        if (file_client::make_folders(slot().uninstall.upload, mounted) != P::s_ok ||
            u.io.unlink(slot().uninstall.upload) < 0 || (u.fd = u.io.open(slot().uninstall.upload, true)) < 0)
            return uninstall_fail(P::s_storage, "Can't create temporary OS");
        u.manager = true;
        uninstall_stage(un_copy, named(u, "Restoring "));
        return;
    }
    case un_copy: {
        if (u.at < u.bytes) {
            const U32 n = u.bytes - u.at > file_client::piece_max ? file_client::piece_max : u.bytes - u.at;
            if (u.io.write(u.fd, staged + u.at, n) != int(n))
                return uninstall_fail(P::s_storage, "Root OS write failed");
            u.at += n;
            return;
        }
        if (!uninstall_close() || (u.fd = u.io.open(slot().uninstall.upload, false)) < 0)
            return uninstall_fail(P::s_storage, "Can't verify restored OS");
        uninstall_stage(un_back, named(u, "Verifying "));
        return;
    }
    case un_publish:
        if (u.io.rename(slot().uninstall.upload, root_image_path, true) < 0)
            return uninstall_fail(P::s_storage, "Can't publish root OS file");
        u.step = un_close;
        return;
    case un_close:
        if (!uninstall_version(u)) return uninstall_fail(P::s_storage, "Can't restore firmware.version");
        // Close the filesystem before entering install mode. Keep the library until read-back.
        settle_begin();
        put_hash().reset();
        uninstall_stage(un_hash_stage, named(u, "Checking staged "));
        return;
    case un_hash_stage: {
        if (closing) return;
        if (uninstall_close_failed || mounted == file_client::mounted_stale)
            return uninstall_fail(P::s_storage, "Storage close failed");
        xyf_core::hash::Digest d;
        if (u.at < u.bytes) {
            const U32 n = u.bytes - u.at < 8192 ? u.bytes - u.at : 8192;
            put_hash().update(staged + u.at, n);
            u.at += n;
            return;
        }
        if (!put_hash().finish(d) || !sha_equal(d.bytes, u.sha))
            return uninstall_fail(P::s_sha, "Staged OS verification failed");
        uninstall_stage(un_flash, named(u, "Installing "));
        return;
    }
    case un_flash: {
#if defined(XYF_UNINSTALL_REHEARSAL)
        uninstall_rehearsal();
#else
        result.put_received = result.put_size = put_expected = u.bytes;
        result.put_crc = u.crc;
        result.put_ok = 1;
        const U32 code = write_staged(u.sha, 32, true, u.stock ? nullptr : u.sha);
        if (code || result.install_written != u.bytes || !result.verify_partition ||
            result.verify_sectors != u.bytes / 512 + 1)
            return must_repeat() ?
                       uninstall_fail(must_repeat(), again_text(true)) :
                       uninstall_fail(code ? code : U32(P::s_install), named(u, "", ": boot partition check failed"));
#endif
        u.os_written = true;
        // The stock writer switches partitions; reopen the user filesystem afterwards.
        mounted = 0;
        if (!a_serving()) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
        u.removed = 0;
        uninstall_stage(un_fat_remove, "Removing XY Forever files");
        return;
    }
    case un_fat_remove: { // remove /fat32/xy-forever/workspaces/ (and /fat32/xy-forever/ if empty) first
        if (u.at == 0) {
            if (!storage_server::workspace_rmdir_allowed(xw::parked_root)) {
                u.at = 3;
            } else {
                const U32 ready = file_client::mount_ready(mounted);
                if (ready == P::s_link) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
                if (ready != P::s_ok) {
                    u.at = 3;
                } else {
                    uint8_t record[file_client::record_bytes];
                    const file_client::Reply st = file_client::stat(xw::parked_root, record);
                    if (st.outcome) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
                    if (st.value == 0) {
                        uninstall_tree(xw::parked_root);
                        u.at = 1;
                        return;
                    }
                    u.at = 2;
                }
            }
        }
        if (u.at == 1) {
            const U32 step = tree_step(slot().uninstall.tree, files, true, &u.removed);
            if (step == tree_failed) return uninstall_fail(P::s_storage, named(u, "", " written; cleanup failed"));
            if (step == tree_done) u.at = 2;
            return;
        }
        if (u.at == 2) {
            uint8_t record[file_client::record_bytes];
            const file_client::Reply st = file_client::stat(xw::fat_root, record);
            if (st.outcome) return uninstall_fail(P::s_link, named(u, "", " written; link lost"));
            if (st.value == 0 && storage_server::workspace_rmdir_allowed(xw::fat_root))
                tree_change(0x27u, xw::fat_root); // rmdir if empty; ignore non-empty
            u.at = 3;
        }
        uninstall_tree(xa::root);
        walk_begin(slot().uninstall.walk, xa::root);
        if (u.manager) {
            u.step = un_count;
        } else uninstall_stage(un_leftovers, u.detail);
        return;
    }
    case un_count: { // the files listed first, for the count (a list that fails: removed without one)
        const U32 step = walk_step(slot().uninstall.walk, files, 0, true);
        if (step == tree_more) return;
        slot().uninstall.walk.files = step == tree_failed ? 0 : slot().uninstall.walk.files + u.removed;
        u.step = un_remove;
        return;
    }
    case un_remove: {
        const U32 step = tree_step(slot().uninstall.tree, files, true, &u.removed);
        if (step == tree_failed) return uninstall_fail(P::s_storage, named(u, "", " written; cleanup failed"));
        if (step == tree_done) uninstall_stage(un_leftovers, u.detail);
        return;
    }
    case un_leftovers: {
        const U32 step = uninstall_leftovers(u);
        if (step == tree_failed) return uninstall_fail(P::s_storage, named(u, "", " written; cleanup failed"));
        if (step == tree_more) return;
        settle_quiet = 1;
        settle_begin();
        uninstall_stage(un_sync, "Saving the system drive");
        return;
    }
    case un_sync:
        if (closing) return;
        if (uninstall_close_failed || mounted == file_client::mounted_stale)
            return uninstall_fail(P::s_storage, named(u, "", " written; close failed"));
        u.ended = now();
        uninstall_stage(un_done, named(u, "Restarting into "));
        return;
    default: return;
    }
}
bool uninstall_turn() {
    auto& u = uninstall_job;
    if (!uninstall_active()) return false;
    if (u.step == un_done) {
        if (now() - u.ended < 3000u) return false; // the host can read the final job result
        u.step = un_idle; // no repeated restart on a lost link
        job_state = job_ended;
#if defined(XYF_UNINSTALL_REHEARSAL)
        menu_log_restart("restart: uninstall rehearsal", "to the menu"); // the next boot's log carries this one's
#endif
        return true;
    }
    const U32 start = now();
    do {
        const auto previous = u.step;
        const bool content = content_waited(u);
        if (!job_waited(u)) ++u.steps; // (a wait is no progress of its own)
        uninstall_step(u);
        if (content && previous != u.step) u.steps += cslot().job.steps;
        if (previous != u.step || job_waited(u) || closing) break;
    } while (now() - start < job_slice_ms);
    return false;
}
}
