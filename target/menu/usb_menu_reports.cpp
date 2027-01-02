// XY Forever USB service (usb_menu.hpp): STATE_GET, STORAGE_SPACE, PACKAGE_LIST; PACKAGE_SESSION; JOB_STATUS, JOB_CANCEL.
#include "menu/usb_menu_reports.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_menu_log.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_content.hpp"
#include "menu/usb_menu_workspace.hpp"
#include "menu/usb_menu_adopt.hpp"
#include "menu/usb_menu_adopt_content.hpp"
#include "menu/usb_menu_pack_plan.hpp"
#include "menu/usb_menu_uninstall.hpp"
#include "ui/battery.hpp"
#include "ui/tutorial.hpp"
namespace usb_service {
// Required package/state/space reports. Package hashes are streamed one IO per menu pass.
// The completed-job workspace is reusable; last job.status and MTP's slot remain intact.
struct PackageReport {
    ContentIo io;
    xyf::manifest::Manifest manifest;
    xyf::package_record::Workspace record;
    xyf_core::hash::Sha256 sha;
    U32 seq, area, outer, inner, stage, folder, valid, n, bytes, prefix_n, text_n, have_identity, single;
    int fd;
    char path[240], parent[240], id[256], name[256], text[980];
    uint8_t buffer[xyf_core::json::document_bytes], prefix[268], identity[32];
};
static_assert(sizeof(PackageReport) <= 0x10000u, "report workspace fits below the reserved MTP slot");
static PackageReport& report_slot() { return *XYF_PTR(PackageReport*, job_work_end - 0x10000u); }
static U32 stored_image(const char* id) {
    if (page_claim() || (false XYF_OR_MTP_BUSY) || file_client::left_out()) return P::s_busy;
    PackageReport& r = report_slot();
    xyf::store::Info info;
    uint32_t got = 0, crc = 0;
    if (!join(r.path, xc::firmware, id, "/manifest.json")) return P::s_not_found;
    U32 code = file_client::read_file(r.path, 0, false, r.buffer, sizeof(r.buffer), got, mounted);
    if (code != P::s_ok) return code;
    if (!xyf::package_record::info(reinterpret_cast<const char*>(r.buffer), got, r.record, info) ||
        !join(r.path, xc::firmware, id, "/os.ldr"))
        return P::s_not_found;
    code = file_client::read_crc(r.path, info.bytes, got, crc, mounted, true);
    if (code != P::s_ok) return code;
    return crc == info.crc32 ? P::s_ok : P::s_crc;
}
static void report_end(U32 code, bool more = true) {
    PackageReport& r = report_slot();
    if (r.fd >= 0 && !r.io.lost()) r.io.close(r.fd);
    r.fd = -1;
    uint8_t* p = files;
    P::put32(p, code);
    if (code == P::s_ok) {
        const U32 values[4] = {1, r.outer, r.inner, more ? 1u : 0u};
        for (U32 i = 0; i != 4; ++i) P::put32(p + 4 + 4 * i, values[i]);
        for (U32 i = 0; i != r.text_n; ++i) p[20 + i] = uint8_t(r.text[i]);
    }
    reporting = 0;
    result.last_status = code;
    send(P::t_package_list, uint8_t(r.seq), p, code == P::s_ok ? 20 + r.text_n : 4);
}
static bool report_field(PackageReport& r, const char* key, const char* value) {
    U32 need = 2;
    for (const char* p = key; *p; ++p) ++need;
    for (const char* p = value; *p; ++p) ++need;
    if (need > sizeof(r.text) - r.text_n) return false;
    for (; *key; ++key) r.text[r.text_n++] = *key;
    r.text[r.text_n++] = '=';
    for (; *value; ++value) r.text[r.text_n++] = *value;
    r.text[r.text_n++] = '\n';
    return true;
}
static void report_finish_item() {
    PackageReport& r = report_slot();
    char h[65];
    const char* type = "unknown";
    if (r.folder && (r.valid || r.manifest.type == xyf::manifest::type_companion)) {
        type = r.manifest.type == xyf::manifest::type_mod_base  ? "mod-base" :
               r.manifest.type == xyf::manifest::type_mod       ? "mod" :
               r.manifest.type == xyf::manifest::type_companion ? "companion" :
                                                                  "firmware";
    } else if (!r.folder) {
        xyf::manifest::Recognition found;
        xyf::manifest::recognise_file(r.name, r.bytes, r.prefix, r.prefix_n, found);
        type = found.kind == xyf::manifest::kind_official_tfw ? "tfw" :
               found.kind == xyf::manifest::kind_ldr_image    ? "firmware" :
               found.kind == xyf::manifest::kind_xyf_stage2   ? "stage2" :
               found.kind == xyf::manifest::kind_zip          ? "zip" :
                                                                "unknown";
    }
    r.text_n = 0;
    bool ok =
        report_field(r, "id", r.id) && report_field(r, "type", type) && report_field(r, "version", r.manifest.version);
    if (r.have_identity) xt::hex_text(h, r.identity, 32);
    else h[0] = 0;
    ok = ok && report_field(r, "identity", h);
    if (r.single) {
        ok = ok && report_field(r, "sha256", h);
    } else {
        xt::hex_text(h, r.manifest.sha256, 32);
        ok = ok && report_field(r, "sha256", h);
    }
    xt::hex_text(h, r.manifest.needs_os, 32);
    ok = ok && report_field(r, "needs_os", h) && report_field(r, "generation", r.manifest.generation) &&
         report_field(r, "profile", r.manifest.profile) && report_field(r, "valid", r.valid ? "1" : "0");
    report_end(ok ? P::s_ok : P::s_too_large);
}
void package_list(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length != 16                                        ? P::s_bad_request :
               P::get32(payload) > 1                               ? P::s_unsupported :
               P::get32(payload) != 1 || P::get32(payload + 4) > 1 ? P::s_bad_request :
                                                                     P::s_ok;
    if (!code && ((job_running() && !package_active) || reporting || closing || recovery_pending XYF_OR_MTP_BUSY))
        code = P::s_busy;
    if (!code && !a_serving()) code = P::s_link;
    if (!code) code = file_client::mount_ready(mounted);
    if (code) {
        status_only(P::t_package_list, seq, code);
        return;
    }
    PackageReport& r = report_slot();
    for (U32 i = 0; i != sizeof(r); ++i) reinterpret_cast<uint8_t*>(&r)[i] = 0;
    r.fd = -1;
    r.seq = seq;
    r.area = P::get32(payload + 4);
    r.outer = P::get32(payload + 8);
    r.inner = P::get32(payload + 12);
    reporting = 1;
}
static void report_step() {
    if (!reporting) return;
    PackageReport& r = report_slot();
    if (r.stage == 0) {
        static const char* const roots[2] = {"/yaffs2/xy-forever/inbox", firmware_root};
        uint32_t kind = 0;
        const int found = r.io.list_one(roots[r.area], r.outer, r.name, kind);
        if (found < 0) {
            report_end(r.io.lost() ? P::s_link : P::s_storage);
            return;
        }
        if (!found) {
            report_end(P::s_ok, false);
            return;
        }
        if (!xyf::manifest::valid_name(r.name)) {
            ++r.outer;
            return;
        }
        if (!join_name(r.parent, roots[r.area], r.name)) {
            report_end(P::s_too_large);
            return;
        }
        xj::copy(r.id, r.name);
        r.folder = kind == 1;
        r.single = !r.folder;
        ++r.outer;
        r.stage = r.folder ? 2 : 4;
        xj::copy(r.path, r.parent);
        return;
    }
    if (r.stage == 2) {
        if (!join(r.path, r.parent, "/manifest.json")) {
            report_end(P::s_too_large);
            return;
        }
        r.fd = r.io.open(r.path, false);
        if (r.fd == -2) {
            r.stage = 3;
            return;
        }
        if (r.fd < 0) {
            report_end(r.io.lost() ? P::s_link : P::s_storage);
            return;
        }
        r.n = 0;
        r.stage = 6;
        return;
    }
    if (r.stage == 6) {
        const U32 cap = xyf_core::json::document_bytes;
        uint8_t extra;
        const U32 want = cap - r.n < file_client::piece_max ? cap - r.n : file_client::piece_max;
        const int n = r.io.read(r.fd, want ? r.buffer + r.n : &extra, want ? want : 1);
        if (n < 0 || uint32_t(n) > want) {
            report_end(r.io.lost() ? P::s_link : P::s_too_large);
            return;
        }
        if (n) {
            r.n += uint32_t(n);
            return;
        }
        r.stage = 7;
        return;
    }
    if (r.stage == 7) {
        if (r.io.close(r.fd)) {
            r.fd = -1;
            report_end(P::s_storage);
            return;
        }
        r.fd = -1;
        r.valid =
            xyf::package_record::parse(reinterpret_cast<const char*>(r.buffer), r.n, r.record) == xyf_core::json::ok &&
            r.record.manifest.status == xyf::manifest::ok;
        const uint8_t* from = reinterpret_cast<const uint8_t*>(&r.record.manifest);
        for (U32 i = 0; i != sizeof(r.manifest); ++i) reinterpret_cast<uint8_t*>(&r.manifest)[i] = from[i];
        r.stage = 3;
        return;
    }
    if (r.stage == 3) {
        if (!join(r.path, r.parent, "/files.sha256")) {
            report_end(P::s_too_large);
            return;
        }
        r.fd = r.io.open(r.path, false);
        if (r.fd == -2) {
            r.single = 1;
            if (!join(r.path, r.parent, "/os.ldr")) {
                report_end(P::s_too_large);
                return;
            }
            r.stage = 4;
            return;
        }
        if (r.fd < 0) {
            report_end(r.io.lost() ? P::s_link : P::s_storage);
            return;
        }
        r.sha.reset();
        r.bytes = 0;
        r.stage = 5;
        return;
    }
    if (r.stage == 4) {
        r.fd = r.io.open(r.path, false);
        if (r.fd == -2 && r.folder) {
            r.valid = 0;
            report_finish_item();
            return;
        }
        if (r.fd < 0) {
            report_end(r.fd == -2 ? P::s_not_found : r.io.lost() ? P::s_link : P::s_storage);
            return;
        }
        r.sha.reset();
        r.bytes = 0;
        r.stage = 5;
        return;
    }
    if (r.stage == 5) {
        const uint8_t* bytes;
        const int n = r.io.read_keep(r.fd, r.sha, r.buffer, bytes);
        if (n < 0) {
            report_end(r.io.lost() ? P::s_link : P::s_storage);
            return;
        }
        if (n) {
            if (r.bytes > 0xffffffffu - uint32_t(n)) {
                report_end(P::s_too_large);
                return;
            }
            r.bytes += uint32_t(n);
            for (int i = 0; i != n && r.prefix_n < sizeof(r.prefix); ++i) r.prefix[r.prefix_n++] = bytes[i];
            return;
        }
        r.stage = 8;
        return;
    }
    if (r.io.close(r.fd)) {
        r.fd = -1;
        report_end(P::s_storage);
        return;
    }
    r.fd = -1;
    xyf_core::hash::Digest digest;
    r.sha.finish(digest);
    for (U32 i = 0; i != 32; ++i) r.identity[i] = digest.bytes[i];
    r.have_identity = 1;
    report_finish_item();
}
void report_turn() {
    if (reporting && package_active) package_ms = now(); // this owner is still reading a package
    const U32 began = now();
    do report_step();
    while (reporting && report_slot().stage == 5 && now() - began < job_slice_ms);
}
void state_get(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length != 12                                        ? P::s_bad_request :
               P::get32(payload) > 1                               ? P::s_unsupported :
               P::get32(payload) != 1 || P::get32(payload + 4) > 4 ? P::s_bad_request :
                                                                     P::s_ok;
    if (!code && P::get32(payload + 8) > 0x7fffffffu) code = P::s_range;
    if (!code && ((job_running() && !package_active) || reporting || closing || recovery_pending XYF_OR_MTP_BUSY))
        code = P::s_busy;
    if (!code && !a_serving()) code = P::s_link;
    if (code) {
        status_only(P::t_state_get, seq, code);
        return;
    }
    const U32 which = P::get32(payload + 4), offset = P::get32(payload + 8);
    uint32_t bytes = 0;
    // part 2 (the single legacy state file) is retired: not_found
    static const char* const paths[5] = {xyf::state_write::slot_a_path, xyf::state_write::slot_b_path, 0,
                                         xc::record_path, xj::path};
    code = paths[which] ? file_client::read_file(paths[which], offset, true, files + 20, 1004, bytes, mounted) :
                          U32(P::s_not_found);
    if (code == P::s_not_found && which >= 3)
        code = file_client::read_file(which == 3 ? xc::record_old : xj::old, offset, true, files + 20, 1004, bytes,
                                      mounted);
    P::put32(files, code);
    P::put32(files + 4, 1);
    P::put32(files + 8, which);
    P::put32(files + 12, offset);
    P::put32(files + 16, bytes == 1004 ? 1 : 0);
    result.last_status = code;
    send(P::t_state_get, seq, files, code ? 4 : 20 + bytes);
}
// Same unsigned product as the MTP responder; no target 64-bit runtime helper.
void storage_space_product(U32 a, U32 b, U32& hi, U32& lo) {
    const U32 al = a & 0xffffu, ah = a >> 16, bl = b & 0xffffu, bh = b >> 16;
    const U32 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    const U32 mid = (ll >> 16) + (lh & 0xffffu) + (hl & 0xffffu);
    lo = (ll & 0xffffu) | (mid << 16);
    hi = hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
}
// The battery's last reading (battery.hpp), from RAM: nothing is asked of the PSoC here.
void battery_get(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 code = length != 4 ? P::s_bad_request : P::get32(payload) != 1 ? P::s_unsupported : P::s_ok;
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_battery_get, seq, code);
        return;
    }
    const xyf::battery::State& s = xyf::battery::state;
    const U32 clock = xyf::clock::ms();
    const bool known = xyf::battery::known(s, clock);
    const U32 words[] = {
        code,       1,          known ? 1u : 0u,     s.percent, U32(s.current_ma), s.voltage_mv, U32(s.temperature_c),
        s.supplies, s.limit_ma, clock - s.battery_ms};
    uint8_t* const p = files;
    for (U32 i = 0; i != sizeof(words) / sizeof(words[0]); ++i) P::put32(p + 4 * i, known || i < 3 ? words[i] : 0u);
    send(P::t_battery_get, seq, p, sizeof(words));
}
// The tutorial (ui/tutorial.hpp): its end (action 1), one of its steps begun (2), a look (3), and how far it is.
void menu_tutorial(uint8_t seq, const uint8_t* payload, U32 length) {
    static const U32 version = 2;
    const bool whole = length == 12;
    const U32 action = whole ? P::get32(payload + 4) : 0, step = whole ? P::get32(payload + 8) : 0;
    const U32 code = length < 4 || (!whole && P::get32(payload) == version) ? P::s_bad_request :
                     P::get32(payload) != version                           ? P::s_unsupported :
                     action > 3 || step >= xyf::tutorial::steps             ? P::s_bad_request :
                                                                              P::s_ok;
    result.last_status = code;
    if (code != P::s_ok) return (void)status_only(P::t_menu_tutorial, seq, code);
    xyf::tutorial::Report r;
    key_ui::tutorial_asked(action, step, r);
    const U32 words[] = {code,     version, r.stage,   r.step,   r.page, r.line,
                         r.chosen, r.seen,  r.control, r.worked, r.uses, r.opened};
    uint8_t p[sizeof(words)];
    for (U32 i = 0; i != sizeof(words) / sizeof(words[0]); ++i) P::put32(p + 4 * i, words[i]);
    send(P::t_menu_tutorial, seq, p, sizeof(p));
}
// An optional second word names the storage, 0 system (/yaffs2), 1 user (/fat32); without it, system.
void storage_space(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 storage = length == 8 ? P::get32(payload + 4) : 0;
    U32 code = length != 4 && length != 8 ? P::s_bad_request :
               P::get32(payload) > 1      ? P::s_unsupported :
               P::get32(payload) != 1     ? P::s_bad_request :
               storage > 1                ? P::s_bad_request :
                                            P::s_ok;
    if (!code && ((job_running() && !package_active) || reporting || closing || recovery_pending XYF_OR_MTP_BUSY))
        code = P::s_busy;
    if (!code && !a_serving()) code = P::s_link;
    if (!code && menu_log_starting()) code = P::s_busy; // its startup write first
    if (!code) code = file_client::mount_ready(mounted);
    if (!code) {
        uint8_t record[file_client::space_bytes];
        const file_client::Reply r = file_client::statfs(storage ? "/fat32" : "/yaffs2", record);
        if (r.outcome) code = file_client::status(r.outcome);
        else if (r.value != 0) code = r.error == file_client::enoent ? P::s_not_found : P::s_storage;
        else if (!P::get32(record)) code = P::s_storage;
        else {
            U32 hi = 0, lo = 0;
            storage_space_product(P::get32(record), P::get32(record + 8), hi, lo);
            P::put32(files + 8, lo);
            P::put32(files + 12, hi);
        }
        // Successful stock queries retain an earlier YAFFS errno; only the return value decides success.
    }
    P::put32(files, code);
    P::put32(files + 4, 1);
    result.last_status = code;
    send(P::t_storage_space, seq, files, code ? 4 : 16);
}
// A host package transaction uses the existing file RPCs, uploads and rename commit.
// Hold the existing single-job exclusion while it stages/validates/collects references:
// MTP, content jobs, boots and the startup sweep cannot race its snapshot or commit.
// No new storage operation or on-disk journal. A lost host releases after 10 s; the
// next idle sweep removes pkg-* scratch folders, never anything published.
void package_turn() {
    if (package_active && hash_active) package_ms = now(); // a file.hash runs (a staged file's): in use
    if (package_active && now() - package_ms > 10000u && !uploading()) {
        package_active = 0;
        boot_sweep = 0;
        settle_begin();
    }
}
void package_session(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = P::s_ok;
    const U32 action = length == 40 ? P::get32(payload + 4) : ~0u;
    if (length != 40) code = P::s_bad_request;
    else if (P::get32(payload) != 1) code = P::s_unsupported;
    else if (action > 2) code = P::s_bad_request;
    else if (action == 0) {
        if (xy_forever::mods_io::converging()) {
            status_only(P::t_package_session, seq, P::s_busy);
            return;
        }
        stop_idle_gc();
        if (recovery_pending || job_running() || closing || uploading() XYF_OR_MTP_BUSY) code = P::s_busy;
        else if (!a_serving()) code = P::s_link;
        else {
            for (U32 i = 0; i != 32; ++i) package_token[i] = payload[8 + i];
            package_closed = 0;
            package_active = 1;
            package_ms = now();
            boot_sweep = 2;
            job_usb = 0;
        }
    } else if (!package_active || !sha_equal(package_token, payload + 8)) code = P::s_state;
    else if (action == 2) {
        if (uploading()) code = P::s_busy;
        else {
            package_active = 0;
            package_closed = 1;
            boot_sweep = 0;
            settle_begin();
        }
    }
    if (code == P::s_ok && package_active) package_ms = now();
    status_only(P::t_package_session, seq, code);
}
// JOB_STATUS: u32 job (0: the running or last). Reply: u32 status, then the job_status fields.
void job_status(uint8_t seq, const uint8_t* payload, U32 length) {
    if (package_active) {
        status_only(P::t_job_status, seq, P::s_busy);
        return;
    }
    const U32 want = length == 4 ? P::get32(payload) : 0;
    // a boot plan's pack step; by its id also once a later job (a startup choice's save) ran
    if (length == 4 && (pack_job_latest() || (want && want == pack_job.id))) return pack_job_status(seq, want);
    if (length == 4 && uninstall_owned()) return uninstall_status(seq, want);
    if (length == 4 && job_kind == 2) return config_status(seq, want);
    if (length == 4 && job_kind == 3) return adopt_status(seq, want);
    if (length == 4 && job_kind == 4) return workspace_status(seq, want);
    if (length == 4 && job_kind) return content_status(seq, want);
    uint8_t* p = files;
    const U32 code = length != 4 ? P::s_bad_request : P::s_not_found; // no job runs or ran
    P::put32(p, code);
    result.last_status = code;
    send(P::t_job_status, seq, p, 4);
}
// JOB_CANCEL: u32 job (0: the running one). Reply: u32 status, u32 debris (0). A running job is
// repaired, not cancelled: s_state; no job: s_not_found.
void job_cancel(uint8_t seq, const uint8_t* payload, U32 length) {
    if (package_active) {
        status_only(P::t_job_cancel, seq, P::s_state);
        return;
    }
    const U32 want = length == 4 ? P::get32(payload) : 0;
    JobView v;
    job_view(v);
    const U32 code = length != 4 ? P::s_bad_request : !job_kind || (want && want != v.id) ? P::s_not_found : P::s_state;
    uint8_t p[8];
    P::put32(p, code);
    P::put32(p + 4, 0);
    result.last_status = code;
    send(P::t_job_cancel, seq, p, 8);
}
}
uint32_t xy_forever::usb_menu::image_check(const char* id) { return usb_service::stored_image(id); }
