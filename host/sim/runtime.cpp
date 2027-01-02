// XY Forever device simulator: emulated memory, the board (power, processors, the link
// relay with fault injection, the control port) and each processor's run.
#include "runtime.hpp"
#include "placement.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <mutex>
#include <new>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/event.h>
#else
#include <sys/syscall.h>
#endif
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <deque>
#include <thread>
#include <map>
#include <vector>

namespace xyf_sim {
Shared* shared = 0;
uintptr_t memory_base = 0;
uint8_t window_has[4096];
int role = -1;
int link_fd = -1;

// ---- memory -----------------------------------------------------------------------------
namespace {
struct Region {
    uint32_t begin, end;
};
const Region regions[] = {
    // whole MiB each (window_has)
    {0x08000000u, 0x08100000u},     // L2
    {0x11800000u, 0x11c00000u},     // L1 data and instruction
    {0x1fc00000u, 0x1fd00000u},     // core MMRs
    {0x20000000u, 0x20100000u},     // system MMRs
    {0x80000000u, 0x90000000u},     // SDRAM (last: shared per processor)
};
const unsigned sdram = sizeof(regions) / sizeof(regions[0]) - 1;
uintptr_t base = 0;
const uint32_t fake_base = 0xc0000000u, slot_bits = 20, slots = 1024;
uintptr_t slot_host[slots];
unsigned slot_count = 0;
std::mutex slot_lock;

void map_region(const Region& r, int fd) {
    void* want = reinterpret_cast<void*>(base + r.begin);
    void* got = fd < 0 ?
                    mmap(want, r.end - r.begin, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0) :
                    mmap(want, r.end - r.begin, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    if (got != want) {
        fprintf(stderr, "xyf_sim: cannot map %08x\n", r.begin);
        _exit(exit_crash);
    }
}
void ensure() {
    if (base) return;
    void* window = mmap(0, size_t(1) << 32, PROT_NONE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (window == MAP_FAILED) {
        fprintf(stderr, "xyf_sim: no address window\n");
        _exit(exit_crash);
    }
    base = reinterpret_cast<uintptr_t>(window);
    for (const Region& r : regions) map_region(r, -1);
    memory_base = base;
    for (const Region& r : regions) memset(window_has + (r.begin >> 20), 1, (r.end - r.begin) >> 20);
}
}
bool mapped(uint32_t address, uint32_t bytes) {
    for (const Region& r : regions)
        if (address >= r.begin && address <= r.end && bytes <= r.end - address) return true;
    return false;
}
void* host_mapped(uint32_t address) {
    ensure();
    if (address >= fake_base) {
        const uint32_t slot = (address - fake_base) >> slot_bits;
        if (slot < slot_count) return reinterpret_cast<void*>(slot_host[slot] + (address & ((1u << slot_bits) - 1)));
    } else if (mapped(address, 1)) return reinterpret_cast<void*>(base + address);
    crash("device code used unmapped address %08x", address);
}
uint32_t device(uintptr_t p) {
    ensure();
    if (!p) return 0;
    if (p >= base && p - base < (uintptr_t(1) << 32)) return uint32_t(p - base);
    std::lock_guard<std::mutex> hold(slot_lock);
    const uintptr_t page = p & ~((uintptr_t(1) << slot_bits) - 1);
    for (unsigned i = 0; i != slot_count; ++i)
        if (slot_host[i] == page) return fake_base + (i << slot_bits) + uint32_t(p - page);
    if (slot_count == slots) crash("fake address window full");
    slot_host[slot_count] = page;
    return fake_base + (slot_count++ << slot_bits) + uint32_t(p - page);
}
uint32_t r32(uint32_t a) { return *static_cast<volatile uint32_t*>(host(a)); }
void w32(uint32_t a, uint32_t v) { *static_cast<volatile uint32_t*>(host(a)) = v; }
uint8_t r8(uint32_t a) { return *static_cast<volatile uint8_t*>(host(a)); }
void w8(uint32_t a, uint8_t v) { *static_cast<volatile uint8_t*>(host(a)) = v; }
void reset_private_memory() {
    ensure();
    for (unsigned i = 0; i != sdram; ++i) map_region(regions[i], -1);
}
void attach_sdram(int fd) {
    ensure();
    map_region(regions[sdram], fd);
}

uint32_t stack_pointer() { return 0x8ab88200u; } // module stack (WIDE layout: WIDE_STACK + 0x200), below XYF_STACK_END

// From here on it hears nothing, and the clock waits until the board has seen it end.
void processor_ends() {
    shared->ended[role] = 1;
    shared->ring[role].up = 0;
}
void log(const char* format, ...) {
    char text[600];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    // Host time, then device time (host/sim/clock.cpp): a slow host shows in the first only.
    fprintf(stderr, "[sim %s %8.3f d%9.3f] %s\n",
            role == 0 ? "A" :
            role == 1 ? "B" :
                        "board",
            double(now_us() % 100000000u) / 1e6, shared ? double(shared->clock_ns.load()) / 1e9 : 0.0, text);
}
void crash(const char* format, ...) {
    char text[600];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    fprintf(stderr, "[sim %s] CRASH: %s\n", role == 0 ? "A" : role == 1 ? "B" : "board", text);
    fflush(stderr);
    if (role >= 0) processor_ends();
    _exit(exit_crash);
}
void exit_processor(int code) {
    fflush(stderr);
    processor_ends();
    _exit(code);
}

}

#include "boot/hand_over.hpp"
namespace xy_forever { namespace hand_over {
void go() { xyf_sim::hand_over_leave(); }
}}
namespace xyf_sim {
uint32_t hand_over_fault() { return uint32_t(shared->hand_over_fault.load()); }
// The stub's stand-in: the record as the stub leaves it. The loader, the caches and the predictor are not modelled.
void hand_over_leave() {
    namespace ho = xy_forever::hand_over;
    if (shared->hand_over_halt.load() == role + 1) {
        log("fault: the loader hangs after the commit");
        exit_processor(exit_halt);
    }
    ho::Record& r = ho::record();
    uint32_t low, high;
    cycles(low, high);
    r.stub_low = r.jump_low = low;
    r.stub_high = r.jump_high = high;
    r.entry = ho::entry_at;
    r.state = ho::st_jumped;
    if (role == 0) kept_device(false);
    kept_clock(false);
    uint8_t* to = shared->kept[role];
    for (unsigned i = 0; i != sdram; ++i) {
        memcpy(to, host(regions[i].begin), regions[i].end - regions[i].begin);
        to += regions[i].end - regions[i].begin;
    }
    log("hand-over: this processor starts again with its memory as it is");
    exit_processor(exit_hand_over);
}
void restore_private() {
    const uint8_t* from = shared->kept[role];
    for (unsigned i = 0; i != sdram; ++i) {
        memcpy(host(regions[i].begin), from, regions[i].end - regions[i].begin);
        from += regions[i].end - regions[i].begin;
    }
}
}

// ---- processors ---------------------------------------------------------------------------
extern "C" void xy_forever_file_boot();
extern "C" volatile uint32_t xy_forever_storage_image_loaded;
extern "C" void xy_forever_no_image();
namespace xyf_sim {
void cold_state(int role, bool power_on, bool play); // host/sim/devices.cpp
void load_stock(bool fresh, bool fresh_sdram); // host/sim/devices.cpp
void read_stock(); // host/sim/devices.cpp
void processor(int which, int fd, int sdram_fd, bool fresh_sdram, bool power_on, bool handed) {
    role = which;
    link_fd = fd;
    if (which == 0) { // A's stock entry runs from the user area again
        if (const int32_t left = shared->partition.exchange(0)) log("A resets with boot partition %d selected", left);
    }
    signal(SIGPIPE, SIG_IGN);
    reset_private_memory();
    attach_sdram(sdram_fd);
    if (handed) {
        restore_private();
        kept_clock(true);
        otp_start();
        if (which == 0) kept_device(true);
    } else {
        load_stock(true, fresh_sdram);
        cold_state(which, power_on, power_on && shared->play.load());
    }
    host_start();
    link_start();
    // Power-on stands for the stock bootloader's normal boot (it loaded XY Forever); after a reset
    // the bootloader stand-in runs its side of the boot first (host/sim/boot.cpp; it may never return).
    if (power_on && which == 1) power_on_image();
    if (!power_on && !handed) {
        stock_bootloader();
        load_stock(false, false);
        cold_state(which, false, false); // the retained state its teardown leaves
        host_start();
    }
    log("cold entry (%s)", power_on ? "power-on" : handed ? "hand-over" : "reset");
    xy_forever_file_boot(); // cold.cpp: the boot decision
    if (xy_forever::hand_over::decided()) xy_forever::hand_over::go();
    if (xy_forever_storage_image_loaded == 1) {
        log("committed: would start the OS image now (the simulator stops this processor)");
        if (which == 1) os_loaded();
        exit_processor(exit_os);
    }
    xy_forever_no_image(); // cold.cpp: no image, halt until a power cycle
    log("halted (no image): needs a power cycle");
    exit_processor(exit_halt);
}
}

// ---- board --------------------------------------------------------------------------------
namespace {
using namespace xyf_sim;
struct Proc {
    pid_t pid = 0;
    int fd = -1; // board end of its link
    std::string state = "off"; // off, running, halted, os, crashed, resetting
    int boots = 0;
    uint64_t restart_at = 0; // us; 0 = none
    std::vector<uint8_t> in; // partial message
};
Proc procs[2];
int sdram_fds[2] = {-1, -1};
bool sdram_fresh[2] = {true, true}; // all zeros: never started on since made or cleared (load_stock skips zero runs)
struct Pending {
    uint64_t at;
    Message m;
    std::vector<uint8_t> body;
};
std::deque<Pending> to_a; // delayed B -> A messages (A slow)
void clear_delayed() {
    to_a.clear();
    shared->a_delayed = 0;
}
int control_fd = -1;
std::vector<int> clients;
std::vector<std::string> client_in;
int power_ons = 0;
uint64_t cut_pending = 0;
const char* names[2] = {"A", "B"};
// Raw requests to A sent by the board itself, as if from B but past B's own checks:
// A must refuse every brick path on its own. Their answers stay here; B never sees them.
struct Injected {
    bool done;
    uint32_t result, error, body;
};
std::map<uint32_t, Injected> injected;
uint32_t inject_count = 0;
uint64_t board_start_us = 0;
int64_t reset_ms[2] = {-1, -1}; // device clock (ms) of the last resets
// [U] bootloader start times: A's (a_boot_ms, 300) comes first after a REBOOT's 100 ms stagger (REBOOTs
// work on the device) and outlasts B's 250 ms keepalive interval (else B loses the link).
const int32_t b_boot_ms = 400;
// The longest A was ahead of B in a restart that worked on the OP-XY; 1.4 s froze (2026-11-14).
const int32_t boot_a_window_ms = 150;
// Both at once, in no order, works too: every dry run on the OP-XY (68 by 2027-01-01).
const int32_t boot_together_ms = 10;
uint64_t board_us() { return shared->clock_ns.load() / 1000u; } // the device clock: host/sim/clock.cpp
int64_t board_ms() { return int64_t(shared->clock_ns.load() / 1000000u); }

// Each processor's SDRAM: POSIX shared memory, unlinked at once. Memory, not a file: a sparse file's pages cost the
// filesystem at every fault and every clear. The board's own view (sdram_view) serves control's greet and peek.
uint8_t* sdram_view[2] = {0, 0};
const size_t sdram_bytes = 0x10000000;
void make_sdram(int which) {
    static unsigned made = 0;
    char name[64];
    snprintf(name, sizeof(name), "/xyfsim-%d-%u", int(getpid()), made++);
    const int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) crash("SDRAM: %s", strerror(errno));
    shm_unlink(name);
    if (ftruncate(fd, off_t(sdram_bytes))) crash("SDRAM size: %s", strerror(errno));
    void* view = mmap(0, sdram_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (view == MAP_FAILED) crash("SDRAM view: %s", strerror(errno));
    sdram_fds[which] = fd;
    sdram_view[which] = static_cast<uint8_t*>(view);
}
void clear_sdram(int which) { // a new one: shared memory is sized once
    munmap(sdram_view[which], sdram_bytes);
    close(sdram_fds[which]);
    make_sdram(which);
    sdram_fresh[which] = true;
}
// Processor which starts: it hears the link from now on, its ring empty. A after a reset: first the requests B sent
// before it that have no answer. A request sent while a processor is resetting is lost (deliver(): nobody on the
// link) [I: a USB loss of 25 s + B's 1 s patience after A's alone reset needs B's keepalive to go unanswered].
void link_up(int which, bool power_on) {
    struct Held {
        Message m;
        std::vector<uint8_t> body;
    };
    std::vector<Held> carried;
    if (which == 0 && !power_on)
        for (auto& o : shared->outstanding)
            if (o.tag.load()) {
                const uint8_t* at = shared->ring[0].data + o.at.load() % Ring::bytes;
                Held h;
                memcpy(&h.m, at, sizeof(h.m));
                h.body.assign(at + sizeof(h.m), at + sizeof(h.m) + h.m.body);
                carried.push_back(h);
            }
    std::sort(carried.begin(), carried.end(), [](const Held& a, const Held& b) { return a.m.tag < b.m.tag; });
    for (auto& o : shared->outstanding) o.tag = 0; // carried over, or the master that sent them is gone
    if (which == 1) shared->b_cut = 0;
    shared->ring[which].up = 1;
    for (const Held& h : carried) {
        log("board: request op %02x (tag %u) that A took before its reset reaches A's bootloader", h.m.op, h.m.tag);
        deliver(0, h.m, h.body.data());
    }
}
void start(int which, bool power_on, bool handed = false) {
    Proc& p = procs[which];
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) crash("socketpair");
    const bool fresh = sdram_fresh[which];
    sdram_fresh[which] = false;
    if (which == 0) clear_delayed();
    if (!power_on) link_up(which, false); // at power-on both are, before either runs (power_cycle)
    kick(which); // not idle until it says so (host/sim/clock.cpp)
    shared->ended[which] = 0;
    const pid_t pid = fork();
    if (pid < 0) crash("fork");
    if (!pid) {
        close(pair[0]);
        if (control_fd >= 0) close(control_fd);
        for (int c : clients) close(c);
        for (int k = 0; k != 2; ++k) {
            if (procs[k].fd >= 0) close(procs[k].fd);
            munmap(sdram_view[k], sdram_bytes); // the board's views: a processor maps its own SDRAM, at its address
        }
        processor(which, pair[1], sdram_fds[which], fresh, power_on, handed);
    }
    close(pair[1]);
    fcntl(pair[0], F_SETFL, O_NONBLOCK);
    p.pid = pid;
    p.fd = pair[0];
    p.state = "running";
    ++p.boots;
    p.restart_at = 0;
    p.in.clear();
}
// A reset of one processor alone (its handler's stock reset, or control "reset a|b"): its link end
// goes quiet for its bootloader's start time; the other processor keeps running.
void resetting(int which) {
    Proc& p = procs[which];
    p.state = "resetting";
    shared->in_bootloader[which] = 0;
    // host/sim/boot.cpp b_boot_a: a reset of B gets through only if A reset at most boot_a_window_ms before it, or with it.
    if (which == 0) {
        shared->rw_at_reset = shared->rw_open.load();
        if (reset_ms[1] >= 0 && board_ms() - reset_ms[1] <= boot_together_ms) shared->b_gate = 1;
    } else {
        shared->b_waits_a = 0;
        for (auto& o : shared->outstanding) o.tag = 0; // the master that sent them is gone
        shared->b_gate = reset_ms[0] >= 0 && board_ms() - reset_ms[0] <= boot_a_window_ms ? 1 : 0;
        log("board: B resets %lld ms after A's last reset: its bootloader %s",
            (long long)(reset_ms[0] >= 0 ? board_ms() - reset_ms[0] : -1),
            shared->b_gate.load() ? "finds A fresh" : "will find A running");
    }
    // On the board clock (host/sim/clock.cpp), so a test can pass the start time unwaited.
    p.restart_at = board_us() + uint64_t(which ? b_boot_ms : shared->a_boot_ms.load()) * 1000u;
    reset_ms[which] = board_ms();
    if (which == 1) shared->b_listening = 0;
    if (which == 0) clear_delayed();
}
// The instructions of the processors that ended, all their lives (macOS; else 0): control "quit" answers them, for the
// test budgets (xyf_dev/sim.py WORK).
uint64_t instructions = 0;
int quit_client = -1;
void count_instructions(pid_t ended) {
#ifdef __APPLE__
    rusage_info_v4 info; // of a process that ended and is not reaped yet: its whole life's
    if (!proc_pid_rusage(ended, RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&info)))
        instructions += info.ri_instructions;
#endif
}
void stop(int which) {
    Proc& p = procs[which];
    shared->ended[which] = 1;
    if (p.pid > 0) {
        kill(p.pid, SIGKILL);
        siginfo_t ended;
        waitid(P_PID, id_t(p.pid), &ended, WEXITED | WNOWAIT);
        count_instructions(p.pid);
        waitpid(p.pid, 0, 0);
    }
    if (p.fd >= 0) close(p.fd);
    board_reset_flight(which);
    p.pid = 0;
    p.fd = -1;
    p.restart_at = 0;
    p.in.clear();
}
void power_cycle(bool play, const char* why, bool keep_sdram = false) {
    for (int k = 0; k != 2; ++k) stop(k);
    clear_delayed();
    for (int k = 0; k != 2; ++k) {
        if (!keep_sdram) clear_sdram(k); // a fast power cycle: SDRAM may hold its data through it
        procs[k].state = "off";
        shared->in_bootloader[k] = 0;
        reset_ms[k] = -1;
    }
    ble_power(); // discard volatile card writes before either processor can scan the volume
    memset(shared->ble_chip, 0, sizeof(shared->ble_chip));
    shared->b_waits_a = 0;
    shared->b_gate = 0;
    shared->play = play ? 1 : 0;
    shared->b_listening = 0;
    ++power_ons;
    ++shared->outside; // a power-on is news: the device boots on its own
    log("power on (%s, %s)", why, play ? "PLAY held" : "no keys");
    for (int k = 0; k != 2; ++k) link_up(k, true); // B's first request waits for an A that starts after it
    start(1, true); // B enters first on the device; A about 0.5 s later
    start(0, true);
}
// A message a processor sent by way of the board (host/sim/link.cpp direct(): a link fault is set, or news for the
// board): the faults, then on to the other one.
void route(int from, const Message& m, std::vector<uint8_t>& body) {
    if (m.kind == k_event) {
        if (m.op == e_cut) {
            log("power cut after storage operation %d", shared->storage_ops.load());
            cut_pending = 1;
        }
        return;
    }
    if (from == 1) { // B -> A
        if (shared->a_silent) {
            if (m.cls) ++shared->a_silenced;
            return;
        }
        if (m.cls && shared->drop_request > 0) {
            --shared->drop_request;
            log("fault: dropped request op %02x", m.op);
            return;
        }
        // A slow: A's loop takes each class request N ms late; the stock ISR still answers
        // generic ops (handshake, op-10 echoes, release) at once.
        const int32_t slow = shared->a_slow_ms;
        if (m.cls && (slow > 0 || !to_a.empty())) {
            to_a.push_back({board_us() + uint64_t(slow > 0 ? slow : 0) * 1000u, m, body});
            shared->a_delayed = int32_t(to_a.size());
            return;
        }
        deliver(0, m, body.data());
    } else { // A -> B
        if (m.kind == k_response && (m.tag & inject_bit)) {
            auto it = injected.find(m.tag);
            if (it != injected.end()) it->second = {true, m.result, m.error, m.body};
            return;
        }
        if (shared->a_silent) {
            if (m.kind == k_response && m.cls) ++shared->a_silenced;
            return;
        }
        if (m.body && shared->drop_body > 0) {
            --shared->drop_body;
            log("fault: dropped reply body op %02x", m.op);
            return;
        }
        if (shared->b_cut.load()) return; // the link dropped mid-body: B hears nothing more
        const int32_t cut = shared->cut_body;
        if (m.kind == k_response && cut > 0 && uint32_t(cut) < m.body && shared->ring[1].up.load()) {
            shared->cut_body = 0; // an answer never whole: B's driver completes nothing
            shared->b_cut = 1;
            log("fault: reply op %02x cut after %d of its %u body bytes; the link to B is down", m.op, cut, m.body);
            return;
        }
        deliver(1, m, body.data());
    }
}
void drain(int which) {
    Proc& p = procs[which];
    uint8_t chunk[65536];
    for (;;) {
        const ssize_t n = read(p.fd, chunk, sizeof(chunk));
        if (n <= 0) break;
        p.in.insert(p.in.end(), chunk, chunk + n);
        if (size_t(n) < sizeof(chunk)) break; // all of it
    }
    while (p.in.size() >= sizeof(Message)) {
        Message m;
        memcpy(&m, p.in.data(), sizeof(m));
        if (m.magic != message_magic) crash("bad link message from %s", names[which]);
        if (p.in.size() < sizeof(m) + m.body) break;
        std::vector<uint8_t> body(p.in.begin() + sizeof(m), p.in.begin() + sizeof(m) + m.body);
        p.in.erase(p.in.begin(), p.in.begin() + sizeof(m) + m.body);
        route(which, m, body);
        if (!cut_pending) --shared->outflight[which]; // after: until then its sender's next message comes this way too
    }
}
void reap() {
    for (;;) {
        int status = 0;
        siginfo_t ended = {};
        if (waitid(P_ALL, 0, &ended, WEXITED | WNOHANG | WNOWAIT) || !ended.si_pid) return;
        count_instructions(ended.si_pid);
        const pid_t pid = waitpid(ended.si_pid, &status, 0);
        if (pid <= 0) return;
        for (int k = 0; k != 2; ++k) {
            Proc& p = procs[k];
            if (p.pid != pid) continue;
            if (p.fd >= 0) {
                drain(k);
                close(p.fd);
            }
            p.pid = 0;
            p.fd = -1;
            board_reset_flight(k);
            const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            if (k == 1) shared->b_listening = 0;
            if (code == exit_reset) resetting(k);
            else if (code == exit_hand_over) start(k, false, true);
            else if (code == exit_halt) p.state = "halted";
            else if (code == exit_os) {
                p.state = "os";
                if (k == 0 && (shared->rw_open || shared->unsaved || shared->needs_repair)) ++shared->os_scans;
            } else {
                p.state = "crashed";
                log("processor %s ended (status %d)", names[k], status);
            }
            if (k == 0) clear_delayed();
        }
    }
}
int otp_fields() {
    int n = 0;
    for (uint8_t length : shared->otp_length) n += length != 0;
    return n;
}
// --otp-stdin: records {u8 selector < 16, u8 length <= 64, bytes} until the end of stdin.
bool load_otp() {
    uint8_t head[2];
    while (fread(head, 1, 2, stdin) == 2) {
        const uint8_t selector = head[0];
        if (selector >= 16 || !head[1] || head[1] > 64 ||
            fread(shared->otp_field[selector], 1, head[1], stdin) != head[1])
            return false;
        shared->otp_length[selector] = head[1];
    }
    return true;
}
void wipe_otp() {
    volatile uint8_t* p = &shared->otp_field[0][0];
    for (size_t i = 0; i != sizeof(shared->otp_field); ++i) p[i] = 0;
}
#include "runtime_status.ipp"
#include "control.ipp"

int listen_on(int port) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(uint16_t(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) || listen(fd, 8))
        crash("control port %d: %s", port, strerror(errno));
    fcntl(fd, F_SETFL, O_NONBLOCK);
    return fd;
}
int usage() {
    fprintf(
        stderr,
        "usage: xyf_sim --root DIR --bootpart FILE --stock MEMORY [--port 7341] [--control 7342 | --control-fd FD]\n"
        "               [--capacity BYTES] [--plain] [--otp-stdin] [--ask] [--idle-wall]\n"
        "               [--deadline-s S] [--set FAULT=VALUE ...] [--ble-harness]\n");
    return 2;
}
}

