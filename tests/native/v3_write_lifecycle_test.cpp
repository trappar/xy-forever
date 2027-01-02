// target/boot/cold_storage.cpp, storage_server.cpp: the device's write-window lifecycle functions (cut at build time:
// tests/native/extract.py) against fault-injected YAFFS calls. Only the Blackfin memory barrier is replaced; this
// validates control flow, not the stock implementation or physical storage.
#include "doctest.h"
#include "platform/hw.hpp"
#include <cstdint>
#include <map>
#include <vector>

namespace {
// Pointer-sized words let the actual callback assignments run on a 64-bit host.
using U32 = uintptr_t;
namespace services {
using U32 = ::U32;
}
std::map<U32, U32> memory;
U32& word(U32 address) { return memory[address]; }
const U32 slots[5] = {0x90, 0x94, 0x98, 0x9c, 0xa8};
U32 denied = 0;
void deny_media_change() { ++denied; }
bool media_guarded(U32 device) {
    for (U32 slot : slots)
        if (word(device + slot) != reinterpret_cast<U32>(&deny_media_change)) return false;
    return true;
}
bool identities = true;
bool identity() { return identities; }
bool direct_identity() { return identities; }
bool write_identity() { return identities; }
bool fail_rw = false, fail_ro = false, partial_ro = false, fail_unmount = false;
std::vector<int> mounts;
int y_mount(U32 device, int ro) {
    mounts.push_back(ro);
    REQUIRE((ro ? media_guarded(device) : !media_guarded(device)));
    word(device + 0xe4) = ro ? (!fail_ro || partial_ro) : !fail_rw;
    word(device + 0xe8) = ro;
    return (ro ? fail_ro : fail_rw) ? -1 : 0;
}
int y_unmount(U32 device) {
    if (fail_unmount) return -1;
    word(device + 0xe4) = 0;
    return 0;
}
int syncs = 0;
bool checkpoints = false; // whether a sync saves one; without: the unmount and mount below
bool last_page = true;    // found a block for its last page
int y_sync(U32 device) {
    ++syncs;
    if (fail_unmount) return -1;
    if (!word(device + 0xec)) {
        word(device + 0x10c) = last_page ? 16 : 100;
        ++word(device + 0xe34);
    }
    word(device + 0xec) = checkpoints;
    return 0;
}
bool handle_open = false;
int y_busy(U32) { return handle_open; }
std::vector<int> scan_ends; // a read-write mount's last steps, called alone
void y_strip_deleted(U32 device) {
    REQUIRE((!media_guarded(device) && word(device + 0xe8) == 0));
    scan_ends.push_back(1);
}
void y_fix_hanging(U32) { scan_ends.push_back(2); }
namespace cold_storage {
enum class Result { ok, lifecycle, write_refused, identity, unmount, mount, remount };
enum class Stage { mounted, failed };
struct Diagnostic {
    Stage stage = Stage::mounted;
    U32 handles = 0;
    Result result = Result::ok;
};
struct Stock121ReadOnlySession {
    Diagnostic diagnostic_;
    U32 device_ = 0x1000, saved_[5] = {1, 2, 3, 0, 0};
    bool fresh_ = true, guarded_ = true, mounted_ = true;
    int mount_status_ = 0;
    Stock121ReadOnlySession() {
        word(device_ + 0xe4) = word(device_ + 0xe8) = 1;
        for (U32 slot : slots) word(device_ + slot) = reinterpret_cast<U32>(&deny_media_change);
    }
    bool ready() const {
        return mounted_ && guarded_ && diagnostic_.stage == Stage::mounted && !denied && word(device_ + 0xe4) == 1 &&
               word(device_ + 0xe8) == 1 && media_guarded(device_);
    }
    Result fail(Result r) {
        diagnostic_.stage = Stage::failed;
        diagnostic_.result = r;
        return r;
    }
    Result open_write_window(U32& step);
    Result close_write_window();
    Result reopen_read_only();
    Result save_checkpoint();
};
}
const U32 max_fds = 4;
[[maybe_unused]] int fds[max_fds] = {-1, -1, -1, -1};   // the cut code may not use them
struct {
    U32 open_fds = 0;
} result;
U32 mounted = 0, window_open = 0, window_step = 0, window_result = 0;
const U32 entry_write = 2;
U32 engine = entry_write, handles_closed = 0;
void close_handles() {
    ++handles_closed;
    result.open_fds = 0;
}
U32 fat_closed = 0;
void fat_close() { ++fat_closed; }                         // /fat32 closed with B's handles
bool close_managed_blob(cold_storage::Stock121ReadOnlySession&) { return true; } // no content switch blob open
U32 window_touched = 0, library_dirty = 0;                   // the idle timer and the rescan flag
void note(U32, U32, U32) {}
bool mount(cold_storage::Stock121ReadOnlySession& storage) {
    if (mounted) return true;
    if (!storage.ready()) return false;
    mounted = 1;
    return true;
}
void unmount() { mounted = 0; }
U32 selected = 0;                                          // install mode's boot partition
bool boot_selected() { return selected != 0; }
U32 held = 0;                                              // files and folders b opened (read-only entry)
U32 held_files() { return held; }
#include "lifecycle.inc"
void reset() {
    memory.clear();
    mounts.clear();
    scan_ends.clear();
    syncs = 0;
    handle_open = checkpoints = false;
    last_page = true;
    denied = 0;
    identities = true;
    fail_rw = fail_ro = partial_ro = fail_unmount = false;
    mounted = window_open = window_step = window_result = selected = held = fat_closed = 0;
    engine = entry_write;
    handles_closed = 0;
}
}  // namespace

