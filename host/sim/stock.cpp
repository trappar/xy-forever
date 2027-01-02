// Host shims for the stock 1.2.1 bootloader functions the hosted XY Forever code calls, with the same call
// shapes (each source's stock<ADDRESS, R>(args...) through target/platform/hw.hpp fn<F>(ADDRESS)). Grouped by what
// they
// stand for: the USB CDC endpoint (a local TCP port), interrupt registration and reset,
// the SPI link (host/sim/link.cpp), B's stock storage client (each call one request to A, waiting
// without a bound as the stock RPC does), A's stock request executors, the yaffs device and
// its direct API (a host folder standing in for /yaffs2), the posix provider registry, and
// the boot partition (a host file: two partitions, the stock writer's commit-last order).
// A function the simulator does not stand in for ends the processor (crash), never guesses.
#include "runtime.hpp"
#include "boot_crypto.hpp"
#include "menu/usb_menu.hpp"
#include "link/managed_blob_link.hpp"
#include "platform/crc32.hpp"
#include "platform/packet_engine.hpp"
#define XYF_FAT_MKFS 1                                 // the sim's /fat32 image (stock_fat.ipp)
#include "../../native/fat_volume.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <map>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <vector>

namespace xyf { namespace packet_engine {
extern volatile uint32_t started, stopped; // packet_engine.cpp
}}
namespace xyf_sim {
namespace {
template<class F> F* function(uint32_t address) { return reinterpret_cast<F*>(host(address)); }

// ---- USB CDC endpoint (B): 127.0.0.1:port while the service has USB on ----------------------
int listener = -1, client = -1;
uint32_t replied_frames = 0;                             // requests B had taken when it last wrote to the host
uint32_t connections = 0;                                // opens and closes: an fd number may come back
void cdc_close_client(const char* why) {
    if (client < 0) return;
    close(client);
    client = -1;
    ++connections;
    shared->usb_held = 0;
    shared->usb_asked = 0;         // host/sim/clock.cpp: no reply held up by that host, or owed it
    replied_frames = xy_forever::usb_menu::result.frames;
    log("USB host %s", why);
}
void cdc_start() {
    if (listener >= 0) return;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    const int one = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(uint16_t(shared->port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof(a)) || listen(listener, 4))
        crash("USB endpoint 127.0.0.1:%d: %s", shared->port, strerror(errno));
    // --port 0: the port the system picked, kept for every later USB on (status: port; SO_REUSEADDR rebinds it even
    // when an outgoing connection took it as its local port meanwhile).
    if (!shared->port) {
        socklen_t size = sizeof(a);
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &size);
        shared->port = ntohs(a.sin_port);
    }
    fcntl(listener, F_SETFL, O_NONBLOCK);
    ++connections;
    shared->b_listening = 1;
    log("USB on: listening on 127.0.0.1:%d", shared->port);
}
void cdc_stop() {
    // The port goes first, as a detached device's does: once the host sees its connection drop, a
    // new one is refused until USB is on again (never accepted by a port about to close).
    shared->b_listening = 0;
    const bool on = listener >= 0;
    if (on) {
        close(listener);
        listener = -1;
        ++connections;
    }
    cdc_close_client("detached (USB off)");
    if (on) log("USB off");
}
void cdc_accept() {
    if (listener < 0) return;
    const int c = accept(listener, 0, 0);
    if (c < 0) return;
    cdc_close_client("replaced by a new connection");
    client = c;
    ++connections;
    shared->usb_sent = 0;
    fcntl(client, F_SETFL, O_NONBLOCK);
    const int one = 1;
    setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#ifdef SO_NOSIGPIPE // macOS; elsewhere SIGPIPE is ignored (runtime.cpp)
    setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}
// control "unplug" as our composite driver sees it (mtp_usb.cpp on_event 4): the connection ends, the count moves.
uint32_t cdc_resets_seen = 0;
int cdc_available() {
    if (shared->usb_bus_resets.load() != cdc_resets_seen) {
        cdc_resets_seen = shared->usb_bus_resets.load();
        cdc_close_client("unplugged (a bus reset)");
    }
    pollfd p[2] = {{listener, POLLIN, 0}, {client, POLLIN, 0}};
    if (ready(p, 2, 0) <= 0) return 0; // nothing new, as in most passes: one call, not two
    cdc_accept();
    if (client < 0) return 0;
    char probe;
    const ssize_t r = recv(client, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) cdc_close_client("closed the port");
    int n = 0;
    if (r <= 0 || ioctl(client, FIONREAD, &n) || n < 0) return 0;
    return n;
}
int cdc_read(uint8_t* out, uint32_t n) {
    if (client < 0) return 0;
    const ssize_t got = recv(client, out, n, MSG_DONTWAIT);
    if (got == 0) {
        cdc_close_client("closed the port");
        return 0;
    }
    if (got > 0) xyf_sim::active();
    return got > 0 ? int(got) : 0;
}
int cdc_write(const uint8_t* data, uint32_t n) {
    if (client < 0) return int(n);                     // nobody attached: the bytes are lost
    if (shared->stall_replies) return -1;              // as a serial IN urb that never completes
    uint32_t allowed = n;
    const int32_t pull = shared->cable_pull;
    if (pull > 0 && uint32_t(pull) < allowed) allowed = uint32_t(pull);
    const ssize_t sent = send(client, data, allowed, MSG_DONTWAIT);
    if (sent > 0) {
        xyf_sim::active();
        shared->usb_held = 0;
        shared->usb_asked = 0;
        shared->usb_sent += sent;
        replied_frames = xy_forever::usb_menu::result.frames;
    }
    if (sent < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            shared->usb_held = 1;
            return -1;
        }   // until the host reads
        cdc_close_client("went away");
        return int(n);
    }
    if (pull > 0) {
        shared->cable_pull = pull - int32_t(sent);
        if (pull - int32_t(sent) <= 0) {
            shared->cable_pull = 0;
            log("fault: cable pulled after %d bytes of a reply", int(sent));
            cdc_close_client("lost (cable pulled)");
            return int(n);
        }
    }
    return int(sent);
}

