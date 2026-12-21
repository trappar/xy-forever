// The busy rule (protocol/v1.json, rule busy) from the product source: storage_held and busy_refuses, each state the
// OP-XY can be busy in, every request type. A request whose while_busy answers is never asked (home_receive_chunk);
// every other one answers busy in each state, but a package session's own and the start-up check's reads and boots.
// The states the simulator holds as they run (a hash, an uninstall, a job, a package session, a boot):
// tests/test_sim_busy_rule.py.
#include "doctest.h"
#include "usb/usb_proto.hpp"
#include <vector>

namespace {
using U32 = uint32_t;
namespace P = xyf::usbp;
U32 ticks, package_active, package_ms, package_file, recovery_pending, closing, writes_due, mounted, collecting;
U32 hash_active, pack_import_active, pack_taking;
bool rehearsing, job, uninstalling, saving_startup, mtp, kept_out, link_busy, content_left;
U32 now() { return ticks; }
void stop_idle_gc() { collecting = 0; }
bool rehearsal_active() { return rehearsing; }
bool job_running() { return job || collecting; }
bool uninstall_active() { return uninstalling; }
bool startup_busy() { return saving_startup; }
bool mtp_busy() { return mtp; }
bool content_holds() { return content_left; }
namespace file_client {
const U32 mounted_stale = 2;
bool left_out() { return kept_out; }
}
namespace menu_link {
bool usb_idle() { return !link_busy; }
}
#define XYF_AND_NOT_MTP_ONLY &&!mtp_busy()
#define XYF_OR_MTP_ONLY || mtp_busy()
#include "busy_rule.inc"
#undef XYF_AND_NOT_MTP_ONLY
#undef XYF_OR_MTP_ONLY

void idle() {
    package_active = recovery_pending = closing = writes_due = mounted = collecting = 0;
    hash_active = pack_import_active = pack_taking = 0;
    rehearsing = job = uninstalling = saving_startup = mtp = kept_out = link_busy = content_left = false;
}
// The request types the busy rule is asked about: every one but those answered whatever the OP-XY is busy with.
std::vector<U32> refused_types() {
    std::vector<U32> out;
    for (U32 t = 1; t < 0x80; ++t)
        if (!P::answers_while_busy(t, nullptr, 0)) out.push_back(t);
    return out;
}
bool reads(U32 t) { return t == P::t_read_file || t == P::t_hash_file || t == P::t_read_stream || t == P::t_list_dir; }
bool boots(U32 t) { return t == P::t_reboot || t == P::t_continue || t == P::t_library_boot; }
}

TEST_CASE("busy rule: idle, nothing is refused; the idle collection gives way") {
    idle();
    for (U32 t : refused_types()) CHECK_FALSE(busy_refuses(t, false));
    collecting = 1;
    CHECK_FALSE(busy_refuses(P::t_settings_set, true));
    CHECK(collecting == 0);
}

TEST_CASE("busy rule: every busy state refuses every request the rule asks about") {
    struct State {
        const char* name;
        void (*enter)();
        bool takes_later; // a request saved later is taken
    };
    const State states[] = {
        {"a file hash", [] { hash_active = 1; }, false},
        {"an uninstall", [] { uninstalling = job = true; }, false},
        {"a pack import", [] { pack_import_active = 1; }, false},
        {"a pack take-over", [] { pack_taking = 1; }, false},
        {"a startup firmware being saved", [] { saving_startup = true; }, true},
        {"a job", [] { job = true; }, true},
        {"the write window closing", [] { closing = 1; }, true},
        {"an MTP operation", [] { mtp = true; }, true},
        {"the A-stage rehearsal", [] { rehearsing = true; }, false},
        {"the Content page's change left out on A", [] { content_left = true; }, true},
    };
    for (const State& s : states) {
        idle();
        s.enter();
        for (U32 t : refused_types()) {
            CAPTURE(s.name);
            CAPTURE(t);
            CHECK(busy_refuses(t, false));
            CHECK(busy_refuses(t, true) == !s.takes_later);
        }
    }
    idle();
    recovery_pending = 1; // and before the start-up check
    for (U32 t : refused_types()) CHECK_FALSE(busy_refuses(t, true));
    // Requests the rule never asks about: menu.converge's report and the rehearsal's status and stop.
    uint8_t converge[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    CHECK(P::answers_while_busy(P::t_menu_converge, converge, sizeof(converge)));
    converge[4] = 1;
    CHECK_FALSE(P::answers_while_busy(P::t_menu_converge, converge, sizeof(converge)));
    CHECK_FALSE(P::answers_while_busy(P::t_menu_converge, converge, 4));
    uint8_t rehearsal[8] = {1, 0, 0, 0, 2, 0, 0, 0};
    CHECK(P::answers_while_busy(P::t_a_rehearsal, rehearsal, sizeof(rehearsal)));
    rehearsal[4] = 0;
    CHECK_FALSE(P::answers_while_busy(P::t_a_rehearsal, rehearsal, sizeof(rehearsal)));
}

TEST_CASE("busy rule: what is saved later: settings.set, config.set, config.startup without prepare") {
    for (U32 t = 1; t < 0x80; ++t) {
        CAPTURE(t);
        CHECK(P::saved_later(t, nullptr, 0) == (t == P::t_settings_set || t == P::t_config_set));
    }
    uint8_t pick[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    CHECK(P::saved_later(P::t_startup, pick, sizeof(pick)));
    pick[4] = 1; // prepare: its content now
    CHECK_FALSE(P::saved_later(P::t_startup, pick, sizeof(pick)));
    CHECK_FALSE(P::saved_later(P::t_startup, pick, 4));
}

TEST_CASE("busy rule: a package session lets its own requests through, and only those") {
    idle();
    package_active = 1;
    job = true; // a package session is a job (job_running)
    ticks = 500;
    for (U32 t : refused_types()) {
        CAPTURE(t);
        package_ms = package_file = 0;
        CHECK(busy_refuses(t, false) == !P::in_package(t));
        CHECK((package_ms == 500 && package_file == 1) == P::in_package(t)); // its own request renews it
    }
    hash_active = 1; // a hash of the session's runs: nothing else, the session's own neither
    for (U32 t : refused_types()) CHECK(busy_refuses(t, false));
}

TEST_CASE("busy rule: before the start-up check, its reads and (nothing written) the boots") {
    idle();
    recovery_pending = 1;
    for (U32 t : refused_types()) {
        CAPTURE(t);
        CHECK(busy_refuses(t, false) == !(reads(t) || boots(t)));
    }
    writes_due = 1;
    for (U32 t : refused_types()) CHECK(busy_refuses(t, false) == !reads(t));
    writes_due = 0;
    job = true; // the check waits for a job: then it is busy as any job
    for (U32 t : refused_types()) CHECK(busy_refuses(t, false));
}
