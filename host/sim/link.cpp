// The link between the processors (stock SPI requests), simulated. A message goes into the receiver's ring in shared
// memory and wakes it, once; while a link fault is set (or A is silent, or slow) it goes by way of the board, which
// injects the fault (host/sim/runtime.cpp route()). The receiver plays its stock SPI interrupt code (link_poll):
//  - B: completes the request a response belongs to (the stock master's request object: the
//    done byte at +4 and the result word at +0x10; data into the caller's buffer);
//  - A: answers generic ops itself as the stock slave ISR does (1 and 10 handshake, op-10
//    echoes with the RX header at 0x11b000c0, 7 release, 5 boot capacity) and queues every
//    class request into a slave pool slot (driver + 0x3c, 0x9c, 0xfc, 0x15c), published at
//    primary + 4 for A's loop (Stock121PeerSession::poll) to take; the answer leaves when
//    A's loop or a stock executor queues it (889f6508 -> a_respond).
// Slot layout used by the simulator (the fields storage_server.cpp and peer_services.cpp
// read are the stock ones): +0 class, +5 op, +8 argument 0, +0x10 result,
// +0x14 errno, +0x18 argument 1 (write count; paths: the stock path buffer 0x8803f6e0),
// +0x1c request body bytes (16 bit; zero for writes), +0x20 body address, +0x24 body bytes.
// Write-class +0xc is queue linkage, cleared by 889f652a; other builders retain their model.
#include "runtime.hpp"
#include <deque>
#include <errno.h>
#include <map>
#include <iterator>
#include <sched.h>
#include <string.h>
#include <sys/uio.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace xyf_sim {
namespace {
const uint32_t entry_align = 16;
uint32_t entry_bytes(uint32_t body) {
    return (uint32_t(sizeof(Message)) + body + entry_align - 1) & ~(entry_align - 1);
}
// A ring's free bytes: past what its processor has not taken and, for A's, what it has not answered.
uint64_t room(int to, uint64_t tail) {
    uint64_t kept = shared->ring[to].head.load();
    if (to == 0)
        for (auto& o : shared->outstanding)
            if (o.tag.load() && o.at.load() < kept) kept = o.at.load();
    return Ring::bytes - (tail - kept);
}
struct Writer { // a ring's writers, one at a time: held for a copy only
    Ring& r;
    explicit Writer(Ring& ring) : r(ring) {
        for (uint32_t none = 0; !r.owner.compare_exchange_weak(none, role < 0 ? 3u : uint32_t(role) + 1u); none = 0)
            sched_yield();
    }
    ~Writer() { r.owner = 0; }
};
// Straight to the other processor, unless the board has to see it: a link fault is set, an earlier message is still
// with the board (order), an answer to a request the board injected.
bool direct(const Message& m) {
    if (m.kind == k_event || (m.tag & inject_bit) || shared->a_silent.load() || shared->outflight[role].load())
        return false;
    if (role == 1) return !shared->drop_request.load() && shared->a_slow_ms.load() <= 0 && !shared->a_delayed.load();
    return shared->drop_body.load() <= 0 && shared->cut_body.load() <= 0 && !shared->b_cut.load();
}
void write_board(const Message& m, const void* body) {
    // Header and body in one writev: the reader wakes once, with the whole message there.
    iovec v[2] = {{const_cast<Message*>(&m), sizeof(m)}, {const_cast<void*>(body), body ? m.body : 0}};
    for (int k = 0, count = v[1].iov_len ? 2 : 1; k != count;) {
        const ssize_t n = writev(link_fd, v + k, count - k);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;                                   // the board is gone: link_start()'s thread ends this
        size_t done = size_t(n);
        for (; k != count && done >= v[k].iov_len; ++k) done -= v[k].iov_len;
        if (k != count) {
            v[k].iov_base = static_cast<uint8_t*>(v[k].iov_base) + done;
            v[k].iov_len -= done;
        }
    }
}
}

