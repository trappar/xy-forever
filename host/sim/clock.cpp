// The device clock: both processors' cycle counters and the board's clock (reset delays, bootloader
// start times, delayed link messages, fault delays). Device time is Shared::clock_ns, and only the simulator
// moves it: the host's clock never does, so a run is limited only by the host's compute, never paced to it.
//  - The last processor to be idle steps it (clock_turn(); or the board, after an event of its own), only while both
//    are: no link message in flight either way, and each
//    main thread either waits in idle_pause() (B's stock request, a bootloader's wait, the menu loop's pause,
//    a fault's delay) or has read the clock idle_reads times running (A after a step that
//    brought it nothing: step_reads) with nothing done in between (the
//    device's polling loops).
//  - Even then, only while something is due: a control "advance MS" not yet answered (answered once the
//    clock is there and both processors are idle again); a board event (a reset delay, a delayed link
//    message); B waiting on device time away from rest (a delay, a time-out, a slice: anywhere but its menu
//    loop's pause or a hang) or at rest on A for a host request it took and passed on, unless a host that does
//    not read holds B's reply up, for at most quiet_limit
//    with nothing done; or work done since the last step (a link message, USB data, a control command, a menu
//    pass that polled the clock). With B at rest, work counts only while B owes a host request its answer (it
//    took a whole one and wrote nothing since: a reply that takes many passes) or for rest_limit past the last
//    news (a power-on, USB data or a connection, a control command other than status, inject, injected, settle
//    and advance): a device that polls on its own (a pass that asks A something every time) comes to rest, a job
//    runs on only while a host looks or pauses, and a frame cut short or damaged is owed nothing,
//    whatever B asks A meanwhile (its keepalive). A processor's bounded wait does not run the clock by itself (A's
//    long mount behind B's menu). Otherwise device time stands still and every process blocks, with no CPU, until the
//    host or a control command brings something: an idle device's own timers (keepalives, a deferred save, an idle
//    window's close, a frame's idle reset) wait for an advance, which is how a host's pause reaches the device
//    (clients/python/src/xy_forever/transport.py sim_pause, Simulator.advance; Simulator.settle runs it until nothing is done).
//  - --idle-wall (interactive runs: python -m xyf_dev.sim passes it unless --idle-still): where the clock
//    would stand still, it follows the host's clock instead, in steps of up to max_rest_step, so an idle
//    device's own timers (a deferred save, a keepalive) fire at a person's pace. Never in tests: their device
//    time moves only by advance, until and settle, so a loaded host never changes an outcome.
//  - A step goes no further than the next known event (a processor's bounded wait's end too); it is 1 ms after
//    any activity and doubles while nothing happens, up to max_step (max_rest_step with B at rest; the device's
//    own timers are not known events, but for a held key's next repeat: they fire within that).
//  - It also moves by a link message's transfer time (link_ns + link_byte_ns per byte), a file's header read in
//    blobs/ (header_ns) and, while a
//    processor is busy (just after activity), by read_ns per clock read, so work takes device time.
// A processor that is busy (computing, or waiting for the other) stops the clock: its slowness on a busy
// host never reaches the device's time-outs, and a test's outcome does not depend on host load.
#include "runtime.hpp"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace xyf_sim {
namespace {
const uint32_t idle_reads = 32; // clock reads with nothing done between them: a polling loop, idle
// Processor A idle before a clock step that brought it nothing: so many reads tell it is idle again (every step wakes
// it, and this is most of what a step costs).
const uint32_t step_reads = 8;
const uint64_t read_ns = 1000, link_ns = 20000, link_byte_ns = 200; // ~5 MB/s link (docs/hardware/devices.md)
const uint64_t header_ns = 370000; // a file's header (2,651 took 0.96 to 1.04 s, 2026-12-31)
const uint64_t min_step = 1000000, quiet_limit = 60000000000ull; // 60 s of device time with nothing done: hung
// A step's most: B's own timers fire at most that late. Waiting away from rest (B's own time-outs, polled) 10 ms;
// at rest (its menu's timers: a retry, a mark's end) 100 ms, so a long advance takes few steps.
const uint64_t max_step = 10000000, max_rest_step = 100000000;
const uint64_t rest_limit = 1000000000ull; // work at rest runs the clock 1 s past the last news from outside
uint64_t start_ns = 0; // this processor's clock at its first read (its counter's zero)
bool started = false;
uint32_t seen_work = 0, seen_steps = 0, spin = 0, enough = idle_reads;
bool charging = false;
int usb_fd = -1, usb_bytes = 0;
uint32_t usb_conn = 0;
bool usb_ready = false, next_ready = false; // next_ready: a new host's connection seen on the listener
uint32_t usb_news = 0; // usb_check()s that found news (cdc_wait: one seen inside block())

bool main_thread() {
    static pthread_t main = pthread_self(); // the first caller: the processor's main thread
    return pthread_equal(main, pthread_self());
}
bool in_flight() {
    for (int k = 0; k != 2; ++k)
        if (shared->ring[k].head.load() != shared->ring[k].tail.load() || shared->outflight[k].load()) return true;
    return false;
}
bool idle(int which) { // it said so at its last work and the clock's last step (one that ended is, too)
    return !shared->ring[which].up.load() || (shared->idle_work[which].load() == shared->work[which].load() &&
                                              shared->idle_steps[which].load() == shared->steps.load());
}
enum class Turn { busy, stepped, board, still }; // clock_turn()'s
Turn clock_turn();
bool menu_pause = false; // B: inside cdc_wait (at rest there: its menu loop; elsewhere: a hang)
// The main thread is idle. Whichever processor is the last to be runs the clock on (true: a step came, it looks again
// at once); the board only wakes for what is its own (an event of its, an advance or settle to answer).
bool publish(uint32_t work, uint32_t steps, uint64_t until, bool rest) {
    if (role == 1 && !shared->usb_asked.load() && cdc_request()) shared->usb_asked = 1;
    // A idle is at rest (its loop); B only where it says so: 1 its menu loop's pause, 2 a hang (it never answers).
    shared->idle_rest[role] = role == 0 ? 1 : !rest ? 0 : menu_pause ? 1 : 2;
    shared->idle_until[role] = until;
    shared->idle_steps[role] = steps;
    shared->idle_work[role] = work;
    if (in_flight() || !idle(1 - role)) return false;
    const Turn turn = clock_turn();
    if (turn == Turn::board) wake(2);
    return turn == Turn::stepped;
}
// B: USB bytes or a connection that arrived since the main thread last looked count as activity, once
// (B may leave them unread for a while: that is no reason to stop the clock). next: a new host connects
// while another is attached (B takes it at its next look and drops the old one).
bool usb_check(bool readable, bool next = false) {
    const int fd = cdc_fd();
    int bytes = 0;
    if (fd < 0 || ioctl(fd, FIONREAD, &bytes) || bytes < 0) bytes = 0;
    bool news = false;
    const uint32_t conn = cdc_connection();
    if (fd != usb_fd || conn != usb_conn) {
        next_ready = false;
        usb_ready = false;
        usb_bytes = 0;
        usb_fd = fd;
        usb_conn = conn;
    }
    if (bytes != usb_bytes) {
        news = bytes > usb_bytes;
        usb_bytes = bytes;
        usb_ready = false;
    }
    if (readable && !usb_ready) {
        usb_ready = true;
        news = true;
    }
    if (next && !next_ready) {
        next_ready = true;
        news = true;
    }
    if (news) {
        ++shared->work[1];
        ++shared->outside;
        ++usb_news;
    }
    return news;
}
// Until a step, work, new USB data or (B) room for a reply the host had not read yet: no time limit.
void block() {
    if (role == 0) { // its pipe alone: one call
        char b[64];
        if (may_sleep(0) && read(shared->wake[0][0], b, sizeof(b)) < 0) {}
        awake(0, false);
        return;
    }
    pollfd p[4] = {{shared->wake[1][0], POLLIN, 0}, {-1, POLLIN, 0}, {-1, POLLOUT, 0}, {-1, POLLIN, 0}};
    if (usb_check(false)) return;
    if (usb_fd >= 0 && !usb_ready) p[1].fd = usb_fd;
    if (shared->usb_held.load()) p[2].fd = cdc_fd();
    if (!next_ready) p[3].fd = cdc_next_fd();
    if (!may_sleep(1)) {
        awake(1, false);
        return;
    }
    while (ready(p, 4, -1) < 0 && errno == EINTR) {}
    awake(1, p[0].revents != 0);
    if (p[1].revents) usb_check(true);
    if (p[2].revents) ++shared->work[1];
    if (p[3].revents) usb_check(false, true);
}
uint64_t to_ns(uint64_t cycles) { return start_ns + (cycles - 400000000u) * 5 / 2; }
}