// ---- interrupts -------------------------------------------------------------------------
void irq_register(uint32_t id, uint32_t handler, uint32_t context) {
    const uint32_t index = id + 1;
    w8(0x11b00ac4u + id, uint8_t(index));
    w32(0x11b008d0u + index * 4, handler);
    w32(0x11b005d4u + index * 8, context);
    w32(0x20004800u + id * 8, r32(0x20004800u + id * 8) | 5u);
}
void irq_unregister(uint32_t id) {
    w8(0x11b00ac4u + id, 0);
    w32(0x20004800u + id * 8, 0);
}

void blob_changed(const std::string& where); // stock_find.ipp
void search_blobs(const std::string& where);
#include "stock_files.ipp"
#include "stock_find.ipp"                              // A's final-link guard: the yaffs lookup
#include "stock_fat.ipp"                               // /fat32's provider and eMMC

// yaffs device construction (889f963e): the fresh device shape cold_storage checks, allocated at
// the stock heap's break and linked into the retained device list (sentinel 0x11907f8c).
uint32_t construct(uint32_t name) {
    const uint32_t context = 0x88a65bf8u, brk = r32(context + 12), device = brk;
    w32(context + 12, brk + ((0xe94u + 7u) & ~7u));
    memset(host(device), 0, 0xe94);
    static const uint32_t shape[][2] = {
        {0x00, 0},           {0x04, 1},           {0x08, 0x1000},      {0x0c, 0x80},        {0x14, 0},
        {0x18, 0x11ff},      {0x1c, 5},           {0x20, 10},          {0x28, 1},           {0x30, 1},
        {0x34, 1},           {0x3c, 1000},        {0x7c, 1},           {0x80, media_write}, {0x84, 0x88a345f4u},
        {0x88, 0x88a34522u}, {0x8c, 0x88a34348u}, {0x90, 0x88a3434au}, {0x94, 0x88a3434eu}, {0xa0, 0x889f9524u},
        {0x54, 0x889fb350u}};
    for (auto& s : shape) w32(device + s[0], s[1]);
    w32(device, name);
    const uint32_t sentinel = 0x11907f8cu, node = device + 0xb4, tail = r32(sentinel + 4);
    w32(node, sentinel);
    w32(node + 4, tail);
    if (tail == sentinel) w32(sentinel, node);
    else w32(tail, node);
    w32(sentinel + 4, node);
    yaffs_device = device;
    return device;
}
// The folders of unlinked and deleted objects (+0xdbc, +0xdc0): empty.
const uint32_t empty_folders = 0x8aa5a000u;
void mount_time(std::atomic<int32_t>& slow, const char* what) {
    if (const int32_t ms = slow.load()) { // ends early once the fault is cleared
        log("fault: the %s takes %d ms", what, ms);
        for (const uint64_t end = device_cycles() + uint64_t(ms) * 400000u; device_cycles() < end && slow.load();)
            idle_pause(end);
    }
}
void rw_mount_time() { mount_time(shared->rw_mount_ms, "read-write mount"); }
// XY Forever asks it before a change between read-only and read-write in place: the last stock call it sees of one to
// read-write, so that takes rw_mount_ms and counts as a mount here; an armed fail_mount leaves it to the real mount.
int busy() {
    if (any_open() || (read_only() && shared->fail_mount.load() > 0)) return 1;
    if (read_only()) {
        rw_mount_time();
        ++shared->rw_mounts;
    }
    return 0;
}
int mount(uint32_t device, int read_only_mount) {
    if (device != yaffs_device || r32(device + 0xe4)) return fail(16);
    const int32_t failing = shared->fail_mount;
    if (failing > 0 && (shared->fail_mount = failing - 1) == 0) {
        log("fault: yaffs mount failed");
        return fail(5);
    }
    if (!read_only_mount) rw_mount_time();
    if (read_only_mount && shared->needs_repair.load()) { // the scan wants to repair (erase)
        const uint32_t gate = r32(device + 0x88);
        if (gate >= 0xc0000000u) function<int()>(gate)();      // a deny gate: called as the media would
        else media_change("repair erase on a read-only mount");
        log("yaffs: no checkpoint (unclean shutdown): the read-only mount needs a repair and fails");
        return fail(5);
    }
    if (!read_only_mount) media_change("read-write mount");
    if (shared->rw_open.exchange(0)) shared->unsaved = 1;
    const bool unclean = shared->unsaved.load() != 0;
    if (unclean) {
        ++shared->unclean_mounts;
        log("yaffs: the last read-write mount was never unmounted (no checkpoint): a full scan on the device");
        mount_time(shared->scan_ms, "scan");
    }
    if (!read_only_mount) {
        shared->rw_open = 1;
        ++shared->rw_mounts;
    }
    blobs_mounted();
    w32(device + 0xe4, 1);
    w32(device + 0xe8, read_only_mount ? 1 : 0);
    w32(device + 0xec, unclean ? 0 : 1);
    for (uint32_t slot : {0xdbcu, 0xdc0u}) { // the unlinked and deleted folders: empty
        const uint32_t folder = empty_folders + slot;
        w32(folder + 0x68, folder + 0x68);
        w32(device + slot, folder);
    }
    if (!read_only_mount) { // the stock mount fills only empty tag slots
        if (!r32(device + 0x9c)) w32(device + 0x9c, 0x88a0310cu);
        if (!r32(device + 0xa8)) w32(device + 0xa8, 0x88a030fau);
    }
    return 0;
}
// The checkpoint, by an unmount or a sync; false: the test hook's failure (while set).
bool checkpoint(uint32_t device) {
    if (shared->fail_unmount.load()) {
        log("fault: yaffs unmount failed");
        return false;
    }
    if (!read_only()) {
        if (const int32_t ms = shared->unmount_ms.load()) {           // ends early once the fault is cleared
            log("fault: the checkpoint takes %d ms", ms);
            for (const uint64_t end = device_cycles() + uint64_t(ms) * 400000u;
                 device_cycles() < end && shared->unmount_ms.load();)
                idle_pause(end);
        }
        if (shared->no_checkpoint.load()) { // stock: no error, +0xec 0
            log("fault: no room for yaffs's checkpoint");
            w32(device + 0xec, 0);
            shared->needs_repair = 1;
            return true;
        }
        media_change("read-write unmount (checkpoint)");
        shared->rw_open = shared->unsaved = 0;
        if (shared->needs_repair.exchange(0)) log("yaffs: repaired; the checkpoint is written");
        w32(device + 0xec, 1);
        w32(device + 0x10c, 16); // its last page is written
    }
    return true;
}
// The end of a read-write mount's scan, called alone after a read-only one's. Its folders are always empty here.
int scan_end(uint32_t device, const char* what) {
    if (device != yaffs_device || !r32(device + 0xe4) || read_only() || r32(device + 0xec))
        crash("yaffs: the end of a read-write scan on a volume not scanned, or read-only");
    if (r32(device + 0x80) != media_write) crash("yaffs: the end of a read-write scan behind a deny gate");
    media_change(what);
    return 0;
}
int sync(uint32_t device, int with_checkpoint) {
    if (device != yaffs_device || !r32(device + 0xe4)) return fail(22);
    if (read_only() || !with_checkpoint) crash("yaffs sync without a checkpoint");
    return checkpoint(device) ? 0 : fail(5);
}
int unmount(uint32_t device) {
    if (device != yaffs_device || !r32(device + 0xe4)) return fail(22);
    if (any_open()) return fail(16);
    if (!checkpoint(device)) return fail(5);
    blobs_mounted();
    w32(device + 0xe4, 0); // read-write: the checkpoint is written here (no-op)
    return 0;
}