bool deliver(int to, const Message& m, const void* body) {
    Ring& r = shared->ring[to];
    const uint32_t bytes = entry_bytes(m.body);
    for (unsigned waits = 0;; ++waits) {
        if (!r.up.load()) return false;                       // ended, halted or resetting: it hears nothing
        {
            Writer hold(r);
            uint64_t at = r.tail.load();
            const uint32_t left = Ring::bytes - uint32_t(at % Ring::bytes), skip = left < bytes ? left : 0;
            if (room(to, at) >= skip + bytes) {
                if (skip) reinterpret_cast<Message*>(r.data + at % Ring::bytes)->magic = 0;   // on to the start
                at += skip;
                memcpy(r.data + at % Ring::bytes, &m, sizeof(m));
                if (m.body && body) memcpy(r.data + at % Ring::bytes + sizeof(m), body, m.body);
                if (to == 0 && m.kind == k_request && m.cls && !(m.tag & inject_bit)) {
                    auto* o = shared->outstanding;
                    while (o != std::end(shared->outstanding) && o->tag.load()) ++o;
                    if (o == std::end(shared->outstanding)) crash("too many link requests without an answer");
                    o->at = at;
                    o->tag = m.tag;
                }
                link_cost(m.body);
                ++shared->relayed[to];
                r.tail = at + bytes;
                break;
            }
        }
        if (waits == 100000) crash("the link to %s stays full", to ? "B" : "A");
        usleep(100);                                          // the reader is computing
    }
    wake(to);
    return true;
}
void link_dropped(int which) {
    for (Ring& r : shared->ring) {
        uint32_t owner = uint32_t(which) + 1u;
        r.owner.compare_exchange_strong(owner, 0);
    }
    Ring& r = shared->ring[which];
    r.up = 0;
    Writer hold(r);
    r.head = r.tail.load();
}
void send_message(const Message& m, const void* body) {
    active();                                                 // host/sim/clock.cpp
    if (role == 1 && shared->usb_asked.load() == 1) shared->usb_asked = 2;  // B acts on a host request it read
    if (role == 0 && m.kind == k_response)
        for (auto& o : shared->outstanding)
            if (o.tag.load() == m.tag) o.tag = 0;
    if (role == 1) {
        shared->b_sent_ms = int64_t(shared->clock_ns.load() / 1000000u);
        if (m.cls == cls_partition && m.op == 0x18 && (m.a0 >> 16) == 0x434du && (m.a0 & 7u)) {
            ++shared->odd_selects;                            // never from XY Forever's B
            log("B's tagged select %08x has low bits %u", m.a0, m.a0 & 7u);
        }
    }
    if (direct(m)) {
        deliver(1 - role, m, body);
        return;
    }
    ++shared->outflight[role];
    write_board(m, body);
}