TEST_CASE("write window: a volume scanned read-only is not scanned again") {
    using cold_storage::Result;
    using cold_storage::Stock121ReadOnlySession;
    reset();
    checkpoints = true;
    Stock121ReadOnlySession s; // (+0xec 0: no checkpoint)
    REQUIRE((open_window(s) && !s.ready() && word(s.device_ + 0xe8) == 0));
    CHECK((mounts.empty() && scan_ends == std::vector<int>{1, 2} && word(s.device_ + 0x9c) == 0x88a0310c));
    close_engine(s);
    CHECK((mounts.empty() && syncs == 1 && s.ready() && word(s.device_ + 0xec) == 1)); // its checkpoint saved
    reset();
    Stock121ReadOnlySession denied_since; // a write was tried behind the gates: never opened
    denied = 1;
    CHECK((!open_window(denied_since) && scan_ends.empty() && media_guarded(denied_since.device_)));
}

TEST_CASE("before the OS: a scanned volume's checkpoint is saved in place, or the volume is left safe") {
    using cold_storage::Result;
    using cold_storage::Stock121ReadOnlySession;
    const auto untouched = [] { return mounts.empty() && scan_ends.empty() && !syncs; };
    reset();
    checkpoints = true;
    Stock121ReadOnlySession s;
    CHECK((s.save_checkpoint() == Result::ok && s.ready() && word(s.device_ + 0xec) == 1));
    CHECK((mounts.empty() && syncs == 1 && scan_ends == std::vector<int>{1, 2}));
    CHECK((s.save_checkpoint() == Result::ok && syncs == 1 && scan_ends.size() == 2)); // it has one: nothing written
    for (bool* room : {&last_page, &checkpoints}) { // none, or not for its last page: unmounted, no scan
        reset();
        checkpoints = true;
        *room = false;
        Stock121ReadOnlySession full;
        CHECK((full.save_checkpoint() == Result::ok && mounts.empty() && !word(full.device_ + 0xe4)));
        CHECK(
            (!full.mounted_ && media_guarded(full.device_) && full.diagnostic_.stage == cold_storage::Stage::mounted));
    }
    for (int why = 0; why != 5; ++why) { // refused before anything changes: read-only and mounted, as it was
        reset();
        Stock121ReadOnlySession kept;
        if (why == 0) handle_open = true;
        if (why == 1) identities = false;
        if (why == 2) word(kept.device_ + 0x38) = 1; // not in place: a mount would scan again
        if (why == 3) kept.diagnostic_.handles = 1;
        if (why == 4) denied = 1;
        CHECK((kept.save_checkpoint() != Result::ok && untouched() && kept.mounted_));
        CHECK((media_guarded(kept.device_) && word(kept.device_ + 0xe4) == 1 && word(kept.device_ + 0xe8) == 1));
    }
    reset();
    fail_unmount = true; // never handed off: not gated, the stage failed
    Stock121ReadOnlySession stuck;
    CHECK((stuck.save_checkpoint() == Result::unmount && stuck.mounted_ && !media_guarded(stuck.device_)));
    CHECK(stuck.diagnostic_.stage == cold_storage::Stage::failed);
}

TEST_CASE("write window: a volume with its checkpoint changes in place, or is mounted again") {
    using cold_storage::Result;
    using cold_storage::Stock121ReadOnlySession;
    const auto with_checkpoint = [](U32 device) {
        word(device + 0xec) = 1;
        for (U32 slot : {U32(0xdbc), U32(0xdc0)}) {
            word(device + slot) = 0x9000 + slot;
            word(0x9000 + slot + 0x68) = 0x9000 + slot + 0x68; // no children
        }
    };
    reset();
    checkpoints = true;
    Stock121ReadOnlySession s;
    with_checkpoint(s.device_);
    for (int i = 1; i != 3; ++i) {
        REQUIRE((open_window(s) && window_open && !s.ready() && word(s.device_ + 0xe8) == 0));
        CHECK((word(s.device_ + 0x90) == 1 && word(s.device_ + 0x9c) == 0x88a0310c));
        word(s.device_ + 0xec) = 0; // a write dropped it
        close_engine(s);
        REQUIRE((!window_open && window_result == U32(Result::ok) && s.ready() && syncs == i));
    }
    CHECK(mounts.empty());
    word(0x9000 + 0xdbc + 0x68) = 0x9999; // a deleted file still held: a read-write mount removes it
    REQUIRE(open_window(s));
    close_engine(s);
    CHECK((mounts == std::vector<int>{0} && s.ready())); // closed in place all the same
    with_checkpoint(s.device_);
    REQUIRE(open_window(s)); // nothing changed: the position is the mount's own read of the checkpoint
    word(s.device_ + 0x10c) = 700;
    close_engine(s);
    CHECK((mounts.size() == 1 && s.ready()));
    for (bool* room : {&last_page, &checkpoints}) { // no room for the checkpoint's last page, or for any
        mounts.clear();
        with_checkpoint(s.device_);
        REQUIRE(open_window(s));
        word(s.device_ + 0xec) = 0;
        *room = false;
        close_engine(s);
        CHECK((mounts == std::vector<int>{1} && window_result == U32(Result::ok) && s.ready()));
        *room = true;
    }
    mounts.clear();
    with_checkpoint(s.device_);
    REQUIRE(open_window(s));
    handle_open = true; // the full unmount decides (stock: busy)
    fail_unmount = true;
    close_engine(s);
    CHECK((window_open && window_result == U32(Result::unmount) && !media_guarded(s.device_)));
}