// ---- the posix layer on A (the stock provider registry, then yaffs) --------------------------
bool provider() { return r32(0x8803f6bcu) != r32(0x8803f6c0u); }
void register_provider(uintptr_t object, uint32_t name) {
    const uint32_t table = 0x88b189c0u;                // as the device showed it
    if (provider()) {                                  // another provider (/fat32) after yaffs: appended
        const uint32_t end = r32(0x8803f6c0u);
        w32(end, device(object));
        w32(end + 4, name);
        w32(0x8803f6c0u, end + 8);
        w32(0x8803f6c4u, end + 8);
        return;
    }
    w32(table, device(object));
    w32(table + 4, name);
    w32(0x8803f6bcu, table);
    w32(0x8803f6c0u, table + 8);
    w32(0x8803f6c4u, table + 8);
}
int posix_open(const char* path, uint32_t flags) {      // newlib flags: "wb" = 0x8301 (write, 0x200, 0x100)
    if (!provider()) return fail(19);
    if (fat_path(path)) return fat_open(path, flags);
    const bool write = (flags & 3u) != 0, create = (flags & 0x300u) != 0;
    return open_file(path, write, create, create, false);
}
void finish(uint32_t request, int result) {
    w32(request + 0x10, uint32_t(result));
    w32(request + 0x14, result < 0 ? uint32_t(last_error) : 0);
    a_respond(request);
}