namespace {
struct Wait {
    bool done = false;
    uint32_t result = 0, error = 0;
    void* out = 0;
    uint32_t capacity = 0, got = 0;   // got: the bytes of a streamed answer placed so far
    uint32_t* session = 0;          // a session request_ array: done byte +4, result +0x10
    uint32_t cls = 0;               // the class it was sent with (0: not sent)
    bool queued = false;            // held by the b_queue hook (counted in b_queued until answered)
};
std::map<uint32_t, Wait*> waits;
// Tags differ per processor start, so a late answer to the previous B (a lone reset) never
// completes a request of the new one.
uint32_t next_tag = (uint32_t(now_us()) & 0x7fffffffu) | 1u;
struct Built {
    uint32_t cls, op, a0, a1, a2;
    const void* body;
    uint32_t bytes;
    void* out;
    uint32_t capacity;
};
std::map<void*, Built> built;
std::map<void*, Wait*> session_waits;
std::deque<void*> held;                                     // b_queue: submitted, not yet serialized

// ---- B -----------------------------------------------------------------------------------------
// The stock master takes each body of an answer into the caller's buffer after the ones before it.
void place(Wait* w, const Message& m, const uint8_t* body) {
    if (!w->out || !m.body || w->got >= w->capacity) return;
    const uint32_t n = m.body < w->capacity - w->got ? m.body : w->capacity - w->got;
    memcpy(static_cast<uint8_t*>(w->out) + w->got, body, n);
    w->got += n;
}
void more(const Message& m, const uint8_t* body) {          // a streamed answer's body (k_body)
    auto it = waits.find(m.tag);
    if (it != waits.end()) place(it->second, m, body);
}
void complete(const Message& m, const uint8_t* body) {
    auto it = waits.find(m.tag);
    if (it == waits.end()) return;                          // a late answer to a forgotten request
    Wait* w = it->second;
    waits.erase(it);
    place(w, m, body);
    w->result = m.result;
    w->error = m.error;
    if (w->queued) --shared->b_queued;
    if (w->session) {
        w->session[4] = m.result;
        w->session[5] = m.error;
        reinterpret_cast<volatile uint8_t*>(w->session)[4] = 1;
        for (auto s = session_waits.begin(); s != session_waits.end(); ++s)
            if (s->second == w) {
                session_waits.erase(s);
                break;
            }
        delete w;
        return;
    }
    w->done = true;
}
uint32_t send(Wait* w, uint32_t cls, uint32_t op, uint32_t a0, uint32_t a1, uint32_t a2, const void* body,
              uint32_t bytes) {
    if (cls == cls_write) // A has one buffer for a write's body (docs/hardware/write-concurrency.md)
        for (auto& other : waits)
            if (other.second->cls == cls_write) crash("a second write sent to A before the first is answered");
    const Message m = {message_magic, k_request, next_tag++, cls, op, a0, a1, a2, 0, 0, bytes};
    w->cls = cls;
    waits[m.tag] = w;
    send_message(m, body);
    return m.tag;
}
// The stock driver serializes a request when it sends it: a path or query request's path is read
// from its buffer, and its length taken, then (not when the builder ran).
void serialize(void* request, Wait* w) {
    auto it = built.find(request);
    if (it == built.end()) crash("submit of a request no builder made");
    Built b = it->second;
    if (b.body && (b.cls == cls_path || b.cls == cls_query))
        b.bytes = uint32_t(strlen(static_cast<const char*>(b.body)) + 1);
    if (w->queued)
        log("B's SPI driver sends a held request: op %02x%s%s", b.op,
            b.cls == cls_path || b.cls == cls_query ? " path " : "",
            b.cls == cls_path || b.cls == cls_query ? static_cast<const char*>(b.body) : "");
    send(w, b.cls, b.op, b.a0, b.a1, b.a2, b.body, b.bytes);
}
void release_held() {                                       // b_queue cleared: the driver sends what it held
    while (!held.empty()) {
        void* request = held.front();
        held.pop_front();
        auto it = session_waits.find(request);
        if (it != session_waits.end()) serialize(request, it->second);
    }
}

// ---- A -----------------------------------------------------------------------------------------
struct Incoming {
    Message m;
    std::vector<uint8_t> body;
};
std::deque<Incoming> inbox, queue;                         // inbox: held until A's slave is set up
bool in_service = false;
uint32_t service_slot = 0, service_tag = 0, service_cls = 0, service_op = 0, header_seq = 0;
unsigned next_slot = 0;
void answer(const Message& request, uint32_t result) {
    Message m = {message_magic, k_response, request.tag, request.cls, request.op, 0, 0, 0, result, 0, 0};
    send_message(m, 0);
}
void generic(const Message& m) {                            // the stock slave ISR's own answers
    switch (m.op) {
    case 1: answer(m, 0xfedebedau); return;
    case 10:
        w32(0x11b000c0u, 10u | (++header_seq & 0xffu) << 8);
        w32(0x11b000c4u, m.a0);
        w32(0x11b000c8u, m.a1);
        if (m.a0 == 0x12345678u) w8(driver() + 0x34, 1);    // handshake done: protocol state 1
        answer(m, ~m.a0);
        return;
    case 7:
        // Model the bootloader's slave teardown at release. After the ACK, even if B runs
        // before A's main loop, the next handshake must wait for the application to open it.
        if (shared->in_bootloader[0]) w32(0x20057004u, r32(0x20057004u) & ~0x2000u);
        answer(m, 0);                                       // the stock ISR's reply goes before A's loop resumes
        w8(primary, 1);
        return;           // release: the ISR acknowledges it itself
    case 5: answer(m, shared->capacity); return;            // boot partition capacity (88a086c0)
    default: answer(m, 0xffffffffu); return;
    }
}
}