// ::poll by select(): one poll() call costs macOS four times the instructions, even with nothing to look at.
int ready(pollfd* p, int count, int ms) {
    fd_set in, out;
    FD_ZERO(&in);
    FD_ZERO(&out);
    int top = -1;
    for (int k = 0; k != count; ++k) {
        p[k].revents = 0;
        if (p[k].fd < 0) continue;
        if (p[k].fd >= FD_SETSIZE) crash("fd %d: too high for select", p[k].fd);
        if (p[k].events & POLLIN) FD_SET(p[k].fd, &in);
        if (p[k].events & POLLOUT) FD_SET(p[k].fd, &out);
        if (p[k].fd > top) top = p[k].fd;
    }
    timeval limit = {ms / 1000, (ms % 1000) * 1000};
    const int n = select(top + 1, &in, &out, 0, ms < 0 ? 0 : &limit);
    if (n > 0)
        for (int k = 0; k != count; ++k)
            if (p[k].fd >= 0)
                p[k].revents = short((FD_ISSET(p[k].fd, &in) ? POLLIN : 0) | (FD_ISSET(p[k].fd, &out) ? POLLOUT : 0));
    return n;
}

uint64_t now_us() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000u + uint64_t(t.tv_nsec) / 1000u;
}
uint64_t device_cycles() {
    const uint64_t ns = shared->clock_ns.load();
    if (!started) {
        start_ns = ns;
        started = true;
    }
    return (ns - start_ns) * 2 / 5 + 400000000u; // 400 MHz; one second in, as after boot
}
void kept_clock(bool set) { // a hand-over does not stop the counter
    if (!set) {
        device_cycles();
        shared->kept_clock[role] = start_ns;
        return;
    }
    start_ns = shared->kept_clock[role].load();
    started = true;
}
void cycles(uint32_t& low, uint32_t& high) {
    host_poll(); // host/sim/boot.cpp
    if (shared && (role == 0 || role == 1)) ++shared->clock_reads[role];
    if (main_thread()) {
        const uint32_t work = shared->work[role].load(), steps = shared->steps.load();
        if (work != seen_work || steps != seen_steps) {
            charging = charging || work != seen_work; // activity, not a step: busy reads cost time
            enough = role == 0 && work == seen_work && spin == enough ? step_reads : idle_reads;
            seen_work = work;
            seen_steps = steps;
            spin = 0;
        }
        if (spin < enough) {
            if (++spin == enough) {
                charging = false;
                if (role == 0 || !usb_check(false)) publish(work, steps, 0, false);
            } else if (charging) shared->clock_ns += read_ns;
        } else block();
    }
    const uint64_t c = device_cycles();
    low = uint32_t(c);
    high = uint32_t(c >> 32);
}

