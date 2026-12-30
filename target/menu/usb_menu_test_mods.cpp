// XY Forever USB service (usb_menu.hpp): the mods of a build tried once (xyf dev), swapped for the owner's.
#include "menu/usb_menu_rename_job.hpp"
#include "menu/usb_menu_files.hpp"
#include "content/open_xy_crash.hpp"
namespace usb_service {
namespace om = xyf::open_xy;
// Open-XY has one folder for its mods, their settings and what it knows of them. The one start of xyf dev's build gets a
// folder of its own in its place, whole, by renames on one volume (docs/architecture/boot/dev-mods.md):
//   open-xy            what the OS that starts next reads
//   open-xy-own        the owner's: there only while the test's set is in, or a swap was cut
//   open-xy-test       the test's, as xyf sent it; after a test as it was left, so xyf sends only what changed
// Which of them are there says how far a swap got, so there is no record of it and every step can run again. The folders
// share one thing: state.json's numbers, by which projects name a mod. The test starts from the owner's file, which then
// comes back as it was, with the numbers of the mods it had none for (om::own_state).
enum ModsSwap : U32 {
    tm_look = 0,
    tm_merge,
    tm_merged,
    tm_aside,
    tm_park_test,
    tm_forget,
    tm_home,
    tm_park_own,
    tm_carry,
    tm_carried,
    tm_in
};
static const char* const state_names[3] = {"/state.json", "/state.previous.json", "/state.damaged.json"};
// Two files as read, then the text made of them.
const U32 tm_work = XYF_JOB_REGION_BEGIN + job_slot_bytes + content_slot_bytes + 0x20000u, tm_file = om::max_settings,
          tm_out = 2u * tm_file;
static_assert(tm_work + 2u * tm_file + tm_out < job_work_end, "the swap's texts fit in the job region");
static uint8_t* tm_text(U32 i) { return XYF_PTR(uint8_t*, tm_work + i * tm_file); }

// folder's state file which into text: its bytes. 0: none, or empty; tm_large: more than Open-XY reads.
const U32 tm_large = ~0u;
static U32 tm_read(ContentIo& io, const char* folder, U32 which, uint8_t* text) {
    char path[file_engine::max_path];
    uint32_t bytes = 0;
    if (io.link || !join(path, folder, state_names[which])) return 0;
    const U32 code = file_client::read_file(path, 0, false, text, tm_file, bytes, mounted);
    if (code == P::s_ok) return bytes;
    if (code == P::s_too_large) return tm_large;
    if (code != P::s_not_found) io.link = 1; // unread: not the same as none
    return 0;
}
static bool tm_drop(ContentIo& io, const char* folder, U32 which) {
    char path[file_engine::max_path];
    return join(path, folder, state_names[which]) && io.unlink(path) >= 0;
}
static int tm_put(RenameSlot& w, const char* folder, U32 which, const uint8_t* text) {
    char path[file_engine::max_path];
    if (!join(path, folder, state_names[which])) return -1;
    return xyf::records::replace(w.put, w.io, path, text, w.length);
}

static volatile U32 tm_away XYF_DATA = 0; // (crash_moved)
int test_mods_step(RenameSlot& w) {
    ContentIo& io = w.io;
    const auto next = [&w](U32 step) {
        w.at = step;
        w.which = 0;
        return 0;
    };
    switch (w.at) {
    case tm_look: {
        const int own = there(io, om::own_folder);
        return own < 0 ? -1 : next(own ? tm_park_own : tm_merge);
    }
    // The owner's set back.
    case tm_merge: {
        const U32 n = tm_read(io, om::folder, 0, tm_text(0));
        U32 m = tm_read(io, om::own_folder, 0, tm_text(1));
        if (!m) m = tm_read(io, om::own_folder, 1, tm_text(1)); // the copy left of it: what Open-XY goes on from
        if (io.link) return -1;
        if (n == tm_large || m == tm_large) return next(tm_aside);
        w.length = om::own_state(reinterpret_cast<char*>(tm_text(0)), n, reinterpret_cast<char*>(tm_text(1)), m,
                                 reinterpret_cast<char*>(tm_text(2)), tm_out);
        return next(w.length ? tm_merged : tm_aside);
    }
    case tm_merged: {
        const int r = tm_put(w, om::own_folder, 0, tm_text(2));
        return !r || io.link ? r : next(tm_aside); // not written (no room): the owner's stays as it is, and starts
    }
    case tm_aside: { // both there: something else made open-xy anew during a swap; the later one is kept
        const int live = there(io, om::folder), test = live ? 1 : there(io, om::test_folder);
        if (live < 0 || test < 0) return -1;
        if (live) return next(tm_forget);
        char gone[file_engine::max_path];
        if (!test) {
            if (io.mkdir(job_tmp) || gone_path(gone) != P::s_ok || io.rename(om::test_folder, gone)) return -1;
            cleanup_later();
        }
        return next(tm_park_test);
    }
    case tm_park_test: return io.rename(om::folder, om::test_folder) ? -1 : next(tm_forget);
    case tm_forget: // what the test knew of its mods is of that start alone
        if (!tm_drop(io, om::test_folder, w.which)) return -1;
        return ++w.which == 3 ? next(tm_home) : 0;
    case tm_home:
        if (io.rename(om::own_folder, om::folder)) return -1;
        om::crash_moved(om::own_folder, om::folder, tm_away);
        return next(tm_park_own);
    // The test's in its place.
    case tm_park_own: {
        if (w.work != rw_test_mods) return 1;
        const int test = there(io, om::test_folder), live = there(io, om::folder);
        if (test < 0 || live < 0) return -1;
        if (test) return 1;
        if (live ? io.mkdir(om::own_folder) : io.rename(om::folder, om::own_folder)) return -1;
        om::crash_moved(om::folder, om::own_folder, tm_away);
        return next(tm_carry);
    }
    case tm_carry:
        if (w.which == 3) return next(tm_in);
        w.length = tm_read(io, om::own_folder, w.which, tm_text(0));
        if (io.link) return -1;
        if (w.length && w.length != tm_large) w.at = tm_carried;
        else if (tm_drop(io, om::test_folder, w.which)) ++w.which;
        else return -1;
        return 0;
    case tm_carried: {
        const int r = tm_put(w, om::test_folder, w.which, tm_text(0));
        if (r > 0) {
            ++w.which;
            w.at = tm_carry;
        }
        return r > 0 ? 0 : r;
    }
    case tm_in: return io.rename(om::test_folder, om::folder) ? -1 : 1;
    default: return -1;
    }
}

// Due at the menu's start, before anything reads or changes the mods, and once a test started from this menu ended in it.
static volatile U32 tm_due XYF_DATA = 1;
static bool tm_ready() {
    return !job_running() && !closing && a_serving() && file_client::mount_ready(mounted) == P::s_ok;
}
static int tm_folder(const char* path) { // as there, for a caller without a job
    ContentIo io = {};
    return there(io, path);
}
void test_mods_turn() {
    if (!tm_due || (!recovery_pending && xy_forever::mods_io::converging())) return; // its boot still comes
    if (!tm_ready()) return;
    if (tm_folder(om::own_folder) || rename_begin(rw_own_mods) == P::s_ok) tm_due = 0; // (unread: the next boot tries)
}
bool test_mods_wait() { return tm_due != 0; }
}
namespace xy_forever { namespace usb_menu {
using namespace usb_service;
bool test_mods_in() { return tm_ready() && !tm_folder(om::own_folder); }
uint32_t test_mods_swap(bool test) {
    stop_idle_gc();
    if (job_running() || closing) return P::s_busy;
    if (!tm_ready()) return P::s_link;
    const int own = tm_folder(om::own_folder);
    const int sent = own && test ? tm_folder(om::test_folder) : 1;
    if (own < 0 || sent < 0) return P::s_link;
    if (own && sent) return P::s_not_found;
    if (test) tm_due = 1; // should it not start after all
    return rename_begin(test ? rw_test_mods : rw_own_mods);
}
}}