// ---- boot partition (A executors and role-dispatched stock writer) -----------------------------------------
const uint32_t erase_block = 0x10000u;                 // trim unit (bytes)
int bootpart() { // opened once per processor start (a test rewrites it in place)
    static int fd = -1;
    if (fd < 0 && (fd = open(shared->bootpart, O_RDWR | O_CREAT, 0644)) < 0)
        crash("boot partition %s: %s", shared->bootpart, strerror(errno));
    return fd;
}
bool sectors_io(bool write, uint32_t sector, uint32_t count, uint8_t* data) {
    if (selected != 1 && selected != 2) return false;
    const uint64_t at = uint64_t(sector) * 512u, bytes = uint64_t(count) * 512u;
    if (at + bytes > shared->capacity) return false;
    const int fd = bootpart();
    const off_t offset = off_t((selected - 1) * uint64_t(shared->capacity) + at);
    ssize_t n;
    int error = 0;
    if (write && shared->fail_write > 0 && write_fault(0, error)) return false; // fault hook
    if (write) n = pwrite(fd, data, bytes, offset);
    else {
        memset(data, 0, bytes);
        n = pread(fd, data, bytes, offset);
        if (n >= 0) n = ssize_t(bytes);
    }
    if (write && n == ssize_t(bytes)) storage_op_done();
    return n == ssize_t(bytes);
}
bool trim(uint32_t block) {
    std::vector<uint8_t> zero(erase_block, 0);
    const uint32_t first = block * (erase_block / 512u);
    const uint32_t count = first * 512u < shared->capacity ? (shared->capacity - first * 512u) / 512u : 0;
    return count && sectors_io(true, first, count < erase_block / 512u ? count : erase_block / 512u, zero.data());
}