void wake(int which) {
    shared->news[which] = 1;
    if (!shared->sleeping[which].exchange(0)) return; // it runs: it looks at news before it sleeps
    const char b = 1;
    if (write(shared->wake[which][1], &b, 1) < 0) {}
}
bool may_sleep(int which) {
    shared->sleeping[which] = 1;
    return !shared->news[which].load();
}
void awake(int which, bool readable) {
    shared->sleeping[which] = 0;
    shared->news[which] = 0;
    char b[64];
    if (readable && read(shared->wake[which][0], b, sizeof(b)) < 0) {}
}
void kick(int which) {
    ++shared->work[which];
    wake(which);
}
void active() { ++shared->work[role]; }
void idle_pause(uint64_t bound, bool rest) {
    if (link_poll()) return; // something came: the wait looks again
    if (role == 1 && usb_check(false)) return;
    if (!publish(shared->work[role].load(), shared->steps.load(), bound ? to_ns(bound) : 0, rest)) block();
}
void cdc_wait(int ms, uint64_t event) { // B's menu loop pause, woken by USB data
    const int fd = cdc_fd();
    pollfd p[2] = {{fd, POLLIN, 0}, {cdc_next_fd(), POLLIN, 0}};
    // Not a bound for the board's steps: the loop's pause is no device event; event (a held key's next repeat,
    // device_cycles()) is one. B is at rest
    // here: the clock stands still unless something is due. A pass that polled the clock (a slice of a job, a
    // wait) counts as work, so the next pass comes 1 ms later.
    static uint32_t reads = 0, told = 0; // told: the USB news the last pause ended on
    if (shared->clock_reads[1].load() - reads >= idle_reads) active();
    const uint32_t seen = usb_news;
    // News a wait inside the pass saw (B waiting on A while the host sent its next request): the pass may have read
    // the port before it came, so the next pass looks now. Else B rests on unread bytes no step will come for.
    if (seen != told) ms = 0;
    for (const uint64_t until = device_cycles() + uint64_t(ms) * 400000u; device_cycles() < until;) {
        if (fd >= 0 && ready(p, 2, 0) > 0 && usb_check(p[0].revents, p[1].revents)) break; // new, not left unread
        menu_pause = true;
        idle_pause(event > device_cycles() ? event : 0, true);
        menu_pause = false;
        if (usb_news != seen) break; // block() saw it arrive
    }
    told = usb_news;
    reads = shared->clock_reads[1].load();
}