bool a_service() {
    if (in_service || queue.empty() || r32(primary + 4)) return false;
    Incoming in = std::move(queue.front());
    queue.pop_front();
    // A takes requests in the order they were sent (tags count up, a later B's from a later microsecond; the board's
    // own injected ones count apart).
    static uint32_t last[2] = {0, 0};
    uint32_t& before = last[in.m.tag >> 31];
    if (before && ((in.m.tag - before) & 0x7fffffffu) - 1u >= 0x3fffffffu) crash("a request reached A out of order");
    before = in.m.tag;
    const uint32_t slot = driver() + 0x3c + 0x60 * (next_slot++ & 3u);
    memset(host(slot), 0, 0x60);
    w32(slot, in.m.cls);
    w8(slot + 5, uint8_t(in.m.op));
    w32(slot + 8, in.m.a0);
    if (in.m.cls != cls_write) w32(slot + 0xc, in.m.a2);
    w32(slot + 0x18, in.m.a1);
    const uint32_t bytes = uint32_t(in.body.size());
    if (in.m.cls != cls_write)
        *static_cast<volatile uint16_t*>(host(slot + 0x1c)) = uint16_t(bytes > 0xffffu ? 0xffffu : bytes);
    if (bytes && (in.m.cls == cls_path || in.m.cls == cls_query)) {
        if (shared->full_path.exchange(0)) {                 // test hook: 240 bytes, no NUL added
            const uint32_t n = bytes < 240 ? bytes : 240;
            memcpy(host(0x8803f6e0u), in.body.data(), n);
            log("fault: a %u-byte path body reached the path buffer whole", n);
        } else {
            const uint32_t n = bytes < 239 ? bytes : 239;
            memcpy(host(0x8803f6e0u), in.body.data(), n);
            w8(0x8803f6e0u + n, 0);
        }
        w32(slot + 0x18, 0x8803f6e0u);
    } else if (bytes) {
        memcpy(host(a_in_buffer), in.body.data(), bytes < a_buffer_bytes ? bytes : a_buffer_bytes);
        w32(slot + 0x20, a_in_buffer);
        w32(slot + 0x24, bytes);
    }
    // A-only RAM corruption, after every chunk crossed the real transport. B's identical
    // numeric address belongs to its separate SDRAM object and must remain untouched.
    if (in.m.a0 == 0x41535447u && bytes >= 32 && r32(a_in_buffer + 8) == 2 && shared->a_stage_corrupt.exchange(0)) {
        w8(0x8b820000u, r8(0x8b820000u) ^ 1u);
        log("fault: corrupted A staging after transfer, before local admission");
    }
    in_service = true;
    service_slot = slot;
    service_tag = in.m.tag;
    service_cls = in.m.cls;
    service_op = in.m.op;
    w32(primary + 4, slot);                                 // pending request for A's loop
    return true;
}

void a_respond(uint32_t request) {
    Message m = {message_magic, k_response, 0, 0, 0, 0, 0, 0, r32(request + 0x10), r32(request + 0x14), 0};
    if (!in_service || request != service_slot) {
        log("answer for a request not in service (%08x)", request);
        return;
    }
    m.tag = service_tag;
    m.cls = service_cls;
    m.op = service_op;
    in_service = false;
    const bool data = (m.cls == cls_sector && (m.op == 0x11 || m.op == 0x12 || m.op == 0x2f)) ||
                      (m.cls == cls_read && m.op == 0x2a) || m.cls == cls_query;
    const uint32_t bytes = data ? r32(request + 0x24) : 0;
    m.body = bytes;
    send_message(m, bytes ? host(r32(request + 0x20)) : 0);
    a_service();
}

void a_stream(uint32_t request) {
    Message m = {message_magic, k_body, 0, 0, 0, 0, 0, 0, 0, 0, r32(request + 0x24)};
    if (!in_service || request != service_slot) {
        log("a body for a request not in service (%08x)", request);
        return;
    }
    m.tag = service_tag;
    m.cls = service_cls;
    m.op = service_op;
    send_message(m, m.body ? host(r32(request + 0x20)) : 0);
    w32(primary + 4, request);                                          // re-posted: A's loop serves it again
}