// B: one stock log line to the hooked sinks (usb_menu's install log), as 11a01d96 does.
void stock_log(const char* text) {
    if (r32(0x11b00074u) < 3) return;
    char line[160];
    line[0] = line[1] = line[2] = line[3] = 1; // 4 binary time bytes (never zero: a zero time byte empties the line)
    snprintf(line + 4, sizeof(line) - 4, "mmc_tools.cpp: %s", text);
    for (uint32_t i = 0; i != 4; ++i)
        if (const uint32_t sink = r32(0x8803d06cu + 4 * i)) {
            if (sink < 0xc0000000u) continue; // a stock sink: not hosted
            function<void(int, const char*)>(sink)(3, line);
        }
}
// The writer's key from the OTP (88a06a0c), its header where the 1.2.1 image keeps them, the boot_fault hook.
bool boot_key(uint8_t* key) {
    if (!role || shared->otp_length[3] != 16 || shared->otp_length[4] != 16) return false;
    memcpy(key, shared->otp_field[3], 16);
    memcpy(key + 16, shared->otp_field[4], 16);
    return true;
}
void boot_header(const uint8_t* header) { memcpy(host(0x11802920u), header, 512); }
bool boot_fault(int32_t kind) { return shared->boot_fault == kind; }
#include "stock_boot.ipp"

#include "stock_executors.ipp" // A's stock request executors
}

void storage_op_done() {
    ++shared->storage_ops;
    const int32_t left = shared->cut_after;
    if (left > 0 && (shared->cut_after = left - 1) == 0) {
        log("fault: power cut armed: cutting after this storage operation");
        Message m = {message_magic, k_event, 0, 0, e_cut, 0, 0, 0, 0, 0, 0};
        send_message(m, 0);
        for (;;) idle_pause(0, true); // the board cuts the power
    }
    const int32_t hold = shared->hold_after;
    if (hold > 0 && (shared->hold_after = hold > 1 ? hold - 1 : -1) < 0) {
        wake(2); // an advance is answered now
        while (shared->hold_after < 0) usleep(200); // not idle: the clock stands still too
    }
}
#include "stock_otp.ipp"

bool hardlink_name(const char* file, const char* name) {
    const std::string root = std::string(shared->root) + "/", from = root + file, to = root + name;
    if (link(from.c_str(), to.c_str())) return false;
    add_name(from, to);
    return true;
}

int cdc_fd() { return client >= 0 ? client : listener; }
int cdc_next_fd() { return client >= 0 ? listener : -1; }
uint32_t cdc_connection() { return connections; }
bool cdc_request() { return xy_forever::usb_menu::result.frames != replied_frames; }

// A's stock bootloader (host/sim/boot.cpp) after a reset: it serves the boot-partition layer B's
// bootloader uses through the same stock executors (select, sector reads). Other requests: the
// bootloader's own answer is not modelled [U]; they get -1 (ENODEV) so nothing waits on them.
void a_boot_request(uint32_t request) {
    const uint32_t cls = r32(request), op = r8(request + 5);
    log("A's bootloader: class %08x op %02x argument %08x", cls, op, r32(request + 8));
    if (cls == cls_partition && op == 0x18) return executor(0x889f76cau, request);
    if (cls == cls_sector && (op == 0x11 || op == 0x12)) return executor(0x889f6b7cu, request);
    log("A's bootloader: class %08x op %02x not modelled: answered -1", cls, op);
    last_error = 19;
    finish(request, -1);
}