// ---- board ----------------------------------------------------------------------------------
namespace {
struct Advance {
    int client;
    uint64_t until;
    int64_t read; // or until B has sent the host more than this (-1: not asked)
};
std::vector<Advance> advances; // control "advance" lines not answered yet
std::vector<int> settles; // control "settle" lines not answered yet
bool idle_wall = false, wall_idle = false; // --idle-wall; wall_idle: following the host's clock since wall_base
uint64_t wall_base = 0; // host ns less device ns while following
bool quiescent() { return !in_flight() && idle(0) && idle(1) && !shared->ended[0].load() && !shared->ended[1].load(); }
struct Turns { // one clock_turn() at a time; the board frees a killed processor's (board_reset_flight)
    Turns() {
        for (uint32_t none = 0; !shared->turn.compare_exchange_weak(none, role < 0 ? 3u : uint32_t(role) + 1u);
             none = 0)
            sched_yield();
    }
    ~Turns() { shared->turn = 0; }
};
void move_clock(uint64_t ns) {
    shared->clock_ns += ns;
    ++shared->steps;
    for (int k = 0; k != 2; ++k)
        if (k != role) wake(k); // the processor that takes the turn looks again itself
}
// One step of the clock, or why not: a processor is not idle (busy), the board has something to do first (board), or
// nothing is due and it stands still (still).
Turn clock_turn() {
    Turns one;
    if (!quiescent()) return Turn::busy;
    Shared::Clock& c = shared->clock;
    const uint64_t now = shared->clock_ns.load();
    // set hold_clock 1: nothing the device waits on or works at runs the clock, a board event (a slow A's reply) neither,
    // only advance: a test that acts while B waits, so that B's wait never ends at the host's pace.
    const bool hold = shared->hold_clock.load() != 0;
    const uint64_t advance = shared->advance_due.load(), event = shared->board_due.load();
    const int64_t past = shared->reply_past.load();
    const bool reply = advance && past >= 0;
    if ((advance && advance <= now) || (reply && shared->usb_sent.load() > past) || (event && event <= now))
        return Turn::board;
    uint64_t bound = advance && (!event || advance < event) ? advance : event;
    const uint64_t due = hold ? advance : bound; // the nearest time something is due
    // bound: a step goes no further: also a processor's wait's end
    for (int k = 0; k != 2; ++k) {
        const uint64_t until = shared->ring[k].up.load() ? shared->idle_until[k].load() : 0;
        if (until > now && (!bound || until < bound)) bound = until;
    }
    c.bound = bound;
    const uint32_t outside = shared->outside.load();
    if (outside != c.seen_outside) {
        c.seen_outside = outside;
        c.outside_ns = now;
        c.outside_any = true;
    }
    const uint32_t work = shared->work[0].load() + shared->work[1].load();
    const bool worked = work != c.stepped_work;
    if (worked) {
        c.quiet_ns = 0;
        c.hung = false;
    }
    // Waited on: B waiting on device time away from rest (a delay, a time-out, a slice), or at rest on A for a host
    // request it took (a request it sent A since: not a frame it has not read whole, or a damaged one), unless a host
    // that does not read holds its reply up. Up to quiet_limit with nothing done: then nothing will be (a hung
    // processor), and the clock stands still until something comes.
    const int32_t rest = shared->idle_rest[1].load();
    const bool held = hold || shared->usb_held.load() != 0;
    const int32_t asked_a = shared->ring[1].up.load() && rest == 1 && !held ? shared->usb_asked.load() : 0;
    const bool waited = shared->ring[1].up.load() && !held && (!rest || asked_a == 2);
    if (waited && !worked && c.quiet_ns >= quiet_limit && !c.hung) {
        c.hung = true;
        log("the clock: %llu s of device time with nothing done while B waits: the clock stands still",
            (unsigned long long)(quiet_limit / 1000000000u));
    }
    // Work with B at rest (its menu loop's passes, a job's slices) runs the clock while B owes a host request its
    // answer (B took a whole request and wrote nothing since; not in a hang), else only up to rest_limit past the last
    // news from outside: a device that polls on its own (a pass that asks A something every time) would otherwise never
    // come to rest. A host that waits for more moves the clock on (advance: its pause). A request B has not read
    // whole (a frame split across host writes) is no work: B's idle frame time-out waits for the rest as on the device.
    const bool asked = asked_a != 0;
    const bool working = worked && !hold && (waited || asked || (c.outside_any && now - c.outside_ns < rest_limit));
    if (!due && !working && (!waited || c.hung)) // nothing is due: the clock stands still
        return shared->board_asked.load() && role >= 0 ? Turn::board : Turn::still;
    uint64_t step = worked ? min_step : c.step_ns;
    if (reply) step = min_step; // as asked for one at a time
    if (bound && bound - now < step) step = bound - now;
    const uint64_t most = rest ? max_rest_step : max_step;
    c.step_ns = worked ? 2 * min_step : (c.step_ns * 2 < most ? c.step_ns * 2 : most);
    c.quiet_ns += step;
    c.stepped_work = work;
    move_clock(step);
    return Turn::stepped;
}
}
void header_cost() { shared->clock_ns += header_ns; }
void link_cost(uint32_t bytes) { shared->clock_ns += link_ns + link_byte_ns * bytes; }
void board_reset_flight(int which) {
    uint32_t owner = uint32_t(which) + 1u;
    shared->turn.compare_exchange_strong(owner, 0);
    link_dropped(which);
    shared->outflight[which] = 0;
    shared->news[which] = shared->sleeping[which] = 0;
    if (which == 1) {
        shared->usb_held = 0;
        shared->usb_asked = 0;
    } // B's held reply went with it, and the request
}
void board_advance(int client, int64_t ms, int64_t read) {
    advances.push_back({client, shared->clock_ns.load() + uint64_t(ms) * 1000000u, read});
}
void board_settle(int client) { settles.push_back(client); }
void board_idle_wall() { idle_wall = true; }
void board_forget(int client) {
    for (size_t i = 0; i < advances.size();)
        if (advances[i].client == client) advances.erase(advances.begin() + long(i));
        else ++i;
    for (size_t i = 0; i < settles.size();)
        if (settles[i] == client) settles.erase(settles.begin() + long(i));
        else ++i;
}
int board_clock() {
    shared->board_asked = idle_wall || !settles.empty();
    const bool holds = shared->hold_after.load() < 0 ||
                       shared->ble_store_hold < 0; // A stands still after a storage operation: no advance gets there
    if (holds || quiescent()) {
        const uint64_t now = shared->clock_ns.load();
        for (size_t i = 0; i < advances.size();)
            if (holds || advances[i].until <= now ||
                (advances[i].read >= 0 && shared->usb_sent.load() > advances[i].read)) {
                if (write(advances[i].client, "{\"ok\": true}\n", 13) < 0) {}
                advances.erase(advances.begin() + long(i));
            } else ++i;
    }
    uint64_t next = 0;
    int64_t past = -1;
    for (const Advance& a : advances) {
        if (!next || a.until < next) next = a.until;
        if (a.read >= 0) past = a.read;
    }
    shared->reply_past = past;
    shared->advance_due = next;
    const Turn turn = clock_turn();
    const bool up = shared->ring[0].up.load() || shared->ring[1].up.load();
    if (turn == Turn::stepped) {
        wall_idle = false;
        return up ? -1 : 0; // a running processor goes on from here
    }
    if (turn == Turn::board) return 0; // reached since: once more
    if (turn != Turn::still) return -1; // the last processor to be idle takes the next turn
    for (int client : settles)
        if (write(client, "{\"ok\": true}\n", 13) < 0) {}
    settles.clear();
    if (!idle_wall) return -1;
    // --idle-wall: the next step (to max_rest_step or a processor's wait's end) once the host's clock is there.
    const uint64_t now = shared->clock_ns.load(), bound = shared->clock.bound, wall = now_us() * 1000u;
    if (!wall_idle) {
        wall_idle = true;
        wall_base = wall - now;
    }
    const uint64_t to = bound && bound - now < max_rest_step ? bound : now + max_rest_step;
    if (wall - wall_base < to) return int((to - (wall - wall_base)) / 1000000u) + 1;
    shared->clock.stepped_work = shared->work[0].load() + shared->work[1].load();
    move_clock(to - now);
    return up ? -1 : 0;
}
}