TEST_CASE("write window: success and fault paths") {
    using cold_storage::Result;
    using cold_storage::Stock121ReadOnlySession;
    const auto mounts_again = [](Stock121ReadOnlySession& s) { word(s.device_ + 0x38) = 1; }; // not in place
    reset();
    Stock121ReadOnlySession good;
    mounts_again(good);
    for (int i = 0; i < 2; ++i) {
        REQUIRE((open_window(good) && window_open && !good.ready()));
        close_engine(good);
        REQUIRE((!window_open && !mounted && window_result == U32(Result::ok)));
        REQUIRE(good.ready()); // subsequent reads and another write remain possible
    }
    REQUIRE((mounts == std::vector<int>{0, 1, 0, 1}));
    REQUIRE(handles_closed == 2);
    REQUIRE(fat_closed == 2); // /fat32 closed (flushed) whenever B's handles are

    reset();
    Stock121ReadOnlySession rw_failed;
    mounts_again(rw_failed);
    fail_rw = true;
    REQUIRE(!open_window(rw_failed));
    REQUIRE((rw_failed.ready() && !mounted && !window_open));
    REQUIRE(window_result == U32(Result::mount));
    REQUIRE((mounts == std::vector<int>{0, 1}));

    reset();
    Stock121ReadOnlySession on_boot_partition;
    selected = 1;                                          // never read-write while a boot partition is selected
    REQUIRE(!open_window(on_boot_partition));
    REQUIRE((mounts.empty() && on_boot_partition.ready() && !window_open));

    reset();
    Stock121ReadOnlySession busy;
    held = 1;                                              // a read-entry file still open: busy, nothing unmounted
    REQUIRE(!open_window(busy));
    REQUIRE((mounts.empty() && busy.ready() && !window_open));
    held = 0;
    REQUIRE((open_window(busy) && window_open));              // once b's handles are closed (op 9)

    reset();
    Stock121ReadOnlySession refused;
    identities = false;
    REQUIRE(!open_window(refused));
    REQUIRE((mounts.empty() && refused.ready()));

    reset();
    Stock121ReadOnlySession ro_unmount_failed;
    mounts_again(ro_unmount_failed);
    fail_unmount = true;
    REQUIRE(!open_window(ro_unmount_failed));
    REQUIRE((mounts.empty() && media_guarded(ro_unmount_failed.device_)));

    reset();
    Stock121ReadOnlySession close_failed;
    mounts_again(close_failed);
    REQUIRE(open_window(close_failed));
    fail_unmount = true;
    close_engine(close_failed);
    REQUIRE((window_open && mounted && window_result == U32(Result::unmount)));
    REQUIRE((!close_failed.ready() && !media_guarded(close_failed.device_)));
    REQUIRE(close_failed.reopen_read_only() == Result::lifecycle);
    REQUIRE(!open_window(close_failed));
    REQUIRE((mounts == std::vector<int>{0})); // never mount over a writable mount

    for (bool partial : {false, true}) {
        reset();
        Stock121ReadOnlySession remount_failed;
        mounts_again(remount_failed);
        REQUIRE(open_window(remount_failed));
        fail_ro = true;
        partial_ro = partial;
        close_engine(remount_failed);
        REQUIRE((!window_open && !mounted && window_result == U32(Result::remount)));
        REQUIRE((!remount_failed.ready() && media_guarded(remount_failed.device_)));
        REQUIRE(!word(remount_failed.device_ + 0xe4));
        REQUIRE(!open_window(remount_failed));
    }
    reset();
    Stock121ReadOnlySession both_failed;
    mounts_again(both_failed);
    fail_rw = fail_ro = true;
    REQUIRE(!open_window(both_failed));
    REQUIRE(window_result == U32(Result::remount));
    REQUIRE((!both_failed.ready() && media_guarded(both_failed.device_)));
}