// --deadline-s: the board stops on its own S seconds of host time after it started (tests: SIM_DEADLINE_S in
// clients/python/src/xy_forever/bounds.py), and exits 124; past S + 2 s, in case the board itself is stuck, SIGALRM ends both processors
// and the board.
const int exit_deadline = 124;
void deadline_passed(int) {
    for (int k = 0; k != 2; ++k)
        if (procs[k].pid > 0) kill(procs[k].pid, SIGKILL);
    _exit(exit_deadline);
}

int main(int argc, char** argv) {
    using namespace xyf_sim;
    void* block = mmap(0, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    shared = new (block) Shared();
    shared->space = -1;
    for (uint8_t*& kept : shared->kept)
        kept = static_cast<uint8_t*>(mmap(0, private_bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0));
    shared->capacity = 0x400000u;
    shared->port = 7341;
    shared->a_boot_ms = 300;
    shared->battery_percent = 82; // charging from the computer
    shared->battery_ma = 640;
    shared->battery_limit_ma = 1200;
    shared->led = -1;
    shared->rw_at_reset = -1;
    shared->reply_past = -1;
    shared->b_sent_ms = -1;
    board_start_us = now_us();
    int control_port = 7342, control_listener = -1; // the usage's defaults: two fixed ports, each its own
    bool play = true, otp = false;
    uint64_t deadline_us = 0;
    std::vector<std::string> faults; // --set NAME=VALUE: a fault armed before the power-on
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : 0;
        if (a == "--ble-harness") {
            shared->ble_harness = 1;
            continue;
        }
        if (a == "--plain") {
            play = false;
            continue;
        }
        if (a == "--otp-stdin") {
            otp = true;
            continue;
        }
        if (a == "--ask") {
            shared->ask = 1;
            continue;
        } // (else the setting reads Off)
        if (a == "--idle-wall") {
            board_idle_wall();
            continue;
        } // interactive runs only (host/sim/clock.cpp)
        if (!v) return usage();
        if (a == "--root") snprintf(shared->root, sizeof(shared->root), "%s", v);
        else if (a == "--bootpart") snprintf(shared->bootpart, sizeof(shared->bootpart), "%s", v);
        else if (a == "--stock") stock_path = v;
        else if (a == "--port") shared->port = atoi(v);
        else if (a == "--control") control_port = atoi(v);
        else if (a == "--control-fd") control_listener = atoi(v); // listening already (xyf_dev/sim.py)
        else if (a == "--capacity") shared->capacity = uint32_t(strtoul(v, 0, 0));
        else if (a == "--deadline-s") deadline_us = uint64_t(atof(v) * 1e6);
        else if (a == "--set" && strchr(v, '=')) faults.push_back(std::string("set ") + v);
        else return usage();
        ++i;
    }
    if (!shared->root[0] || !shared->bootpart[0] || !stock_path) return usage();
    // Automatic retries require an explicit, process-local opt-in from a protocol test.
    // Files can force owner handling or review, never opt a simulator into the harness.
    const std::string partition_path = shared->bootpart;
    auto present = [](const std::string& path) {
        struct stat st;
        return !lstat(path.c_str(), &st) || errno != ENOENT;
    };
    const bool history = present(partition_path + ".ble-original") || present(partition_path + ".ble-compared") ||
                         present(partition_path + ".ble-owner");
    if (history) shared->ble_harness = 0;
    shared->ble_owner = !shared->ble_harness;
    if (history || present(std::string(shared->root) + "/xy-forever/bluetooth.job") ||
        (shared->ble_owner && (present(partition_path + ".ble-chip") || present(partition_path + ".ble-job"))))
        shared->ble_adapter = 1;
    if (otp && !load_otp()) {
        wipe_otp();
        fprintf(stderr, "xyf_sim: bad OTP records on stdin\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    srand(unsigned(getpid()));
    for (int k = 0; k != 2; ++k) make_sdram(k);
    for (auto& w : shared->wake) {
        if (pipe(w)) crash("pipe: %s", strerror(errno));
        for (int end : w)
            if (end != shared->wake[0][0]) fcntl(end, F_SETFL, O_NONBLOCK); // A waits in read()
    }
    if (control_listener >= 0) {
        control_fd = control_listener;
        fcntl(control_fd, F_SETFL, O_NONBLOCK);
    } else control_fd = listen_on(control_port);
    sockaddr_in bound = {};
    socklen_t bound_size = sizeof(bound);
    if (!getsockname(control_fd, reinterpret_cast<sockaddr*>(&bound), &bound_size))
        control_port = ntohs(bound.sin_port);
    log("USB CDC endpoint 127.0.0.1:%d, control 127.0.0.1:%d, storage %s", shared->port, control_port, shared->root);
    bool quit = false;
    for (std::string& f : faults) {
        f[f.find('=')] = ' ';
        if (command(f, quit, -1).find("\"ok\": true") == std::string::npos) {
            fprintf(stderr, "xyf_sim: %s\n", f.c_str());
            return 2;
        }
    }
    read_stock();
#if defined(__linux__)
    // Each link message and virtual clock step wakes the board and its processors in turn.
    // With parallel tests on Linux (especially WSL), moving these short turns across cores
    // costs more than the work. Keep each worker's boards and their forked processors on
    // one CPU. The host worker, interactive runs and hosts denying affinity are unaffected.
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0 && worker_cpu(allowed, getenv("PYTEST_XDIST_WORKER")))
        (void)sched_setaffinity(0, sizeof(allowed), &allowed);
#endif
    power_cycle(play, "start");
    int code = 0;
    if (deadline_us) {
        signal(SIGALRM, deadline_passed);
        alarm(unsigned(deadline_us / 1000000u) + 2);
    }
    const pid_t parent = getppid();
    std::thread([parent] { // the parent gone: the board's wake pipe (it never polls for it)
#ifdef __APPLE__
        const int q = kqueue();
        struct kevent e;
        EV_SET(&e, uintptr_t(parent), EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, 0);
        if (q < 0 || kevent(q, &e, 1, 0, 0, 0) < 0) return;
        while (kevent(q, 0, 0, &e, 1, 0) < 0 && errno == EINTR) {}
#else // Linux: a pidfd turns readable when the process exits
        pollfd p = {int(syscall(SYS_pidfd_open, parent, 0)), POLLIN, 0};
        if (p.fd < 0) return;
        while (poll(&p, 1, -1) < 0 && errno == EINTR) {}
#endif
        wake(2);
    })
        .detach();
    while (!quit) {
        if (getppid() != parent) {
            log("parent gone: stopping");
            break;
        } // never outlive the tool that started it
        if (deadline_us && now_us() - board_start_us >= deadline_us) {
            log("deadline: %.1f s passed (--deadline-s): stopping", double(deadline_us) / 1e6);
            code = exit_deadline;
            break;
        }
        std::vector<pollfd> fds;
        fds.push_back({control_fd, POLLIN, 0});
        for (int c : clients) fds.push_back({c, POLLIN, 0});
        int link_index[2] = {-1, -1};
        for (int k = 0; k != 2; ++k)
            if (procs[k].fd >= 0) {
                link_index[k] = int(fds.size());
                fds.push_back({procs[k].fd, POLLIN, 0});
            }
        const size_t wake_index = fds.size();
        fds.push_back({shared->wake[2][0], POLLIN, 0}); // a processor went idle (host/sim/clock.cpp)
        // The board's next event (a delayed message to A, a restart): the clock's steps stop there.
        uint64_t next = to_a.empty() ? 0 : to_a.front().at;
        for (const Proc& p : procs)
            if (p.restart_at && (!next || p.restart_at < next)) next = p.restart_at;
        shared->board_due = next * 1000u;
        for (int k = 0; k != 2; ++k)
            if (!procs[k].pid) shared->ended[k] = 0;
        int wait_ms = board_clock();
        if (deadline_us) {
            const uint64_t spent = now_us() - board_start_us;
            const int left = spent < deadline_us ? int((deadline_us - spent) / 1000u) + 1 : 0;
            if (wait_ms < 0 || wait_ms > left) wait_ms = left;
        }
        if (!may_sleep(2)) wait_ms = 0;
        if (ready(fds.data(), int(fds.size()), wait_ms) < 0 && errno != EINTR) crash("select: %s", strerror(errno));
        awake(2, fds[wake_index].revents != 0);
        // Ended processors: on a hung-up link (a processor's end closes when it exits).
        bool hung_up = false;
        for (int k = 0; k != 2; ++k)
            if (link_index[k] >= 0 && fds[link_index[k]].revents) {
                char byte;
                const ssize_t n = recv(procs[k].fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
                if (!n || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) hung_up = true;
            }
        if (hung_up) reap();
        for (int k = 0; k != 2; ++k)
            if (link_index[k] >= 0 && procs[k].fd >= 0 && fds[link_index[k]].revents) drain(k);
        while (!to_a.empty() && to_a.front().at <= board_us()) {
            deliver(0, to_a.front().m, to_a.front().body.data());
            to_a.pop_front();
            shared->a_delayed = int32_t(to_a.size());
        }
        if (cut_pending) {
            cut_pending = 0;
            ++shared->cuts;
            power_cycle(true, "power cut");
            continue;
        }
        for (int k = 0; k != 2; ++k)
            if (procs[k].restart_at && procs[k].restart_at <= board_us()) start(k, false);
        if (fds[0].revents & POLLIN) {
            const int c = accept(control_fd, 0, 0);
            if (c >= 0) {
                clients.push_back(c);
                client_in.emplace_back();
            }
        }
        for (size_t i = 0; i < clients.size();) {
            char buffer[512];
            const ssize_t n = (fds.size() > i + 1 && fds[i + 1].fd == clients[i] && fds[i + 1].revents) ?
                                  read(clients[i], buffer, sizeof(buffer)) :
                                  -2;
            if (n == 0 || (n < 0 && n != -2 && errno != EAGAIN)) {
                board_forget(clients[i]);
                close(clients[i]);
                clients.erase(clients.begin() + long(i));
                client_in.erase(client_in.begin() + long(i));
                continue;
            }
            if (n > 0) client_in[i].append(buffer, size_t(n));
            size_t eol;
            while ((eol = client_in[i].find('\n')) != std::string::npos) {
                const std::string line = client_in[i].substr(0, eol), reply = command(line, quit, clients[i]);
                client_in[i].erase(0, eol + 1);
                if (line.compare(0, 6, "status") && line.compare(0, 8, "injected") && line != "settle" &&
                    line.compare(0, 7, "advance")) { // a fault, a key, an injected request: look again
                    if (line.compare(0, 6, "inject"))
                        ++shared->outside; // news from outside (not the board's own link end)
                    kick(0);
                    kick(1);
                }
                if (!reply.empty() && write(clients[i], (reply + "\n").data(), reply.size() + 1) < 0) break;
            }
            ++i;
        }
    }
    for (int k = 0; k != 2; ++k) stop(k);
    if (quit_client >= 0) {
        char reply[80];
        const int n = snprintf(reply, sizeof(reply), "{\"ok\": true, \"instructions\": %llu}\n",
                               (unsigned long long)instructions);
        if (write(quit_client, reply, size_t(n)) < 0) {}
    }
    wipe_otp();
    log("stopped");
    return code;
}