// The stock interrupt code of this processor's end of the link, run on its main thread at every host call (a clock
// read, a stock call, a wait: host_poll and host/sim/clock.cpp), never inside device code between two of them.
bool link_poll() {
    static bool inside = false;
    if (inside) return false;
    inside = true;
    Ring& r = shared->ring[role];
    bool work = false;
    for (uint64_t head = r.head.load(); head != r.tail.load();) {
        const uint8_t* at = r.data + head % Ring::bytes;
        Message m;
        memcpy(&m, at, sizeof(m));
        if (!m.magic) {                                       // no room before the ring's end
            head += Ring::bytes - head % Ring::bytes;
            continue;
        }
        if (m.magic != message_magic) crash("bad link message");
        const uint8_t* body = at + sizeof(m);
        if (role == 0) inbox.push_back({m, {body, body + m.body}});
        else if (m.kind == k_response) complete(m, body);
        else if (m.kind == k_body) more(m, body);
        // Something to look at before the message counts as taken, so the board never steps the clock in between.
        active();
        head += entry_bytes(m.body);
        r.head = head;
        work = true;
    }
    if (role == 0) {
        // The stock slave answers only while A's session has it open (slave_setup sets
        // SPI0 control bit 13; the close clears it); before that B's request waits.
        while (!inbox.empty() && (r32(0x20057004u) & 0x2000u)) {
            const Incoming in = std::move(inbox.front());
            inbox.pop_front();
            if (!in.m.cls) generic(in.m);
            else queue.push_back(in);
            active();
            work = true;
        }
        if (a_service()) {
            active();
            work = true;
        }
    } else if (!held.empty() && !shared->b_queue.load()) {
        release_held();
        work = true;
    }
    inside = false;
    return work;
}

void link_start() {                                           // the board never writes here: it reads only its end
    std::thread([] {
        char b;
        while (read(link_fd, &b, 1) < 0 && errno == EINTR) {}
        exit_processor(exit_halt);
    }).detach();
}

uint32_t b_call(uint32_t cls, uint32_t op, uint32_t a0, uint32_t a1, uint32_t a2, const void* body, uint32_t bytes,
                void* out, uint32_t capacity, uint32_t* error) {
    Wait w;
    w.out = out;
    w.capacity = capacity;
    send(&w, cls, op, a0, a1, a2, body, bytes);
    const uint64_t start = device_cycles();
    bool noted = false;
    while (!w.done) {        // stock 889f7b12: spins until answered
        idle_pause(0);
        host_poll();
        if (!noted && device_cycles() - start > 2000000000u) {     // 5 s of device time
            noted = true;
            log("waiting for A's answer to op %02x (the stock client waits without a bound)", op);
        }
    }
    if (error) *error = w.error;
    return w.result;
}

// 889f562e (1.2.1 listing): PINT handler removed and masked, both DMA channels' config 0, SPI control
// 0, the three DMA/SPI handlers removed. The request it was serving is never completed (its done byte
// and the driver's active pointer stay as they were), but nothing can reach it any more.
void b_link_closed() {
    const size_t open = waits.size() + held.size();
    for (auto& s : session_waits) delete s.second;
    session_waits.clear();
    waits.clear();
    held.clear();
    shared->b_queued = 0;
    if (open) log("B's master close: %zu open link request(s) abandoned (SPI and DMA off)", open);
}
void b_build(void* request, uint32_t cls, uint32_t op, uint32_t a0, uint32_t a1, uint32_t a2, const void* body,
             uint32_t bytes, void* out, uint32_t capacity) {
    built[request] = {cls, op, a0, a1, a2, body, bytes, out, capacity};
    reinterpret_cast<volatile uint8_t*>(request)[4] = 0;
}
void b_submit(void* request) {
    auto it = built.find(request);
    if (it == built.end()) crash("submit of a request no builder made");
    const Built& b = it->second;
    Wait* w = new Wait;
    w->session = static_cast<uint32_t*>(request);
    if (b.cls && !(b.cls == cls_partition && b.op == 0x18)) {   // b_queue: file requests only
        const int32_t n = shared->b_queue.load();
        if (n > 1) shared->b_queue = n - 1;
        w->queued = n == 1;
    }
    w->out = b.out;
    w->capacity = b.capacity;
    if (b.cls == cls_read)
        memset(b.out, 0xee, b.capacity); // the answer may land from now on: nobody else's bytes there
    auto old = session_waits.find(request);                  // a request object reused before its answer
    if (old != session_waits.end()) {
        for (auto it = waits.begin(); it != waits.end(); ++it)
            if (it->second == old->second) {
                waits.erase(it);
                break;
            }
        if (old->second->queued) --shared->b_queued;
        delete old->second;
        session_waits.erase(old);
    }
    session_waits[request] = w;
    if (w->queued) {
        ++shared->b_queued;
        bool in = false;
        for (void* r : held) in = in || r == request;
        if (!in) held.push_back(request);
        log("B's SPI driver busy (b_queue): request op %02x held", b.op);
        return;
    }
    serialize(request, w);
}
}
