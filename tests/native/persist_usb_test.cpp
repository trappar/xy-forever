// The USB dispatcher, package.session and persistence guards from the product source.
// Test doubles provide the clock, transport, menu progress and the results of completed jobs.
// The content job and crash boundaries run separately in xyf_content_test.cpp and converge_test.cpp.
#include "doctest.h"
#include "hash.hpp"
#include "usb_proto.hpp"
#include "xyf_catalog.hpp"
#include "xyf_converge.hpp"
#include "xyf_mods_switch.hpp"
#include "xyf_settings.hpp"
#include <cstring>
#include <string>

namespace {
using U32 = uint32_t;
namespace P = xyf::usbp;
namespace xg = xyf::config;
namespace xc = xyf::converge;
namespace xs = xyf::settings;
constexpr U32 s_ok = P::s_ok;
U32 ticks, reply, reply_state, package_active, package_closed, package_ms, boot_sweep, job_usb;
U32 storage_used, writes_due, writes_ms, mounted;
U32 enter_writes() { return s_ok; }
namespace file_client {
U32 mount_ready(U32&) { return s_ok; }
}
uint8_t package_token[32], files[128];
struct {
    U32 last_status;
} result;
bool recovery_pending, closing;
U32 now() { return ticks; }
bool uploading() { return false; }
bool a_serving() { return true; }
bool job_running() { return package_active; }
bool page_busy() { return job_running(); }
void stop_idle_gc() {}
void settle_begin() {}
void settle_writes() {}
void status_only(U32, U32, U32 code) { reply = code; }
void send(U32, U32, const uint8_t* data, U32 n) {
    REQUIRE(n >= 16);
    reply = P::get32(data);
    reply_state = P::get32(data + 8);
}
namespace menu_link {
bool usb_link_up() { return true; }
}
namespace xyf_boot {
xyf::catalog::Catalog entries{};
const xyf::catalog::Catalog* catalog() { return &entries; }
}
std::string fingerprint;
struct MetadataWork {
    uint8_t raw[256];
} work;
namespace config_io {
const std::string saved =
    R"({"schema":"xy-forever.config","schema_version":1,"desired":{"base":"xyf-keep-a",)"
    R"("profile":"","generation":"","memory":"standard","unverified":false,"mods":[]},"built":null})"
    "\n";
U32 read(U32, uint8_t* data, U32& bytes, U32) {
    bytes = U32(saved.size());
    std::memcpy(data, saved.data(), bytes);
    return s_ok;
}
}
namespace fc {
U32 read_file(const char* path, U32, bool, uint8_t* data, U32 room, U32& got, U32) {
    REQUIRE(std::string(path) == xc::mark_path);
    if (fingerprint.empty()) return P::s_not_found;
    REQUIRE(fingerprint.size() <= room);
    got = U32(fingerprint.size());
    std::memcpy(data, fingerprint.data(), got);
    return s_ok;
}
}
namespace usb_service {
struct JobView {
    U32 id, state;
};
void job_view(JobView& v) { v = {42, 2}; }
void plan_progress(U32, U32, const char*) {}
bool page_claim() { return page_busy(); }
U32 page_serving() { return s_ok; }
U32 page_mount() { return 0; }
bool content_unfinished() { return false; }
void* mods_metadata_work() { return &work; }
U32 mark_store(const char* text, U32 n) {
    fingerprint.assign(text, n);
    return s_ok;
}
bool settings_loaded = true, key_from_host = true;
U32 settings_due, settings_since;
xs::Record settings_record = {1, xs::power_always, xs::usb_serial, 0, xs::saver_5};
bool settings_load() { return settings_loaded; }
const xs::Record& settings() { return settings_record; }
}
namespace xy_forever { namespace mods_io {
enum { sv_idle, sv_check, sv_marking, sv_boot, sv_failed };
enum { why_apply, why_adopt, why_tidy, why_resume, why_persist };
struct {
    U32 stage, why, stay, failed, ask, job;
    char target[32], reason[80];
} sv;
struct {
    U32 flipped, stage, written, flips, config_scan;
} pick, ppick, io;
struct ConvergeView {
    U32 state, job;
    const char* reason;
};
void converge_begin(U32 why) {
    sv.why = why;
    sv.stage = sv_check;
}
U32 converge_once(const char*) { return P::s_unsupported; }
U32 moved(bool) { return 0; }
namespace m { // the progress screen (xyf_mods.hpp): mark() lights every dot before the boot
struct Progress {
    U32 complete;
};
void plan_complete(Progress& p) { p.complete = 1; }
}
m::Progress run;
}}
#define XYF_MODS_PAGE 1
#define XYF_OR_MTP_BUSY
#include "persist.inc"
#include "usb_service_package_session.ipp"
#undef XYF_OR_MTP_BUSY
#undef XYF_MODS_PAGE

U32 session(U32 action, uint8_t token) {
    uint8_t data[40] = {};
    P::put32(data, 1);
    P::put32(data + 4, action);
    std::memset(data + 8, token, 32);
    reply = ~0u;
    package_session(1, data, sizeof(data));
    return reply;
}
U32 request(uint8_t token, const char* id = "xyf-keep-a") {
    uint8_t data[72] = {};
    const U32 n = 9 + U32(std::strlen(id));
    REQUIRE(n + 32 <= sizeof(data));
    P::put32(data, 1);
    P::put32(data + 4, 3);
    std::memcpy(data + 8, id, n - 8);
    std::memset(data + n, token, 32);
    xyf_core::hash::Sha256 hash;
    xyf_core::hash::Digest digest;
    REQUIRE(hash.update(data, n + 32));
    REQUIRE(hash.finish(digest));
    std::memcpy(data + n, digest.bytes, 32);
    reply = ~0u;
    menu_converge(2, data, n + 32);
    return reply;
}

TEST_CASE("USB: save only the latest completed package once and verify the startup records") {
    namespace m = xy_forever::mods_io;
    auto& catalog = xyf_boot::entries;
    catalog.count = 2;
    catalog.default_index = 0;
    std::strcpy(catalog.items[0].id, "original");
    std::strcpy(catalog.items[1].id, "xyf-keep-a");
    catalog.items[1].flags = xyf::catalog::flag_content_missing;
    REQUIRE(request(1) == P::s_state);
    REQUIRE(session(0, 1) == s_ok);
    REQUIRE(session(2, 2) == P::s_state);
    ticks += 10001;
    package_turn();
    REQUIRE(request(1) == P::s_state);
    REQUIRE(session(0, 2) == s_ok);
    REQUIRE(session(2, 2) == s_ok);
    REQUIRE(session(0, 3) == s_ok);
    REQUIRE(request(2) == P::s_state);
    REQUIRE(session(2, 3) == s_ok);
    REQUIRE(request(2) == P::s_sha);
    for (U32 type : {P::t_file_write, P::t_delete_file, P::t_remove_dir, P::t_make_dir, P::t_rename_file,
                     P::t_copy_file, P::t_write_begin, P::t_write_data, P::t_write_end}) {
        REQUIRE_FALSE(serial_change_blocked(type));
        REQUIRE(request(3) == P::s_state);
        REQUIRE(session(0, 3) == s_ok);
        REQUIRE(session(2, 3) == s_ok);
    }
    REQUIRE(mtp_window() == s_ok);
    REQUIRE(request(3) == P::s_state);
    REQUIRE(session(0, 3) == s_ok);
    REQUIRE(session(2, 3) == s_ok);
    REQUIRE_FALSE(serial_change_blocked(P::t_list_dir));
    REQUIRE_FALSE(serial_change_blocked(P::t_hash_file));
    REQUIRE(request(3, "missing") == P::s_not_found);
    usb_service::settings_record.newer = 1;
    REQUIRE(request(3) == P::s_state);
    usb_service::settings_record.newer = 0;
    m::ppick.flips = 1;
    REQUIRE(request(3) == P::s_busy);
    m::ppick.written = 1;
    catalog.items[1].flags |= xyf::catalog::flag_invalid_record;
    REQUIRE(request(3) == P::s_state);
    catalog.items[1].flags = xyf::catalog::flag_content_missing;
    REQUIRE(m::sv.stage == m::sv_idle);
    REQUIRE(usb_service::settings_due == 0);
    REQUIRE(request(3) == s_ok);
    REQUIRE(reply_state == 1);
    REQUIRE(m::sv.why == m::why_persist);
    REQUIRE(std::string(m::sv.target) == "xyf-keep-a");
    REQUIRE(session(0, 4) == P::s_busy);
    REQUIRE(serial_change_blocked(P::t_write_begin));
    REQUIRE(serial_change_blocked(P::t_set_default));
    REQUIRE(mtp_window() == P::s_busy);
    REQUIRE(request(3) == P::s_state);

    // The content switch and config job have completed. Exercise the product mark,
    // its cold-start comparison, the end of the menu sequence and settings serialization.
    catalog.default_index = 1;
    catalog.items[1].flags = xyf::catalog::flag_usable;
    REQUIRE(m::mark() == 1);
    REQUIRE(m::sv.stage == m::sv_marking);
    CHECK(m::run.complete == 1);
    const U32 bytes = U32(config_io::saved.size());
    REQUIRE(m::startup_applied(work.raw, bytes));
    work.raw[0] ^= 1;
    REQUIRE_FALSE(m::startup_applied(work.raw, bytes));
    work.raw[0] ^= 1;
    catalog.default_index = 0;
    REQUIRE_FALSE(m::startup_applied(work.raw, bytes));
    catalog.default_index = 1;
    m::sv.stage = m::sv_boot;
    REQUIRE(m::stays());
    m::converge_done();
    REQUIRE(usb_service::settings_due == 1);
    char text[xs::max_text + 1];
    const U32 n = xs::format(text, xs::max_text, usb_service::settings());
    REQUIRE(n > 0);
    xs::Record loaded;
    xs::parse(text, n, loaded);
    CHECK(loaded.power_on == xs::power_play);
    CHECK(loaded.usb == xs::usb_serial);
    CHECK(loaded.confirm == 1);
    CHECK(loaded.saver == xs::saver_5);
    CHECK(request(3) == P::s_state);
    REQUIRE(session(0, 4) == s_ok);
    REQUIRE(session(2, 4) == s_ok);

    // STOP after the durable commit still leaves the boot decision with the user.
    usb_service::settings_due = 0;
    usb_service::settings_record.power_on = xs::power_always;
    REQUIRE(request(4) == s_ok);
    m::sv.stage = m::sv_boot;
    m::sv.stay = 1;
    m::converge_done();
    m::ConvergeView report;
    m::converge_report(report);
    CHECK(report.state == 2);
    CHECK(usb_service::settings_due == 0);
    CHECK(usb_service::settings().power_on == xs::power_always);
}
}
