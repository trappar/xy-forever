#include "boot/cold_storage.hpp"
#include "platform/hw.hpp"
#include "spans/span_check.hpp"
#include "platform/retained_lookup.hpp"
#include "platform/smmr.hpp"
#include "link/managed_blob_link.hpp"
#include "boot/hand_over.hpp"
namespace xy_forever { namespace cold_storage {
namespace {
Result controller_ready(const Snapshot& s) {
    if (!s.references || s.references == 0xffffffffu || s.handle != 0x11b00200u) return Result::lifecycle;
    if (s.completion != 0x88072d8cu || s.completion_initialized != 1 || (s.adma_control & 0x80u) ||
        s.transfer_address || s.transfer_bytes || s.transfer_error)
        return Result::lifecycle;
    if (!(s.interrupt_mask & (1u << 11)) || (s.source_control & 5u) != 5u || !s.vector_index || s.vector_index >= 96 ||
        s.vector_handler != 0x88a061d6u || s.vector_context != 0x11b00200u)
        return Result::irq;
    return Result::ok;
}
}
Result check_fresh(const Snapshot& s) {
    if (s.role != 0) return Result::role;
    if (s.stock_mounted || s.local_mounted || s.initialized != 1 || s.mounted || s.readonly) return Result::lifecycle;
    const Result controller = controller_ready(s);
    if (controller != Result::ok) return controller;
    return s.device ? Result::device : Result::ok;
}
Result check_fresh_active(const Snapshot& before, const Snapshot& after) {
    if (after.role || after.stock_mounted || after.local_mounted || after.initialized != 1 ||
        after.references != before.references || after.handle != before.handle || !before.device ||
        after.device != before.device || after.mounted != 1 || after.readonly != 1)
        return Result::lifecycle;
    return controller_ready(after);
}
Stock121ReadOnlySession::Stock121ReadOnlySession(Diagnostic& diagnostic)
    : diagnostic_(diagnostic), device_(0), guarded_(false), mounted_(false), attempted_(false), fresh_(false),
      built_(false), mismatch_(0xffffffffu), mount_status_(0), direct_ok_(false) {
    volatile services::Byte* bytes = reinterpret_cast<volatile services::Byte*>(&diagnostic_);
    for (U32 i = 0; i != sizeof(Diagnostic); ++i) bytes[i] = 0;
    diagnostic_.magic = 0x53444358u;
    diagnostic_.version = 1;
    diagnostic_.stage = Stage::idle;
    diagnostic_.result = Result::unavailable;
    diagnostic_.denied_writes = diagnostic_.handles = 0;
    for (U32 i = 0; i != 5; ++i) saved_[i] = 0;
    for (U32 i = 0; i != 4; ++i) saved_logs_[i] = 0;
}
Result Stock121ReadOnlySession::fail(Result result) {
    diagnostic_.stage = Stage::failed;
    diagnostic_.result = result;
    return result;
}
bool Stock121ReadOnlySession::safe_to_handoff() const { return !guarded_ && !mounted_ && !diagnostic_.handles; }
#if defined(__bfin__) || defined(XYF_SIM)
namespace {
template<class F> xyf::hw::Fn<F> call(U32 address) { return XYF_FN(F, address); }
volatile U32& word(U32 address) { return *XYF_PTR(volatile U32*, address); }
volatile services::Byte& byte(U32 address) { return *XYF_PTR(volatile services::Byte*, address); }
// A system MMR read (SEC, RSI): with the anomaly 19000058 workaround (smmr.hpp). One copy, out of line.
__attribute__((noinline)) U32 smmr(U32 address) { return xyf::smmr::read32(address); }
// Initialized data, deliberately outside BSS. The experimental cold link has no
// runtime zero-initialization. A single owning session may guard the old device.
volatile U32 owner = 0xffffffffu;
volatile U32 denied = 0xffffffffu;
const U32 slots[5] = {0x80, 0x88, 0x8c, 0x9c, 0xa8};
int deny_media_change() {
    if (denied != 0xffffffffu) ++denied;
    return 0; // YAFFS_FAIL, never invoke the saved media operation.
}
bool identity() {
    if (word(0x88a2a4c8u) != 96 || word(0x88a2a4ccu) != 96) return false;
    static const U32 spans[][3] = {{0x889fa0deu, 0x16u, 0xa3e32eadu},
                                   {0x889fae2eu, 0xf8u, 0x752c26d1u},
                                   {0x889fb02cu, 0xb6u, 0x5b1975f5u},
                                   {0x88a3434eu, 0x1d4u, 0x00862135u},
                                   {0x88a3454au, 0x15cu, 0xc0bc9a34u},
                                   {0x88a063fcu, 0x13cu, 0x2a890f9fu},
                                   {0x88a01de4u, 0x216u, 0xf3ea3114u},
                                   {0x88a041d2u, 0x2eu, 0xa9f1b6f9u},
                                   {0x0803c3a4u, 0x7au, 0xa2a05ee7u},
                                   {0x0803c480u, 0xeeu, 0xe965d88fu},
                                   {0x0803c570u, 0x32u, 0x6e382449u},
                                   {0x0803c228u, 0xeu, 0x80c211b7u},
                                   {0x889f41e6u, 0xceu, 0xc567f175u},
                                   {0x889f439au, 0x88u, 0x20f07d28u},
                                   {0x889f44f4u, 0x90u, 0xeb71de59u},
                                   // Stock logger body 0x11a01d96 (0x19c, CRC 0xaf007159) lives in L1
                                   // instruction SRAM. It is not CRC-checked with core data loads; every
                                   // build that stalled the boot did so. Verify it another way before any
                                   // storage activation relies on the retained logger.
                                   {0x889f9974u, 0x4u, 0x3b9f9ad2u},
                                   {0x889f9524u, 0x11au, 0xefff9ec0u},
                                   {0x88a030a0u, 0x5au, 0xc65f756fu},
                                   {0x88a03324u, 0x80u, 0x9c32b1d4u},
                                   {0x88a01cc8u, 0x76u, 0x38ef81bdu}};
    return !xyf::spans::mismatch(spans);
}
bool media_guarded(U32 dev) {
    for (U32 i = 0; i != 5; ++i)
        if (word(dev + slots[i]) != XYF_ADDR(U32, &deny_media_change)) return false;
    return true;
}
bool irq_ready() {
    const U32 index = byte(0x11b00b0cu);
    return index && index < 96 && (word(0x1fc02104u) & (1u << 11)) && (smmr(0x20004a40u) & 5u) == 5u &&
           word(0x11b008d0u + index * 4) == 0x88a061d6u && word(0x11b005d4u + index * 8) == 0x11b00200u;
}
bool logs_muted() {
    for (U32 i = 0; i != 4; ++i)
        if (word(0x8803d06cu + i * 4)) return false;
    return true;
}
}
bool capture_state(Snapshot& s) {
    s.role = byte(0x8807cac4u);
    s.stock_mounted = byte(0x88a1f3bcu);
    s.local_mounted = byte(0x8804f6e4u);
    s.initialized = byte(0x11907ab4u);
    s.references = word(0x11b0029cu);
    s.handle = word(0x88073000u);
    s.interrupt_mask = word(0x1fc02104u);
    s.source_control = smmr(0x20004a40u);
    s.vector_index = byte(0x11b00b0cu);
    s.vector_handler = s.vector_context = 0;
    if (s.vector_index && s.vector_index < 96) {
        s.vector_handler = word(0x11b008d0u + s.vector_index * 4);
        s.vector_context = word(0x11b005d4u + s.vector_index * 8);
    }
    s.rsi_control = smmr(0x20076000u);
    s.rsi_mask = smmr(0x20076024u);
    s.rsi_status = smmr(0x20076044u);
    s.rsi_configuration = smmr(0x2007604cu);
    s.rsi_clock = smmr(0x20076064u);
    s.completion = word(0x11b00298u);
    s.completion_initialized = s.completion_count = 0;
    if (s.completion == 0x88072d8cu) {
        s.completion_initialized = byte(s.completion);
        s.completion_count = word(s.completion + 4);
    }
    s.adma_control = smmr(0x20076080u);
    s.adma_pointer = smmr(0x20076088u);
    s.transfer_address = word(0x11b002a4u);
    s.transfer_bytes = word(0x11b002a8u);
    s.transfer_error = word(0x11b002acu);
    for (U32 i = 0; i != 4; ++i) s.log_callbacks[i] = word(0x8803d06cu + i * 4);
    s.device = s.mounted = s.readonly = 0;
    return true;
}
bool Stock121ReadOnlySession::capture(Snapshot& s) {
    if (!identity() || !capture_state(s)) return false;
    if (retained_lookup::stock121_yaffs_device(s.device) != retained_lookup::Result::ok) return false;
    s.mounted = s.readonly = 0;
    if (!(s.device & 3u) && s.device >= 0x80000000u && s.device <= 0x8ffff16cu) {
        s.mounted = word(s.device + 0xe4);
        s.readonly = word(s.device + 0xe8);
    }
    return true;
}
namespace {
// Constructor chain reached by 889f963e: yaffs_configure_device, calloc (L2),
// the self-contained heap block (context/sbrk/grow/free/malloc/calloc_heap),
// yaffs_register_device and its list insert. All data-readable (L2/DDR).
// The heap block is split around 0x88a2ef28: a clock-frequency global written
// by clock setup (88a30fbc) and read by timing code (88a34280), never by the
// allocator. The cold-entry reports showed it as the only difference (-1 -> 400000000).
bool construct_identity() {
    static const U32 spans[][3] = {{0x889f963eu, 0xc2u, 0x4b24e1b6u},  {0x0803e06cu, 0x18u, 0xf1da0affu},
                                   {0x88a2ec6cu, 0x2bcu, 0x49120387u}, {0x88a2ef2cu, 0x33cu, 0x1f3931ddu},
                                   {0x889fb24eu, 0x6cu, 0x36019333u},  {0x889f9ad2u, 0x10u, 0x15234e82u}};
    return !xyf::spans::mismatch(spans);
}
}
U32 fresh_shape_mismatch(U32 d) {
    // Offsets/values from raw 1.2.1 disassembly of 889f963e and 889fb24e.
    // Tagger slots +9c/+a4/+a8 stay 0 until mount installs only empty slots.
    static const U32 expected[][2] = {
        {0x00, 0x11907af4u}, {0x04, 1},           {0x08, 0x1000},      {0x0c, 0x80},
        {0x14, 0},           {0x18, 0x11ff},      {0x1c, 5},           {0x20, 10},
        {0x28, 1},           {0x30, 1},           {0x34, 1},           {0x3c, 1000},
        {0x7c, 1},           {0x80, 0x88a3454au}, {0x84, 0x88a345f4u}, {0x88, 0x88a34522u},
        {0x8c, 0x88a34348u}, {0x90, 0x88a3434au}, {0x94, 0x88a3434eu}, {0x98, 0},
        {0x9c, 0},           {0xa0, 0x889f9524u}, {0xa4, 0},           {0xa8, 0},
        {0x54, 0x889fb350u}, {0x58, 0},           {0xe4, 0},           {0xe8, 0}};
    static_assert(sizeof(expected) / sizeof(expected[0]) <= 32, "Mismatch mask width");
    U32 mask = 0;
    for (U32 i = 0; i != sizeof(expected) / sizeof(expected[0]); ++i)
        if (word(d + expected[i][0]) != expected[i][1]) mask |= 1u << i;
    return mask;
}
Result construct_fresh(U32& device, U32& shape_mismatch) {
    device = 0;
    shape_mismatch = 0xffffffffu;
    if (!identity() || !construct_identity()) return Result::identity;
    Snapshot s;
    if (!capture_state(s)) return Result::identity;
    const Result fresh = check_fresh(s);
    if (fresh != Result::ok) return fresh;
    U32 found = 0;
    retained_lookup::Diagnostic trace;
    // After a hand-over the device the start before constructed is still the only one on the list, and unmounted. Its
    // shape is a fresh one's but for what a mount leaves: the tags read (+0xa4) and the read-only flag (+0xe8).
    if (hand_over::arrived() && retained_lookup::stock121_yaffs_device(found, trace) == retained_lookup::Result::ok &&
        trace.visited == 1) {
        shape_mismatch = fresh_shape_mismatch(found);
        const U32 tags = word(found + 0xa4);
        if ((shape_mismatch & ~(1u << 22 | 1u << 27)) || (tags && tags != 0x88a03324u) || word(found + 0xe8) > 1 ||
            hand_over::fault(hand_over::f_a_storage))
            return Result::device;
        shape_mismatch = 0;
        device = found;
        return Result::ok;
    }
    if (retained_lookup::stock121_yaffs_device(found, trace) != retained_lookup::Result::missing || trace.visited)
        return Result::busy;
    const U32 made = call<U32(U32, U32, U32)>(0x889f963eu)(0x11907af4u, 0, 0x11ff);
    if (!made) return Result::activate;
    if (retained_lookup::stock121_yaffs_device(found, trace) != retained_lookup::Result::ok || found != made ||
        trace.visited != 1)
        return Result::device;
    shape_mismatch = fresh_shape_mismatch(made);
    if (shape_mismatch) return Result::device;
    device = made;
    return Result::ok;
}
namespace {
// Entry points of the direct YAFFS read API (raw 1.2.1 disassembly; each ends
// in RTS or a backward branch). Lock/unlock 889f9974/6 are RTS stubs.
bool direct_identity() {
    static const U32 spans[][3] = {
        {0x889fbfe6u, 0x16u, 0x2019eeb2u},  // yaffs_open
        {0x889fb928u, 0x18u, 0x3b226de9u},  // yaffs_read -> do_read 889fb760 (889fbb0c is WRITE)
        {0x889fb6fau, 0x66u, 0xc096fb35u},  // yaffs_close
        {0x889fb50cu, 0x12u, 0xc6d84162u},  // yaffs_opendir
        {0x889fb4e2u, 0x2au, 0xe78a1e19u},  // opendir_inner
        {0x889fb5e6u, 0x22u, 0xbecae3a6u},  // yaffs_readdir
        {0x889fbffcu, 0x22u, 0xaf772651u},  // yaffs_closedir
        {0x889f9982u, 0xau, 0x317d0c54u}    // yaffs_get_error
    };
    return !xyf::spans::mismatch(spans);
}
}
int Stock121ReadOnlySession::direct_open(const char* path) {
    if (!direct_ready() || !services::read_path(path)) return -1;
    const int fd = call<int(const char*, int, int)>(0x889fbfe6u)(path, 0, 0);
    if (fd >= 0) ++diagnostic_.handles;
    return fd;
}
int Stock121ReadOnlySession::direct_read(int fd, services::Byte* out, U32 count) {
    return direct_ready() ? call<int(int, void*, U32)>(0x889fb928u)(fd, out, count) : -1;
}
int Stock121ReadOnlySession::direct_close(int fd) {
    if (!mounted_ || !direct_ok_ || !diagnostic_.handles) return -1;
    const int result = call<int(int)>(0x889fb6fau)(fd);
    if (!result) --diagnostic_.handles;
    return result;
}
U32 Stock121ReadOnlySession::direct_opendir(const char* path) {
    if (!direct_ready()) return 0;
    const U32 dir = call<U32(const char*)>(0x889fb50cu)(path);
    if (dir) ++diagnostic_.handles;
    return dir;
}
bool Stock121ReadOnlySession::folder_ready() const { return mounted_ && direct_ok_ && word(device_ + 0xe4) == 1; }
const services::Byte* Stock121ReadOnlySession::direct_readdir(U32 dir) {
    return folder_ready() ? call<const services::Byte*(U32)>(0x889fb5e6u)(dir) : 0;
}
int Stock121ReadOnlySession::direct_closedir(U32 dir) {
    if (!mounted_ || !direct_ok_ || !diagnostic_.handles) return -1;
    const int result = call<int(U32)>(0x889fbffcu)(dir);
    if (!result) --diagnostic_.handles;
    return result;
}
int Stock121ReadOnlySession::direct_error() const { return direct_ok_ ? call<int()>(0x889f9982u)() : 0; }
namespace {
// Stock code only the read-write window reaches (raw 1.2.1 disassembly; each
// span runs to its final RTS). yaffs_mount/unmount and the media write
// 88a3454a / query 88a03324 are already covered by identity().
bool write_identity() {
    static const U32 spans[][3] = {
        {0x889fbfd0u, 0x16u, 0xcfaeff2du},  // yaffs_open (sharing wrapper)
        {0x889fbb24u, 0x4acu, 0xc8a2d144u},  // yaffs_open implementation (flags 0x241)
        {0x889fbb0cu, 0x18u, 0xfd4d646eu},  // yaffs_write
        {0x889fb940u, 0x1ccu, 0xd1b12e2du},  // yaffs do_write
        {0x88a34522u, 0x28u, 0xcbc835c8u},  // media erase (dev +0x88)
        {0x88a34348u, 0x6u, 0xb7a27f39u},  // media mark-bad (dev +0x8c; stock self-loop)
        {0x88a0310cu, 0xb8u, 0x6d4ff08fu},  // tags marshall write (dev +0x9c after mount)
        {0x88a030fau, 0x12u, 0xc80f666du},  // tags marshall mark-bad (dev +0xa8 after mount)
        {0x889faf3cu, 0xaau, 0xe24dfb9bu},  // yaffs_sync (flush, checkpoint; the volume stays mounted)
        {0x889faffau, 0x32u, 0x8158d19du},  // whether a handle is open on the device
        {0x88a00c90u, 0x70u, 0x2fb5c784u},  // a mount's end: delete what the unlinked and deleted folders hold
        {0x88a00d00u, 0x102u, 0xfebfc5d6u}  // then: objects no folder leads to, into lost+found
    };
    return !xyf::spans::mismatch(spans);
}
// One noinline wrapper per stock entry: each address load stays next to its
// call, so the builder's straight-line call audit resolves every target.
// Counted before each: what points into yaffs's memory ends with it (mount_changes).
volatile U32 mounts XYF_DATA = 0;
__attribute__((noinline)) int y_mount(U32 device, int read_only) {
    ++mounts;
    return call<int(U32, const char*, int, int)>(0x889fae2eu)(device, "/yaffs2", read_only, 0);
}
__attribute__((noinline)) int y_unmount(U32 device) {
    ++mounts;
    return call<int(U32, const char*, int)>(0x889fb02cu)(device, "/yaffs2", 0);
}
__attribute__((noinline)) int y_sync(U32 device) {
    return call<int(U32, const char*, int)>(0x889faf3cu)(device, "/yaffs2", 1);
}
__attribute__((noinline)) int y_busy(U32 device) { return call<int(U32)>(0x889faffau)(device); }
// Counted as a mount: what it deletes or moves ends pointers into yaffs's memory.
__attribute__((noinline)) void y_strip_deleted(U32 device) {
    ++mounts;
    call<void(U32)>(0x88a00c90u)(device);
}
__attribute__((noinline)) void y_fix_hanging(U32 device) { call<void(U32)>(0x88a00d00u)(device); }
// Between read-only and read-write without an unmount and a mount (each reads the whole checkpoint back, 160-200 ms,
// or without one scans the volume, 4.5-17 s): yaffs's own remount (upstream yaffs_remount) only changes the flag, a
// read-only one after saving the checkpoint. The checkpoint is what the next mount would read, so what is in memory
// already is what that mount would give. Without a checkpoint the read-only mount scanned the volume, to its end and
// without wanting a write (mount_guarded fails on one denied). A read-write mount runs the same scan (88a020aa); the
// flag only decides whether it ends with y_strip_deleted and y_fix_hanging: called here instead, in its order.
const U32 dev_mounted = 0xe4, dev_read_only = 0xe8, dev_checkpointed = 0xec, dev_unlinked = 0xdbc, dev_deleted = 0xdc0,
          dev_checkpoint_at = 0x10c, dev_page_writes = 0xe34, object_children = 0x68, dev_empty_lost = 0x38;
// A read-write mount also deletes what these folders still hold (88a00c90, skipped read-only): then it is needed.
bool nothing_left(U32 folder) { return folder && word(folder + object_children) == folder + object_children; }
bool writable_in_place(U32 device, const U32 (&saved)[5]) {
    const bool scanned = !word(device + dev_checkpointed);
    // (a volume set to empty lost+found does so after y_fix_hanging: stock's is not)
    const bool as_mounted = scanned ?
                                !word(device + dev_empty_lost) :
                                nothing_left(word(device + dev_unlinked)) && nothing_left(word(device + dev_deleted));
    if (word(device + dev_mounted) != 1 || word(device + dev_read_only) != 1 || !as_mounted || y_busy(device))
        return false;
    const U32 tags[5] = {0, 0, 0, 0x88a0310cu, 0x88a030fau}; // what a mount puts in the empty slots
    for (U32 i = 0; i != 5; ++i) word(device + slots[i]) = saved[i] ? saved[i] : tags[i];
    word(device + dev_read_only) = 0;
    XYF_SSYNC();
    if (scanned) {
        y_strip_deleted(device);
        y_fix_hanging(device);
    }
    return true;
}
// What unmount does up to its checkpoint (889fb092..889fb0ac). False: nothing given up, unmount it as before.
// No room for the checkpoint: stock leaves it unset. Except for its last page, whose failure the save ignores
// (889fd168): a written page puts the position back to its header's end (889fc7b4), one without a block does not.
bool read_only_in_place(U32 device) {
    const U32 written = word(device + dev_page_writes); // the same after it: nothing to save
    if (word(device + dev_mounted) != 1 || y_busy(device) || y_sync(device) || !word(device + dev_checkpointed) ||
        (word(device + dev_page_writes) != written && word(device + dev_checkpoint_at) != 16))
        return false;
    word(device + dev_read_only) = 1;
    for (U32 i = 0; i != 5; ++i) word(device + slots[i]) = XYF_ADDR(U32, &deny_media_change);
    XYF_SSYNC();
    denied = 0;
    return true;
}
}
#include "cold_storage_direct_write.ipp"
U32 mount_changes() { return mounts; }
Result Stock121ReadOnlySession::begin_fresh(services::Phase phase) {
    if (phase != services::Phase::cold_after_teardown) return fail(Result::unavailable);
    if (attempted_ || guarded_ || mounted_ || owner != 0xffffffffu) return fail(Result::busy);
    attempted_ = fresh_ = true;
    if (!identity() || !capture_state(diagnostic_.before)) return fail(Result::identity);
    direct_ok_ = direct_identity();
    diagnostic_.stage = Stage::captured;
    Result result = check_fresh(diagnostic_.before);
    if (result != Result::ok) return fail(result);
    result = construct_fresh(device_, mismatch_);
    if (result != Result::ok) return fail(result);
    built_ = true;
    return mount_guarded();
}
// a read-only mount that failed (its cleanup ok: unmounted, the stock callbacks back) is tried
// again on the device begin_fresh constructed (it stays registered), with the same checks and gates.
Result Stock121ReadOnlySession::retry_fresh() {
    if (!fresh_ || !built_ || diagnostic_.stage != Stage::failed || guarded_ || mounted_ || diagnostic_.handles ||
        owner != 0xffffffffu || word(device_ + 0xe4))
        return Result::busy;
    U32 found = 0;
    if (!identity() || !capture_state(diagnostic_.before)) return fail(Result::identity);
    if (retained_lookup::stock121_yaffs_device(found) != retained_lookup::Result::ok || found != device_)
        return fail(Result::device);
    const Result result = check_fresh(diagnostic_.before);
    if (result != Result::ok) return fail(result);
    return mount_guarded();
}
Result Stock121ReadOnlySession::mount_guarded() {
    Result result = Result::ok;
    diagnostic_.before.device = device_;
    owner = XYF_ADDR(U32, this);
    denied = 0;
    for (U32 i = 0; i != 4; ++i) {
        saved_logs_[i] = word(0x8803d06cu + i * 4);
        word(0x8803d06cu + i * 4) = 0;
    }
    // Tag slots +9c/+a8 are still 0; stock install fills only empty slots, so
    // these deny thunks survive mount. +8c stock is a self-loop (hang).
    for (U32 i = 0; i != 5; ++i) {
        saved_[i] = word(device_ + slots[i]);
        word(device_ + slots[i]) = XYF_ADDR(U32, &deny_media_change);
    }
    XYF_SSYNC();
    guarded_ = true;
    diagnostic_.stage = Stage::guarded;
    if (!media_guarded(device_) || !logs_muted()) {
        const Result cleanup = end();
        return fail(cleanup == Result::ok ? Result::device : cleanup);
    }
    ++mounts;
    mount_status_ = call<int(U32, const char*, int, int)>(0x889fae2eu)(device_, "/yaffs2", 1, 0);
    mounted_ = word(device_ + 0xe4) != 0;
    capture_state(diagnostic_.after);
    diagnostic_.after.device = device_;
    diagnostic_.after.mounted = word(device_ + 0xe4);
    diagnostic_.after.readonly = word(device_ + 0xe8);
    diagnostic_.denied_writes = denied;
    result = check_fresh_active(diagnostic_.before, diagnostic_.after);
    if (mount_status_ || result != Result::ok || denied || !media_guarded(device_)) {
        const Result failure = denied ? Result::write_attempt :      // the mount's own failure first
                                        (mount_status_ || result == Result::ok ? Result::mount : result);
        const Result cleanup = end();
        return fail(cleanup == Result::ok ? failure : cleanup);
    }
    diagnostic_.stage = Stage::mounted;
    diagnostic_.result = Result::ok;
    return Result::ok;
}
bool Stock121ReadOnlySession::ready() const {
    // Every session is fresh: begin_fresh is the only way in.
    return fresh_ && diagnostic_.stage == Stage::mounted && diagnostic_.result == Result::ok && guarded_ && mounted_ &&
           owner == XYF_ADDR(U32, this) && !denied && word(device_ + 0xe4) == 1 && word(device_ + 0xe8) == 1 &&
           byte(0x11907ab4u) == 1 && byte(0x8807cac4u) == 0 && media_guarded(device_) && logs_muted() && irq_ready() &&
           word(0x88073000u) == 0x11b00200u && word(0x11b0029cu) == diagnostic_.before.references &&
           word(0x11b00298u) == 0x88072d8cu && byte(0x88072d8cu) == 1 && !(smmr(0x20076080u) & 0x80u) &&
           !word(0x11b002a4u) && !word(0x11b002a8u) && !word(0x11b002acu);
}
Result Stock121ReadOnlySession::write_state_slot(const char* path, const services::Byte* data, U32 count,
                                                 services::Byte* readback, U32& step) {
    step = 0;
    if (!state_slot_path(path) || !data || !readback || !count || count > 4096) return Result::write_refused;
    if (!fresh_ || !ready() || diagnostic_.handles) return Result::write_refused;
    step = 1;
    if (!identity() || !direct_identity() || !write_identity()) return Result::identity;
    step = 2;                                            // folder must exist (no mkdir)
    const U32 folder = direct_opendir("/yaffs2/xy-forever");
    if (!folder) return Result::write_refused;
    if (direct_closedir(folder)) return Result::write_refused;
    step = 3;
    Result outcome = Result::ok;
    int rw = 0;
    if (!writable_in_place(device_, saved_)) {           // unmount read-only, gates still on
        if (y_unmount(device_) || word(device_ + 0xe4)) return fail(Result::unmount);
        mounted_ = false;
        // Stock media callbacks for the write window only (+9c/+a8 are 0 and are
        // filled by mount, exactly as the stock read-write mount does).
        for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = saved_[i];
        XYF_SSYNC();
        step = 4;
        rw = y_mount(device_, 0);
    }
    if (rw || word(device_ + 0xe4) != 1 || word(device_ + 0xe8) != 0) outcome = Result::mount;
    if (outcome == Result::ok) {
        step = 5;
        const int fd = y_open(path, 0x241, 0x180);
        if (fd < 0) outcome = Result::write_failed;
        else {
            step = 6;
            const int wrote = y_write(fd, data, count);
            const int closed = y_close(fd);
            if (wrote != int(count) || closed) outcome = Result::write_failed;
        }
        if (outcome == Result::ok) {
            step = 7;                                    // read back what yaffs now holds
            const int rd = y_open(path, 0, 0);
            if (rd < 0) outcome = Result::verify_failed;
            else {
                U32 got = 0;
                for (U32 guard = 0; guard != 16 && got <= count; ++guard) {
                    const int n = y_read(rd, readback + got, count + 1 - got);
                    if (n <= 0) break;
                    got += U32(n);
                }
                if (y_close(rd)) outcome = Result::verify_failed;
                if (got != count) outcome = Result::verify_failed;
                for (U32 i = 0; i != count && outcome == Result::ok; ++i)
                    if (readback[i] != data[i]) outcome = Result::verify_failed;
            }
        }
    }
    step = 8;                                            // read-only again: the checkpoint
    if (!rw && read_only_in_place(device_)) {
        mounted_ = true;
        step = 10;
        return outcome;
    }
    if (word(device_ + 0xe4) && (y_unmount(device_) || word(device_ + 0xe4))) {
        // Cannot leave a read-write mount behind: keep the stock callbacks, no
        // further storage use; the caller must not hand off (safe_to_handoff false).
        diagnostic_.stage = Stage::failed;
        diagnostic_.result = Result::unmount;
        return Result::unmount;
    }
    step = 9;                                            // gates back on, then read-only again
    for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = XYF_ADDR(U32, &deny_media_change);
    XYF_SSYNC();
    denied = 0;
    mount_status_ = y_mount(device_, 1);
    mounted_ = word(device_ + 0xe4) != 0;
    if (mount_status_ || !mounted_ || word(device_ + 0xe8) != 1 || denied || !media_guarded(device_)) {
        if (mounted_ && !y_unmount(device_) && !word(device_ + 0xe4)) mounted_ = false;
        return outcome == Result::ok ? Result::remount : outcome;
    }
    step = 10;
    return outcome;
}
// MTP mode (a): the state write's read-only -> read-write switch, but the
// window stays open while the stock posix layer serves b's MTP requests. The
// write gates are on whenever the window is closed, so media_guarded() is the
// window state (no new member: every other image keeps this class's layout).
Result Stock121ReadOnlySession::open_write_window(U32& step) {
    step = 0;
    if (!fresh_ || !ready() || diagnostic_.handles) return Result::write_refused;
    step = 1;
    if (!identity() || !direct_identity() || !write_identity()) return Result::identity;
    step = 2;
    if (writable_in_place(device_, saved_)) {
        step = 4;
        return Result::ok;
    }
    // Unmount read-only, gates still on.
    if (y_unmount(device_) || word(device_ + 0xe4)) return fail(Result::unmount);
    mounted_ = false;
    // Stock media callbacks (+9c/+a8 are 0 and are filled by mount, exactly
    // as the stock read-write mount does).
    for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = saved_[i];
    XYF_SSYNC();
    step = 3;
    const int rw = y_mount(device_, 0);
    mounted_ = word(device_ + 0xe4) != 0;
    if (!rw && mounted_ && word(device_ + 0xe8) == 0) {
        step = 4;
        return Result::ok;
    }
    // Not mounted read-write: back to the gated, unmounted state (end() ok).
    if (mounted_ && (y_unmount(device_) || word(device_ + 0xe4))) {
        diagnostic_.stage = Stage::failed;
        diagnostic_.result = Result::unmount;
        return Result::unmount;                          // stock callbacks stay; never hand off
    }
    mounted_ = false;
    for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = XYF_ADDR(U32, &deny_media_change);
    XYF_SSYNC();
    return Result::mount;
}
Result Stock121ReadOnlySession::close_write_window() {
    if (!fresh_ || media_guarded(device_)) return Result::lifecycle;       // window not open
    if (read_only_in_place(device_)) return Result::ok;                    // still mounted: ready()
    if (word(device_ + 0xe4) && (y_unmount(device_) || word(device_ + 0xe4))) {
        diagnostic_.stage = Stage::failed;
        diagnostic_.result = Result::unmount;
        return Result::unmount;                          // still read-write: caller keeps it mounted
    }
    mounted_ = false;
    for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = XYF_ADDR(U32, &deny_media_change);
    XYF_SSYNC();
    denied = 0;
    return Result::ok;
}
Result Stock121ReadOnlySession::reopen_read_only() {
    if (ready()) return Result::ok;                      // closed in place
    if (!fresh_ || !guarded_ || diagnostic_.stage == Stage::failed || diagnostic_.handles || mounted_ ||
        word(device_ + 0xe4) || !media_guarded(device_))
        return Result::lifecycle;
    denied = 0;
    mount_status_ = y_mount(device_, 1);
    mounted_ = word(device_ + 0xe4) != 0;
    if (mount_status_ || !mounted_ || word(device_ + 0xe8) != 1 || denied || !media_guarded(device_)) {
        if (mounted_ && !y_unmount(device_) && !word(device_ + 0xe4)) mounted_ = false;
        return Result::remount;
    }
    return Result::ok;
}
// In place or not at all: never a mount here (without a checkpoint each one scans the volume). A save without room ends
// in close_write_window's unmount, which can fail only while a handle is open (889fb0a2): looked at just before.
Result Stock121ReadOnlySession::save_checkpoint() {
    if (!fresh_ || !ready() || diagnostic_.handles) return Result::write_refused;
    if (word(device_ + dev_checkpointed)) return Result::ok; // nothing to save: nothing written
    if (!identity() || !direct_identity() || !write_identity()) return Result::identity;
    return writable_in_place(device_, saved_) ? close_write_window() : Result::write_refused;
}
// After an unclean shutdown yaffs has no checkpoint and its mount repairs
// (erases blocks, removes deleted objects); our read-only mount denies that and fails with
// write_attempt on every power cycle until TE's dev menu mounts read-write. So XY Forever does that
// same repair itself when, and only when, the read-only open fails for that reason: it uses functions
// already in the build and writes only the filesystem's own housekeeping (changing this needs the
// developer's explicit yes, docs/SAFETY.md). The write window's stock calls only (y_mount 0 /
// y_unmount); no bound inside them (yaffs's own repair time); the caller runs it once per boot.
Result Stock121ReadOnlySession::repair_fresh(U32& step) {
    step = 0;
    if (!fresh_ || !built_ || diagnostic_.stage != Stage::failed || diagnostic_.result != Result::write_attempt ||
        guarded_ || mounted_ || diagnostic_.handles || owner != 0xffffffffu || word(device_ + 0xe4))
        return Result::busy;
    step = 1;
    U32 found = 0;
    if (!identity() || !direct_identity() || !write_identity() || !capture_state(diagnostic_.before))
        return fail(Result::identity);
    if (retained_lookup::stock121_yaffs_device(found) != retained_lookup::Result::ok || found != device_)
        return fail(Result::device);
    const Result checked = check_fresh(diagnostic_.before);
    if (checked != Result::ok) return fail(checked);
    step = 2;                                            // stock media callbacks (end() restored them)
    U32 callbacks[5];
    owner = XYF_ADDR(U32, this);
    for (U32 i = 0; i != 5; ++i) callbacks[i] = word(device_ + slots[i]);
    for (U32 i = 0; i != 4; ++i) {                       // the logger muted, as for every mount of ours
        saved_logs_[i] = word(0x8803d06cu + i * 4);
        word(0x8803d06cu + i * 4) = 0;
    }
    XYF_SSYNC();             // as the write window, before every stock call
    Result outcome = Result::ok;
    if (!logs_muted()) outcome = Result::device;
    else {
        step = 3;                                        // read-write: yaffs repairs
        const int rw = y_mount(device_, 0);
        const bool was_mounted = word(device_ + 0xe4) != 0;
        if (rw || !was_mounted || word(device_ + 0xe8) != 0) outcome = Result::mount;
        step = 4;                                        // unmount: the checkpoint
        if (was_mounted && (y_unmount(device_) || word(device_ + 0xe4))) {
            // Still mounted read-write: the stock callbacks stay; never hand off (safe_to_handoff).
            mounted_ = true;
            for (U32 i = 0; i != 4; ++i) word(0x8803d06cu + i * 4) = saved_logs_[i];
            owner = 0xffffffffu;
            XYF_SSYNC();
            return fail(Result::unmount);
        }
    }
    for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = callbacks[i];   // +9c/+a8 empty again
    for (U32 i = 0; i != 4; ++i) word(0x8803d06cu + i * 4) = saved_logs_[i];
    owner = 0xffffffffu;
    XYF_SSYNC();
    if (outcome != Result::ok) return fail(outcome);
    step = 5;                                            // read-only again, gated as begin_fresh
    return mount_guarded();
}
Result Stock121ReadOnlySession::end() {
    if (diagnostic_.handles) return fail(Result::open_handles);
    if (guarded_ && !media_guarded(device_)) return fail(Result::device);
    if (mounted_) {
        // Keep every write gate installed through flush/checkpoint/deinit.
        ++mounts;
        const int result = call<int(U32, const char*, int)>(0x889fb02cu)(device_, "/yaffs2", 0);
        if (result || word(device_ + 0xe4)) return fail(Result::unmount);
        mounted_ = false;
    }
    if (guarded_) {
        diagnostic_.denied_writes = denied;
        for (U32 i = 0; i != 5; ++i) word(device_ + slots[i]) = saved_[i];
        for (U32 i = 0; i != 4; ++i) word(0x8803d06cu + i * 4) = saved_logs_[i];
        XYF_SSYNC();
        guarded_ = false;
        owner = 0xffffffffu;
    }
    diagnostic_.stage = Stage::closed;
    diagnostic_.result = Result::ok;
    return Result::ok;
}
#else
bool capture_state(Snapshot&) { return false; }
U32 fresh_shape_mismatch(U32) { return 0xffffffffu; }
Result construct_fresh(U32& device, U32& shape_mismatch) {
    device = 0;
    shape_mismatch = 0xffffffffu;
    return Result::unavailable;
}
bool Stock121ReadOnlySession::capture(Snapshot&) { return false; }
Result Stock121ReadOnlySession::begin_fresh(services::Phase) { return fail(Result::unavailable); }
Result Stock121ReadOnlySession::retry_fresh() { return fail(Result::unavailable); }
Result Stock121ReadOnlySession::mount_guarded() { return fail(Result::unavailable); }
int Stock121ReadOnlySession::direct_open(const char*) { return -1; }
int Stock121ReadOnlySession::direct_read(int, services::Byte*, U32) { return -1; }
int Stock121ReadOnlySession::direct_close(int) { return -1; }
U32 Stock121ReadOnlySession::direct_opendir(const char*) { return 0; }
bool Stock121ReadOnlySession::folder_ready() const { return false; }
const services::Byte* Stock121ReadOnlySession::direct_readdir(U32) { return 0; }
int Stock121ReadOnlySession::direct_closedir(U32) { return -1; }
int Stock121ReadOnlySession::direct_error() const { return 0; }
bool Stock121ReadOnlySession::ready() const { return false; }
Result Stock121ReadOnlySession::end() { return fail(Result::unavailable); }
Result Stock121ReadOnlySession::write_state_slot(const char*, const services::Byte*, U32, services::Byte*, U32& step) {
    step = 0;
    return Result::unavailable;
}
Result Stock121ReadOnlySession::open_write_window(U32& step) {
    step = 0;
    return Result::unavailable;
}
Result Stock121ReadOnlySession::close_write_window() { return Result::unavailable; }
Result Stock121ReadOnlySession::reopen_read_only() { return Result::unavailable; }
Result Stock121ReadOnlySession::save_checkpoint() { return Result::unavailable; }
Result Stock121ReadOnlySession::repair_fresh(U32& step) {
    step = 0;
    return Result::unavailable;
}
#endif
bool Stock121ReadOnlySession::state_slot_path(const char* path) {
    static const char a[] = "/yaffs2/xy-forever/state-a.json", b[] = "/yaffs2/xy-forever/state-b.json";
    if (!path) return false;
    const char* const allowed[2] = {a, b};
    for (U32 k = 0; k != 2; ++k) {
        U32 i = 0;
        while (allowed[k][i] && path[i] == allowed[k][i]) ++i;
        if (!allowed[k][i] && !path[i]) return true;
    }
    return false;
}
}}