uint32_t usb_bus_resets() { return shared->usb_bus_resets.load(); } // (usb_menu_entry.cpp usb_connection)
uint32_t ask() { return shared->ask.load() ? 1u : 0u; } // --ask (usb_menu_entry.cpp confirm_on)
// log_open_passes N: the menu log's file, written during a plan's job, stays open N more menu passes (a slow write).
bool log_kept_open() {
    static int32_t passes = 0;
    if (passes++ < shared->log_open_passes.load()) return true;
    passes = 0;
    return false;
}
uint64_t stock_call(uint32_t address, const uint64_t* a, unsigned count) {
    (void)count;
    host_poll();
    auto u = [a](unsigned i) { return uint32_t(a[i]); };
    auto p = [a](unsigned i) { return reinterpret_cast<void*>(uintptr_t(a[i])); };
    auto s = [a](unsigned i) { return static_cast<const char*>(reinterpret_cast<void*>(uintptr_t(a[i]))); };
    switch (address) {
    case 0x11a049aau:
    case 0x11a04b42u:
    case 0x11a04b88u:
    case 0x11a04c80u: return ble_serial(address, a);
    // USB (B)
    case 0x88a35044u: cdc_start(); return 0;
    case 0x88a34fecu: cdc_stop(); return 0;
    case 0x88a12c7cu: w32(0x880734c0u, u(1)); return 0;
    case 0x88a13328u: return uint64_t(int64_t(cdc_available()));
    case 0x88a1334au: return uint64_t(int64_t(cdc_read(static_cast<uint8_t*>(p(1)), u(2))));
    case 0x88a132f6u: return uint64_t(int64_t(cdc_write(static_cast<const uint8_t*>(p(1)), u(2))));
    // interrupts, reset
    case 0x88a30798u: irq_register(u(0), u(1), u(2)); return 0;
    case 0x88a319fau: return 0;
    case 0x11a03518u: // always completes: B's hang is in its boot
        log("stock reset");
        exit_processor(exit_reset);
    // a message to the PSoC, not waited for (battery.cpp)
    case 0x11a070c0u: psoc_message(u(1), static_cast<const uint8_t*>(p(2)), u(3)); return 0;
    // SPI driver setup and teardown (peer_services.cpp master_setup / slave_setup / end)
    case 0x889f533au:
    case 0x889f53aeu:
    case 0x889f537au:
    case 0x889f52f4u:
    case 0x889f4e3eu:
    case 0x889f52c0u:
    case 0x11a04f78u:
    case 0x889f5db0u:
    case 0x889f626cu:
    case 0x889f4f10u: return 0;
    case 0x88a304c4u:
    case 0x88a3046cu: return 0;
    case 0x889f5010u: // DMA channel interrupts of the link
        if (role) {
            irq_register(0x26, 0x889f4f5eu, u(0));
            irq_register(0x24, 0x889f4fa2u, u(0));
        } else {
            irq_register(0x2e, 0x889f4f5eu, u(0));
            irq_register(0x2c, 0x889f4fa2u, u(0));
        }
        return 0;
    case 0x889f562eu:
    case 0x889f5e38u: { // master / slave close
        if (role) b_link_closed();
        const uint32_t d = u(0), spi = r32(d + 8);
        const uint32_t ids[2][4] = {{0x2e, 0x2c, 0x2d, 0x2f}, {0x26, 0x24, 0x25, 0x27}};
        for (uint32_t id : ids[role ? 1 : 0]) irq_unregister(id);
        w32(spi, 0);
        w32(r32(d + 0xc) + 8, 0);
        w32(r32(d + 0x10) + 8, 0);
        return 0;
    }
    // link requests (session builders and submit; A's answer)
    case 0x889f4e82u: b_build(p(0), 0, u(1), u(2), 0, 0, 0, 0, 0, 0); return 0;
    case 0x889f65a4u: b_build(p(0), 0, u(1), 0, 0, 0, 0, 0, 0, 0); return 0;
    // the stock request builders (the session's and B's file client: file_client.cpp), with
    // the stock argument layout: partition (req, op, a0, a1 -> +0x18, a2 -> +0x1c), sector (req, op,
    // sector, count, 0, out, bytes), path (req, op, path, a0, a1), query (req, op, path, 0, 0, out,
    // bytes), read (req, 0x2a, fd, count, out, 0x1000), write (req, 0x2b, fd, count, data, count),
    // readdir (req, 0x2f, folder, 0, out, 0x10c; our page request: its word instead of 0)
    case 0x889f87d4u: b_build(p(0), cls_partition, u(1), u(2), u(3), u(4), 0, 0, 0, 0); return 0;
    case 0x889f8872u: b_build(p(0), cls_sector, u(1), u(2), u(3), 0, 0, 0, p(5), u(6)); return 0;
    case 0x889f8d22u: {
        b_build(p(0), cls_path, u(1), u(3), 0, 0, s(2), uint32_t(strlen(s(2)) + 1), 0, 0);
        return 0;
    }
    case 0x889f8e36u: b_build(p(0), cls_query, u(1), 0, 0, 0, s(2), uint32_t(strlen(s(2)) + 1), p(5), u(6)); return 0;
    case 0x889f6c5cu: b_build(p(0), cls_read, u(1), u(2), 0, u(3), 0, 0, p(4), u(3)); return 0;
    case 0x889f8c10u: b_build(p(0), cls_write, u(1), u(2), u(3), 0, p(4), u(5), 0, 0); return 0;
    case 0x889f88acu: b_build(p(0), cls_sector, u(1), u(2), u(3), 0, 0, 0, p(4), u(5)); return 0;
    case 0x11a0060cu: b_submit(p(1)); return 0;
    case 0x889f6508u: a_respond(u(1)); return 0;
    // A's own posix calls (they reach yaffs on role 0). B's stock posix client (889f869e ->
    // 889f7b12, an unbounded wait) is no longer called: on B these end the processor.
    case 0x889f3b50u: // posix open
        if (role) crash("B called the stock posix open (B uses its own timed file client)");
        return uint64_t(int64_t(posix_open(s(1), u(2))));
    case 0x889f3516u: // posix stat
        if (role) crash("B called the stock posix stat (B uses its own timed file client)");
        if (fat_path(s(0))) return uint64_t(int64_t(fat_stat(s(0), static_cast<uint8_t*>(p(1)))));
        return uint64_t(int64_t(stat_record(s(0), static_cast<uint32_t*>(p(1)))));
    case 0x889f44f4u: // posix closedir
        if (role) crash("B called the stock posix closedir (B uses its own timed file client)");
        return uint64_t(int64_t(fat_folder(u(0)) ? fat_closedir(u(0)) : close_directory(u(0))));
    case 0x889fa2beu: // yaffs lookup (A's final-link guard)
        if (role) crash("B called the yaffs lookup (A's only)");
        return find_object(u(0), s(1), int(u(2)), static_cast<uint32_t*>(p(4)), static_cast<int*>(p(5)),
                           static_cast<int*>(p(6)));
    case 0x88a0199au: // yaffs object creator: a hardlink (managed content only)
        if (role || u(0) != 4 || u(3) || u(4) || u(5) || u(7) || u(8)) crash("bad hardlink creator operands");
        return create_managed_alias(u(1), s(2), u(6));
    case 0x889fa834u:                                   // yaffs rename
        if (role) crash("B called the yaffs rename (A's only)");
        return uint64_t(int64_t(rename_found(s(0), s(1))));
    case 0x88a0145eu: // an object's name
        if (role) crash("B called the yaffs name reader (A's only)");
        object_name(u(0), static_cast<char*>(p(1)), u(2));
        return 0;
    case 0x88a00f26u: // an object's header loaded
        if (role) crash("B called the yaffs object loader (A's only)");
        blob_name(u(0));
        load_blob(u(0));
        return 0;
    case 0x889fa848u: // an object's stat record
        if (role) crash("B called the yaffs object stat (A's only)");
        return uint64_t(int64_t(object_stat(u(0), static_cast<uint32_t*>(p(1)))));
    case 0x889f285au: // posix close
        if (role) crash("B called the stock posix close (B uses its own timed file client)");
        return uint64_t(int64_t(fat_handle(int(u(0))) ? fat_close(int(u(0))) : close_file(int(u(0)))));
    // the bootloader's eMMC sector calls, A's /fat32 only (storage_server::a_side::fat_sectors)
    case 0x88a08558u:
    case 0x88a08574u:
    case 0x88a08566u:
    case 0x88a08582u: {
        if (role) crash("B called the bootloader's eMMC sector calls (A's only)");
        const bool run = address == 0x88a08574u || address == 0x88a08582u;
        return uint64_t(int64_t(fat_sectors(address == 0x88a08566u || address == 0x88a08582u, u(0),
                                            static_cast<uint8_t*>(p(1)), run ? u(2) : 1)));
    }
    // Role-dispatched stock boot-partition wrappers (A local MMC, B synchronous RPC).
    case 0x889f65f0u: return boot_capacity();
    case 0x88a06a7eu:
        if (u(2)) crash("stock writer callback is not hosted (call with R2=0)");
        if (!xyf::packet_engine::started) crash("the menu never started the packet engine");
        if (!xyf::packet_engine::holds) crash("the stock writer without a packet_engine::Hold");
        if (!xyf::packet_engine::stopped) crash("the stock writer without packet_engine::stop");
        return stock_writer(static_cast<uint8_t*>(p(0)), u(1));
    case 0x889f683cu: return boot_select(u(0));
    case 0x889f6a6au: return boot_read(u(0), static_cast<uint8_t*>(p(1)), 1);
    case 0x889f6abeu: return boot_read(u(0), static_cast<uint8_t*>(p(1)), u(2));
    // A: provider registration, executors
    case 0x889f3910u: register_provider(uintptr_t(a[0]), u(1)); return 0;
    case 0x889f76cau:
    case 0x889f6feau:
    case 0x889f6cd6u:
    case 0x889f6dcau:
    case 0x889f6b7cu:
    case 0x889f72e4u:
        keep_blob_objects();
        object_paths.clear();
        executor(address, u(0));
        return 0; // lookup objects live for one request
    // A: yaffs device and direct API (cold_storage.cpp)
    case 0x889f963eu: return construct(u(0));
    case 0x889fae2eu: return uint64_t(int64_t(mount(u(0), int(u(2)))));
    case 0x889faf3cu: return uint64_t(int64_t(sync(u(0), int(u(2)))));
    case 0x889faffau: return uint64_t(int64_t(busy()));
    case 0x88a00c90u: return uint64_t(int64_t(scan_end(u(0), "deleted objects' end")));
    case 0x88a00d00u: return uint64_t(int64_t(scan_end(u(0), "hanging objects' move")));
    case 0x889fb02cu: return uint64_t(int64_t(unmount(u(0))));
    case 0x889fbfe6u: {
        const uint32_t f = u(1); // yaffs flags: 1 write, 2 read-write, 0x40 create, 0x200 trunc
        const uint32_t mode = (f & 0x40u) ? u(2) : 0644;                   // a new file gets the caller's mode
        if ((f & 0x41u) == 0x41u && shared->fail_write_open.load() > 0) { // test hook: a sealed file B writes
            --shared->fail_write_open;
            log("fault: A's create for writing failed (EBADF)");
            return uint64_t(int64_t(fail(9)));
        }
        return uint64_t(
            int64_t(open_file(s(0), (f & 3u) != 0, (f & 0x40u) != 0, (f & 0x200u) != 0, (f & 0x80u) != 0, mode)));
    }
    case 0x889fb928u: return uint64_t(int64_t(read_file(int(u(0)), static_cast<uint8_t*>(p(1)), u(2))));
    case 0x889fbb0cu: return uint64_t(int64_t(write_file(int(u(0)), static_cast<const uint8_t*>(p(1)), u(2))));
    case 0x889fb6fau: return uint64_t(int64_t(close_file(int(u(0)))));
    case 0x889fb50cu: return open_directory(s(0));
    case 0x889fb5e6u: {
        const uint32_t e = next_entry(u(0));
        return e ? uint64_t(reinterpret_cast<uintptr_t>(host(e))) : 0;
    }
    case 0x889fbffcu: return uint64_t(int64_t(close_directory(u(0))));
    case 0x889f9982u: return uint64_t(int64_t(-last_error));
    // Each processor's boot ROM (target/platform/otp_keys.cpp), with independent fields/state.
    case 0x04000054u:
        rom_otp_failure();
        rom_otp_initialised = true;
        return 0;
    case 0x04000048u: return rom_otp_read(u(0), static_cast<uint8_t*>(p(1)));
    }
    crash("stock function %08x is not simulated", address);
}
uint32_t kept_device(bool set) {
    if (set) yaffs_device = shared->kept_device.load();
    else shared->kept_device = yaffs_device;
    return yaffs_device;
}
}
