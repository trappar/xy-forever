// Our composite function driver (mtp_usb.hpp): CDC serial + MTP. Interrupt side: the four
// stock callbacks only push urbs and counters into single-producer rings (serial OUT: bytes into a RAM
// ring). Main-loop side: pump(), bounded per pass; serial_read / serial_write.
#include "usb/mtp_usb.hpp"
#include "platform/copy.hpp"
#include "../../native/text.hpp"

namespace xyf { namespace mtp_usb {
namespace {

void copy(void* to, const void* from, uint32_t n) {   // freestanding: no string.h
    bytes::copy(static_cast<uint8_t*>(to), static_cast<const uint8_t*>(from), n);
}
using xyf_core::text::length;

const char kName[] = "XY Forever", kMaker[] = "XY Forever", kProduct[] = "OP-XY (XY Forever)", kSerial[] = "XYF0001",
           kIface[] = "MTP", kSerialName[] = "XY Forever Serial", kDataName[] = "XY Forever Data";
int on_event(uintptr_t dev, uint32_t code);
int on_urb_sent(Urb* urb);
int on_recv_urb(Urb* urb);
int on_recv_setup(Urb* ep0);
const Ops kOps = {on_event, on_urb_sent, on_recv_urb, on_recv_setup};
// VID/PID: the stock pair 2367:0021 that the stock MTP and CDC drivers both declare (teenage
// engineering's pair, reused and kept for good; xyf_build.py
// MTP_USB_IDS). Early test builds used pid.codes' test pair 1209:0001. The device class 0xEF (below)
// tells the composite from the stock OS's MTP and the stock serial fallback on the same pair.
// Class EF/02/01 (miscellaneous, IAD): Windows and Linux bind the CDC pair through the IAD.
const DevInfo kDevInfo = {0xef, 2, 1, 0, 0x2367u, 0x0021u, kMaker, kProduct, kSerial};
// dir: 0x80 for IN, as the stock MTP records (driver 88a12534); the stack ORs it into bEndpointAddress
// (88a0a758..60).
const EpDesc kEps[3] = {{uint8_t(kBulkIn), 2, uint16_t(kMaxPacket), 0, 0x80, 0},
                        {uint8_t(kBulkOut), 2, uint16_t(kMaxPacket), 0, 0, 0},
                        {uint8_t(kIntIn), 3, 64, 6, 0x80, 0}};
const AltDesc kAlt = {kIface, 0, 0, 0, 3, kEps};
// CDC: notify as the stock CDC's (0x88a134bc: 0x81, interrupt, 16 bytes, interval 0x10);
// data on 0x08 / 0x8b, 512 (endpoint numbers 1, 3, 8, 9, 10, 11 in all: one FIFO per number, 5 and 6 avoided).
const EpDesc kNotifyEp[1] = {{uint8_t(kNotifyIn), 3, 16, 0x10, 0x80, 0}};
const EpDesc kDataEps[2] = {{uint8_t(kSerialOut), 2, uint16_t(kMaxPacket), 0, 0, 0},
                            {uint8_t(kSerialIn), 2, uint16_t(kMaxPacket), 0, 0x80, 0}};
// The stock CDC's order (0x88a13370): header, union (master 0, slave 1), call management (caps 0, data 1),
// ACM (caps 0x02: line coding and serial state requests). Writable: the stack's fill only reads them.
CdcExtra g_cdc_extras[4] = {{0x24, 0x00, {0, 0}, {0}},
                            {0x24, 0x06, {0, 0}, {kIfaceComm, kIfaceData}},
                            {0x24, 0x01, {0, 0}, {0, kIfaceData}},
                            {0x24, 0x02, {0, 0}, {0x02}}};
const AltDesc kCommAlt = {kSerialName, 0, 4, g_cdc_extras, 1, kNotifyEp};
const AltDesc kDataAlt = {kDataName, 0, 0, 0, 2, kDataEps};
const IfaceDesc kIfaces[3] = {{kSerialName, 2, 2, 1, 0, 1, &kCommAlt},   // CDC comm, ACM, AT (as stock)
                              {kDataName, 0x0a, 0, 0, 0, 1, &kDataAlt},    // CDC data
                              {kIface, 6, 1, 1, 0, 1, &kAlt}};             // still image, PTP/MTP
const Iad kIads[1] = {{kSerialName, 2, 2, 1, kIfaceComm, 2, {0, 0, 0}}};
const ConfigDesc kConfig = {kName, 0xc0, 50, 0, 3, kIfaces, 1, kIads};
Driver g_driver = {kName, &kOps, &kDevInfo, &kConfig, 0, 0, 1, 0};

const Port* g_port = 0;
volatile State g_state = State::off;
Stats g_stats = {};
SinkHook g_sink_hook = 0;

// Every global has an initializer: the cold link has no BSS (built with -fno-zero-initialized-in-bss).
// Interrupt -> main rings (one producer: the USB interrupt; one consumer: pump()).
const uint32_t kRing = 16;                      // > kOutUrbs + the strangers one reconfigure leaves (see ours())
Urb* volatile ring[kRing] = {};
volatile uint32_t ring_head = 0, ring_tail = 0;         // head: interrupt, tail: main
volatile uint32_t sent_count = 0;                   // urb_sent completions (interrupt)
volatile uint32_t config_gen = 0;                   // event 6 bumps config_gen; 0xa / reset bump too
volatile bool want_config = false, want_resume = false, cancel_flag = false, reset_flag = false;
// Where the ring and the held list ended at the last such event: what came later belongs to the new configuration.
volatile uint32_t ring_old = 0, held_old = 0;
// The buffer the stack was filling then and the bytes in it: the end of a transfer that is over (its sender died after
// a whole packet: no short one completed the buffer). What the next host sends lands behind them; received() starts
// there. Only the active urb can be part full, and always by whole packets.
Endpoint* out_ep = 0;                               // the MTP bulk OUT endpoint (configure(); valid until the stop)
const Urb* volatile part_urb = 0;
volatile uint32_t part_bytes = 0;
volatile uintptr_t g_dev = 0;
// suspended: a 0xa came after a configuration (no bus reset since). A resume (0xc) then finds the stack without
// endpoints: the 0xa took them down as a deconfigure does (88a08ab4 clears each endpoint's address, 88a0c398
// its slot), the host sends no SET_CONFIGURATION after a resume, and the stack would ignore one for the
// configuration it still holds (88a09c30). Every urb alloc then fails (88a092ee finds no endpoint): USB stays
// enumerated and nothing answers. So pump() asks the stack for the configuration again (want_resume,
// Port::reconfigure). setup_seen: SET_ADDRESS (5), a configuration or a class request reached the driver
// (standard requests stay in the stack).
volatile bool configured_bus = false, suspended = false, setup_seen = false;
// The serial. OUT: the interrupt copies each received urb into the ring (head: interrupt, or main under mask)
// and lets the stack re-queue it (return 1, as the stock CDC); with no room, or while any urb is held, it
// holds the urb (return 0) in held[], in order: pump() copies it once there is room and recycles it (the
// host meanwhile gets NAKs: flow control). IN: one urb in flight, recognised by its pointer in urb_sent.
uint8_t serial_ring[kSerialRing] __attribute__((aligned(32))) = {};
volatile uint32_t sring_head = 0, sring_tail = 0;
const uint32_t kHeld = 8;                           // > kSerialOutUrbs + the stack's own
Urb* volatile held[kHeld] = {};
volatile uint32_t held_head = 0, held_tail = 0;
Urb* volatile serial_in_urb = 0;
Urb* volatile serial_stale = 0;                     // in flight across a bus reset (no flush): completes later
const uint8_t kLineCoding[7] = {0x00, 0xc2, 0x01, 0x00, 0, 0, 8};   // 115200 8N1 until the host sets one
uint8_t line_coding[7] = {0x00, 0xc2, 0x01, 0x00, 0, 0, 8};
Urb* serial_out[kSerialOutUrbs] = {};

// Progress marks (mark()); marked_*: each run-time mark once per enter().
MarkHook g_mark_hook = 0;
bool marks_off = false;
bool marked_setup = false, marked_config = false, marked_command = false;
const char* const kMarkNames[mark_count] = {"?",
                                            "flag-found",
                                            "flag-deleted",
                                            "registered",
                                            "before-start-0x200",
                                            "after-start-0x200",
                                            "attach-ok",
                                            "attach-failed",
                                            "first-setup",
                                            "configured",
                                            "first-serial-byte",
                                            "first-hello",
                                            "first-mtp-command",
                                            "fallback-restart",
                                            "register-refused"};

// Main-loop state.
uint32_t main_gen = 0;                              // generation our queued urbs belong to
Urb* out_urbs[kOutUrbs] = {};                        // allocated OUT urbs (queued or held by us)
uint32_t n_out = 0;
bool g_session_open = false;
uint32_t session_id = 0;

enum class Phase : uint32_t { command, data_out, data_in, response };
Phase phase = Phase::command;
uint32_t cur_op = 0, cur_tx = 0, out_left = 0, out_seen = 0;
uint8_t loop_buf[kLoopMax + 12] = {};
uint32_t loop_len = 0;
// IN side: one urb in flight; what to send comes from a generator by offset.
enum class Src : uint32_t { none, buffer, pattern };
Src src = Src::none;
uint8_t tx_buf[512] = {};                            // GetDeviceInfo data container, responses
const uint8_t* src_data = 0;
uint32_t src_len = 0, src_off = 0, in_inflight_seen = 0;
bool in_inflight = false;
uint32_t resp_code = 0, resp_param[2] = {}, resp_nparam = 0;
// The handler (usb_menu's responder). rx_off: bytes of the ring's head urb already delivered; rx_from: where its live
// bytes start (after part_bytes); h_left:
// bytes left of the IN container being sent (0: the next one starts).
const Handler* g_handler = 0;
uint32_t rx_off = 0, rx_from = 0, h_left = 0;

void put16(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}
uint32_t get16(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8; }
uint32_t get32(const uint8_t* p) { return get16(p) | get16(p + 2) << 16; }
uint8_t pattern(uint64_t i) { return uint8_t(i * 7u + (i >> 9)); }

// ---- interrupt side ---------------------------------------------------------------------
// What the stack's buffer holds now belongs to a transfer that is over. In the interrupt, or masked: the stack copies a
// packet (88a0ba5e, a DMA it waits for) and then counts it in done (88a0ba66), all in its USB interrupt, so done is
// what the buffer really holds.
void note_part() {
    part_urb = out_ep ? reinterpret_cast<const Urb*>(out_ep->active) : 0;
    part_bytes = part_urb ? part_urb->done : 0;
}
void new_generation() { // after the stack's flush: part_bytes is 0 unless the stack kept its buffer
    ++config_gen;
    ring_old = ring_head;
    note_part();
    held_old = held_head;
}
int on_event(uintptr_t dev, uint32_t code) {
    // deconfigure (0xa), stop (0xf) and every SET_CONFIGURATION (6/7) flush all endpoints
    // (88a08ab4 -> 88a095a8): queued/active OUT urbs freed by the stack, IN completed through urb_sent.
    // Bus reset (4) does not flush, and the urbs queued before it stay queued past the next configure (device,
    // 2026-12-14): they complete to us later as strangers (ours()). Either way the queued ones are never ours to
    // free; only urbs taken from the ring are.
    // SET_INTERFACE (7) flushes as 6 does: the same reconfigure.
    // A resume (0xc) after a suspend's 0xa brings no SET_CONFIGURATION: pump() has the stack raise one.
    if (code == 6 || code == 7) {
        g_dev = dev;
        new_generation();
        want_config = true;
        want_resume = false;
        configured_bus = true;
        suspended = false;
        setup_seen = true;
    } else if (code == 0xa) {
        new_generation();
        want_config = want_resume = false;
        suspended = configured_bus;
    } else if (code == 0xc && suspended && g_dev) {
        want_resume = true;
        suspended = false;
    } else if (code == 4) {
        new_generation();
        want_config = want_resume = false;
        configured_bus = suspended = false;
        ++g_stats.resets_bus;
    } else if (code == 5) setup_seen = true;
    return 0;
}
int on_urb_sent(Urb* urb) {                                    // the stack frees the IN urb
    if (urb == serial_in_urb) serial_in_urb = 0;
    else if (urb == serial_stale) serial_stale = 0;
    else ++sent_count;
    return 1;
}
uint32_t serial_room() { return kSerialRing - (sring_head - sring_tail); }
void serial_copy_in(const Urb* u) {                            // interrupt, or main with the interrupt masked
    const uint32_t n = u->done, at = sring_head % kSerialRing, end = kSerialRing - at;
    copy(serial_ring + at, u->buf, n < end ? n : end);
    if (n > end) copy(serial_ring, u->buf + end, n - end);
    sring_head = sring_head + n;
    g_stats.serial_rx += u->done;
}
// Ours: an OUT urb the current configure() allocated. The stock stack arms its own one-packet urb at every
// configure, and the OUT urbs queued before a bus reset stay queued past the next configure (device, 2026-12-14):
// both complete to us as ours do. Recycled, they stayed for good, more with every host's open (libmtp: a bus reset,
// then SET_CONFIGURATION), until the ring overflowed and dropped one: an upload stalled 16 KiB short. A stranger's
// data is taken in order as ours, then requeue() frees it (main loop; the heap is not the interrupt's).
// After a configuration event the addresses below are old, and the heap may have given one to the stack's new urb.
bool ours(const Urb* u) {
    if (config_gen != main_gen) return false;
    for (uint32_t i = 0; i != n_out; ++i)
        if (out_urbs[i] == u) return true;
    for (uint32_t i = 0; i != kSerialOutUrbs; ++i)
        if (serial_out[i] == u) return true;
    return false;
}
int serial_received(Urb* u) {
    if (held_head == held_tail && serial_room() >= u->done && ours(u)) {
        serial_copy_in(u);
        return 1;
    }   // the stack re-queues it
    if (held_head - held_tail >= kHeld) {
        ++g_stats.urbs_dropped;
        return 1;
    }   // cannot happen: kHeld > urbs
    held[held_head % kHeld] = u;
    held_head = held_head + 1;
    ++g_stats.serial_held;
    return 0;                                                  // ours until pump() recycles it
}
int on_recv_urb(Urb* urb) {
    const Endpoint* ep = reinterpret_cast<const Endpoint*>(urb->ep);
    if (ep && (ep->address & 0x0fu) == (kSerialOut & 0x0fu)) return serial_received(urb);
    const uint32_t h = ring_head;
    if (h - ring_tail >= kRing) {
        ++g_stats.urbs_dropped;
        return 0;
    }   // cannot happen: kRing > every urb that can be out at once
    ring[h % kRing] = urb;
    ring_head = h + 1;
    return 0;                                                  // ours until pump() recycles it
}
// How a class request ends, as the stock CDC class ends its own (88a1313a). The stack counts a data stage's
// bytes in done and then sends wanted - done bytes: a request without a reply ends with both 0 and zlp 1, or the
// stack takes the difference for a reply and puts 64 bytes of the buffer into EP0 in place of the status. A reply
// is its bytes from done 0, at most wLength.
int ep0_end(Urb* ep0) {
    ep0->done = 0;
    ep0->wanted = 0;
    ep0->zlp = 1;
    return 0;
}
int ep0_reply(Urb* ep0, uint32_t bytes) {
    const uint32_t asked = get16(ep0->setup + 6);
    ep0->wanted = bytes < asked ? bytes : asked;
    ep0->done = 0;
    return 0;
}
int on_recv_setup(Urb* ep0) {
    setup_seen = true;
    const uint8_t* s = ep0->setup;
    if ((s[0] & 0x60) != 0x20) return 1;                       // class requests only
    if (s[4] == kIfaceComm) switch (s[1]) {                    // CDC ACM by interface (wIndex)
        case 0x20: {                                               // data stage in: at most wLength of it
            const uint32_t asked = get16(s + 6);
            copy(line_coding, ep0->buf, asked < 7 ? asked : 7);
            ++g_stats.line_codings;
            return ep0_end(ep0);
        }
        case 0x21: copy(ep0->buf, line_coding, 7); return ep0_reply(ep0, 7);
        case 0x22: g_stats.control_lines = get16(s + 2); return ep0_end(ep0);
        case 0x23: return ep0_end(ep0);                            // SEND_BREAK: acknowledged
        default: return 1;
        }
    if (s[4] != kIfaceMtp) return 1;
    switch (s[1]) {
    case 0x64: cancel_flag = true; return ep0_end(ep0);  // Cancel (data stage already in)
    case 0x66: reset_flag = true; return ep0_end(ep0);   // Device Reset
    case 0x67:                                                 // Get Device Status
        put16(ep0->buf, 4);
        put16(ep0->buf + 2, cancel_flag || reset_flag ? 0x2019u : // what comes before pump() has seen it is dropped
                                g_handler && phase == Phase::command && src == Src::none ?
                                                        uint32_t(g_handler->status()) :
                            (in_inflight && sent_count == in_inflight_seen) || phase != Phase::command ? 0x2019u :
                                                                                                         rc_ok);
        return ep0_reply(ep0, 4);
    }
    return 1;
}

// ---- main-loop side ---------------------------------------------------------------------
// Urbs pump() still holds (taken from the ring, not requeued), up to these two ends. After a configuration that is
// what came before it: a host's first request can come before our first pass (a menu start is busy for a
// second or more), in the stack's own urb, and is read as a stranger's.
void free_ours(uint32_t ring_end, uint32_t held_end) {
    // Masked throughout: the stock heap has no lock and the USB interrupt mallocs, and the
    // interrupt may push to the ring while we read ring_head. Longest masked section of the driver:
    // at most kRing (16) free_urb calls, each one buffer free and one urb free in the stock heap.
    const uint32_t m = g_port->mask();
    // By the difference: a pass the event came into may have read past the end already.
    for (; int32_t(ring_end - ring_tail) > 0; ring_tail = ring_tail + 1) g_port->free_urb(ring[ring_tail % kRing]);
    for (; int32_t(held_end - held_tail) > 0; held_tail = held_tail + 1) g_port->free_urb(held[held_tail % kHeld]);
    if (serial_in_urb) {
        serial_stale = serial_in_urb;
        serial_in_urb = 0;
    }   // still the stack's (bus reset): not MTP's
    g_port->unmask(m);
    n_out = 0;
    for (uint32_t i = 0; i != kSerialOutUrbs; ++i) serial_out[i] = 0;
    in_inflight = false;
    src = Src::none;
    phase = Phase::command;
    rx_off = rx_from = h_left = 0;
    if (g_handler) g_handler->cancel(true);            // the transfer is gone with the configuration
}
void requeue(Urb* urb) {                 // recycle (append to the stack's queue)
    const uint32_t m = g_port->mask();
    if (config_gen != main_gen || !ours(urb)) { // a flush came since this urb was taken, or a stranger: it
        g_port->free_urb(urb);           // belongs to an old configuration: ours to free, never re-queued
        g_port->unmask(m);
        return;
    }
    g_port->recycle(urb);
    // The two kicks run interrupt-path stack code from the main loop, admitted separately
    // (MTP_USB_KICK_CALLS); changing them needs the developer's explicit yes.
    Endpoint* ep = reinterpret_cast<Endpoint*>(urb->ep);
    if (ep && !ep->active) {
        g_port->kick(ep);
        ++g_stats.kicks;
        const uint32_t n = ep->address & 0x0f;
        if (ep->active && g_port->rx_parked(n)) {
            g_port->kick_rx(n);
            ++g_stats.kick_rx;
        }
    }
    g_port->unmask(m);
}
void configure() {
    const uint32_t m = g_port->mask();
    want_config = false;
    const uint32_t gen = config_gen;
    const uintptr_t dev = g_dev;
    g_port->unmask(m);
    // Queued urbs: freed by the stack's flush; held ones: freed by free_ours() just before this.
    n_out = 0;
    main_gen = gen;
    phase = Phase::command;
    in_inflight = false;
    src = Src::none;
    for (uint32_t i = 0; i != kOutUrbs; ++i) {
        const uint32_t mm = g_port->mask();
        Urb* u = g_port->alloc(dev, kBulkOut, kOutSize);
        g_port->unmask(mm);
        if (!u) break;
        out_urbs[n_out++] = u;
        out_ep = reinterpret_cast<Endpoint*>(u->ep);
        requeue(u);
    }
    for (uint32_t i = 0; i != kSerialOutUrbs; ++i) {            // the serial's bulk OUT
        const uint32_t mm = g_port->mask();
        Urb* u = g_port->alloc(dev, kSerialOut, kSerialOutSize);
        g_port->unmask(mm);
        if (!u) break;
        serial_out[i] = u;
        requeue(u);
    }
    g_state = State::configured;
}
void respond(uint32_t code, uint32_t n = 0, uint32_t p0 = 0, uint32_t p1 = 0) {
    resp_code = code;
    resp_nparam = n;
    resp_param[0] = p0;
    resp_param[1] = p1;
    if (src == Src::none) phase = Phase::response;
}
uint32_t string_at(uint8_t* p, const char* s) {               // MTP string: count incl. NUL, UTF-16LE
    const uint32_t n = length(s);
    p[0] = uint8_t(n + 1);
    for (uint32_t i = 0; i != n; ++i) put16(p + 1 + 2 * i, uint8_t(s[i]));
    put16(p + 1 + 2 * n, 0);
    return 1 + 2 * (n + 1);
}
uint32_t array16_at(uint8_t* p, const uint16_t* v, uint32_t n) {
    put32(p, n);
    for (uint32_t i = 0; i != n; ++i) put16(p + 4 + 2 * i, v[i]);
    return 4 + 2 * n;
}
void device_info() {
    static const uint16_t ops[] = {op_get_device_info,     op_open_session,          op_close_session,
                                   uint16_t(op_test_sink), uint16_t(op_test_source), uint16_t(op_test_loopback)};
    uint8_t* p = tx_buf + 12;
    put16(p, 100);
    put32(p + 2, 6);
    put16(p + 6, 100);
    p += 8;    // standard 1.00, MTP extension 1.00
    p += string_at(p, "");
    put16(p, 0);
    p += 2;                                          // functional mode
    p += array16_at(p, ops, sizeof(ops) / 2);
    p += array16_at(p, 0, 0);
    p += array16_at(p, 0, 0);           // events, device properties
    p += array16_at(p, 0, 0);
    p += array16_at(p, 0, 0);           // capture, playback formats
    p += string_at(p, kMaker);
    p += string_at(p, kProduct);
    p += string_at(p, "3.2");
    p += string_at(p, kSerial);
    const uint32_t len = uint32_t(p - tx_buf);
    put32(tx_buf, len);
    put16(tx_buf + 4, 2);
    put16(tx_buf + 6, op_get_device_info);
    put32(tx_buf + 8, cur_tx);
    src = Src::buffer;
    src_data = tx_buf;
    src_len = len;
    src_off = 0;
    phase = Phase::data_in;
}
void command(const uint8_t* c, uint32_t len) {
    if (len < 12 || get16(c + 4) != 1) return;                    // not a command: ignore
    const uint32_t np = (len - 12) / 4, p0 = np > 0 ? get32(c + 12) : 0;
    cur_op = get16(c + 6);
    cur_tx = get32(c + 8);
    ++g_stats.mtp_commands;
    if (!marked_command) {
        marked_command = true;
        mark(mark_first_command);
    }
    switch (cur_op) {
    case op_open_session:
        if (g_session_open) return respond(rc_session_already_open, 1, session_id);
        g_session_open = true;
        session_id = p0;
        ++g_stats.sessions_opened;
        return respond(rc_ok);
    case op_close_session:
        if (!g_session_open) return respond(rc_session_not_open);
        g_session_open = false;
        ++g_stats.sessions_closed;
        return respond(rc_ok);
    case op_get_device_info: ++g_stats.device_infos; return device_info();
    case op_test_sink:
    case op_test_loopback:
        g_stats.sink_bytes = 0;
        g_stats.sink_sum = 0;
        out_left = 0;
        out_seen = 0;
        loop_len = 0;
        if (cur_op == op_test_sink && g_sink_hook) g_sink_hook(0, 0, true);
        phase = Phase::data_out;
        return;
    case op_test_source: {
        src = Src::pattern;
        src_len = 12 + p0;
        src_off = 0;
        phase = Phase::data_in;
        put32(tx_buf, src_len);
        put16(tx_buf + 4, 2);
        put16(tx_buf + 6, cur_op);
        put32(tx_buf + 8, cur_tx);
        return;
    }
    }
    respond(rc_operation_not_supported);
}
void data_out(const uint8_t* d, uint32_t len) {
    uint32_t skip = 0;
    if (!out_seen) {                                              // first urb: the data container header
        if (len < 12 || get16(d + 4) != 2) {
            phase = Phase::command;
            return respond(rc_general_error);
        }
        out_left = get32(d) - 12;
        skip = 12;
    }
    out_seen += len;
    uint32_t body = len - skip;
    if (body > out_left) body = out_left;
    const uint8_t* b = d + skip;
    if (cur_op == op_test_loopback) {
        const uint32_t room = kLoopMax - loop_len, n = body < room ? body : room;
        copy(loop_buf + 12 + loop_len, b, n);
        loop_len += n;
    } else {
        uint32_t s = g_stats.sink_sum;
        for (uint32_t i = 0; i != body; ++i) s += b[i];
        g_stats.sink_sum = s;
        if (g_sink_hook && body) g_sink_hook(b, body, false);
    }
    g_stats.sink_bytes += body;
    out_left -= body;
    if (out_left) return;
    if (cur_op == op_test_loopback) {
        put32(loop_buf, 12 + loop_len);
        put16(loop_buf + 4, 2);
        put16(loop_buf + 6, cur_op);
        put32(loop_buf + 8, cur_tx);
        src = Src::buffer;
        src_data = loop_buf;
        src_len = 12 + loop_len;
        src_off = 0;
        phase = Phase::data_in;
        resp_code = rc_ok;
        resp_nparam = 1;
        resp_param[0] = loop_len;
        return;
    }
    phase = Phase::command;
    respond(rc_ok, 2, uint32_t(g_stats.sink_bytes), g_stats.sink_sum);
}
bool test_command(const uint8_t* c, uint32_t len) {
    if (len < 12 || get16(c + 4) != 1) return false;
    const uint32_t op = get16(c + 6);
    return op == op_test_sink || op == op_test_source || op == op_test_loopback;
}
// true: the urb is done (requeue it); false: the handler said not now (rx_off keeps the progress).
bool received(Urb* u) {
    const uint32_t m = g_port->mask(); // the interrupt sets both
    if (u == part_urb) {
        rx_from = rx_off = part_bytes;
        part_urb = 0;
    }
    g_port->unmask(m);
    const uint8_t* const live = u->buf + rx_from;
    const uint32_t len = u->done - rx_from;
    const bool first = rx_off == rx_from;                         // nothing of it delivered yet
    if (phase == Phase::data_out || !g_handler) {
        rx_off = rx_from = 0;
        if (phase == Phase::data_out) data_out(live, len);
        else if (len && phase == Phase::command) command(live, len); // a ZLP: ignored
        return true;
    }
    const bool idle = first && len && g_handler->idle();
    if (idle && phase == Phase::command && src == Src::none && test_command(live, len)) {
        rx_off = rx_from = 0;
        command(live, len);                                       // the driver's test operations (the sink)
        return true;
    }
    if (idle && len >= 12 && get16(live + 4) == 1) {   // a command: the MTP mark
        ++g_stats.mtp_commands;
        if (!marked_command) {
            marked_command = true;
            mark(mark_first_command);
        }
    }
    while (rx_off != u->done) { // not at all for a ZLP after a 512-multiple data phase
        uint32_t n = u->done - rx_off;
        if (n > kHandlerPiece) n = kHandlerPiece;
        n = g_handler->deliver(u->buf + rx_off, n);
        if (!n) {
            ++g_stats.handler_held;
            return false;
        }
        rx_off += n;
        g_stats.handler_in += n;
    }
    rx_off = rx_from = 0;
    return true;
}
// The handler's next IN piece: whole packets, or the rest of the container (ZLP when it is a multiple of 512).
void handler_in() {
    const uint32_t pending = g_handler->pending();
    if (!pending) return;
    if (!h_left) {
        h_left = g_handler->length();
        if (h_left < 12) {
            h_left = 0;
            return;
        }
    }
    uint32_t n = pending;
    bool last = false;
    if (n >= h_left) {
        n = h_left;
        last = true;
    } else {
        n &= ~(uint32_t(kMaxPacket) - 1);
        if (!n) return;
    }
    if (n > kInChunk) {
        n = kInChunk;
        last = false;
    }           // kInChunk: whole packets
    const uint32_t m = g_port->mask();
    Urb* u = g_port->alloc(g_dev, kBulkIn, n);
    g_port->unmask(m);
    if (!u) return;
    const uint32_t got = g_handler->take(u->buf, n);             // n <= pending: all of it
    u->wanted = got;
    u->zlp = last && got % kMaxPacket == 0 ? 1 : 0;
    const uint32_t mm = g_port->mask();
    in_inflight_seen = sent_count;
    const int r = got == n ? g_port->submit_in(u) : -1;
    if (r) g_port->free_urb(u);
    g_port->unmask(mm);
    if (r) {
        h_left = 0;
        return;
    }                               // lost: the host's next command recovers
    in_inflight = true;
    ++g_stats.in_sent;
    ++g_stats.handler_urbs_in;
    g_stats.handler_out += got;
    h_left -= n;
}
bool send(const uint8_t* data, uint32_t len, bool last, uint32_t pat = 0) { // data 0: source container from offset pat
    const uint32_t m = g_port->mask();
    Urb* u = g_port->alloc(g_dev, kBulkIn, len ? len : 1);
    g_port->unmask(m);
    if (!u) return false;
    if (data) copy(u->buf, data, len);
    else
        for (uint32_t i = 0; i != len; ++i) {
            const uint32_t g = pat + i;
            u->buf[i] = g < 12 ? tx_buf[g] : pattern(g - 12);
        }
    u->wanted = len;
    u->zlp = last && len % kMaxPacket == 0 ? 1 : 0;
    const uint32_t mm = g_port->mask();
    in_inflight_seen = sent_count;
    const int r = g_port->submit_in(u);
    if (r) g_port->free_urb(u); // not queued: ours; heap call masked
    g_port->unmask(mm);
    if (r) return false;
    in_inflight = true;
    ++g_stats.in_sent;
    return true;
}
void in_step() {
    if (in_inflight) {
        if (sent_count == in_inflight_seen) return;
        in_inflight = false;
    }
    if (src != Src::none) {
        uint32_t n = src_len - src_off;
        if (n > kInChunk) n = kInChunk;
        const bool last = src_off + n == src_len;
        bool ok;
        if (src == Src::buffer) ok = send(src_data + src_off, n, last);
        else ok = send(0, n, last, src_off); // pattern: header from tx_buf, then data
        if (!ok) return; // try again next pass
        if (src == Src::pattern) g_stats.source_bytes += n;
        src_off += n;
        if (last) {
            src = Src::none;
            if (phase == Phase::data_in) phase = Phase::response;
            if (cur_op != op_test_loopback) {
                resp_code = rc_ok;
                resp_nparam = 0;
            }
        }
        return;
    }
    if (phase == Phase::response) {
        uint8_t r[20];
        const uint32_t len = 12 + 4 * resp_nparam;
        put32(r, len);
        put16(r + 4, 3);
        put16(r + 6, resp_code);
        put32(r + 8, cur_tx);
        for (uint32_t i = 0; i != resp_nparam; ++i) put32(r + 12 + 4 * i, resp_param[i]);
        if (send(r, len, true)) phase = Phase::command;
        return;
    }
    if (g_handler && phase == Phase::command) handler_in();
}
} // namespace

bool begin(const Port& port) {
    if (g_state != State::off) return false;
    g_port = &port;
    const uint32_t written = g_stats.marks_written, failed = g_stats.marks_failed; // set_mark_hook's
    g_stats = Stats();
    g_stats.marks_written = written;
    g_stats.marks_failed = failed;
    ring_head = ring_tail = 0;
    sent_count = 0;
    want_config = want_resume = cancel_flag = reset_flag = false;
    sring_head = sring_tail = 0;
    held_head = held_tail = 0;
    ring_old = held_old = 0;
    out_ep = 0;
    part_urb = 0;
    part_bytes = 0;
    serial_in_urb = serial_stale = 0;
    copy(line_coding, kLineCoding, 7);
    configured_bus = suspended = setup_seen = false;
    marked_setup = marked_config = marked_command = false;
    n_out = 0;
    g_session_open = false;
    phase = Phase::command;
    src = Src::none;
    in_inflight = false;
    if (port.register_driver(&g_driver)) {
        g_port = 0;
        mark(mark_register_refused);
        return false;
    }
    mark(mark_registered);
    mark(mark_before_start);
    port.start(kCompositeFlags); // the boot's only start (its own teardown finds nothing running)
    g_state = State::started;
    mark(mark_after_start);
    return true;
}

void leave(bool) {
    if (g_state == State::off) return;
    const Port& port = *g_port;
    out_ep = 0; // the stack's, which it takes down now
    port.stop(kStopKeepTimer); // teardown through our driver; flags 0x200: no class unregister
    port.unregister_driver(&g_driver);
    free_ours(ring_head, held_head); // everything: USB is stopped
    g_state = State::off;
    g_port = 0;
}

uint32_t serial_available() { return sring_head - sring_tail; }
uint32_t serial_read(uint8_t* out, uint32_t n) {
    const uint32_t have = sring_head - sring_tail;
    if (n > have) n = have;
    const uint32_t at = sring_tail % kSerialRing, end = kSerialRing - at;
    copy(out, serial_ring + at, n < end ? n : end);
    if (n > end) copy(out + end, serial_ring, n - end);
    sring_tail = sring_tail + n;
    return n;
}
namespace {
Urb* g_claimed = 0; // serial_claim's, not submitted yet (main loop)
uint32_t claimed_gen = 0;
}
uint8_t* serial_claim(uint32_t n) {
    if (g_state != State::configured || serial_in_urb || n > kSerialInMax) {
        ++g_stats.serial_busy;
        return 0;
    }
    const uint32_t m = g_port->mask();
    Urb* u = g_port->alloc(g_dev, kSerialIn, n ? n : 1);
    g_port->unmask(m);
    if (!u) {
        ++g_stats.serial_busy;
        return 0;
    }
    g_claimed = u;
    claimed_gen = config_gen;
    return u->buf;
}
int serial_submit(uint32_t n) {
    Urb* const u = g_claimed;
    g_claimed = 0;
    if (!u) return -1;
    u->wanted = n;
    u->zlp = n % kMaxPacket == 0 ? 1 : 0;
    const uint32_t mm = g_port->mask();
    serial_in_urb = u;
    const int r = config_gen == claimed_gen ? g_port->submit_in(u) : -1; // (its endpoint went with the configuration)
    if (r) {
        serial_in_urb = 0;
        g_port->free_urb(u);
    } // not queued: ours; heap call masked
    g_port->unmask(mm);
    if (r) return -1;
    g_stats.serial_tx += n;
    return int(n);
}
int serial_write(const uint8_t* data, uint32_t n) {
    uint8_t* const to = serial_claim(n);
    if (!to) return -1;
    copy(to, data, n);
    return serial_submit(n);
}
bool session_open() { return g_session_open; }

uint32_t pump() {
    if (g_state == State::off) return 0;
    ++g_stats.passes;
    if (reset_flag || cancel_flag) {
        const bool reset = reset_flag;
        if (reset_flag) {
            ++g_stats.resets;
            g_session_open = false;
        } else ++g_stats.cancels;
        reset_flag = cancel_flag = false;
        src = Src::none;
        phase = Phase::command;
        if (g_handler) { // what the ring holds belongs to the old transfer
            g_handler->cancel(reset);
            drop_received();
        }
    }
    if (setup_seen && !marked_setup) {
        marked_setup = true;
        mark(mark_first_setup);
    }
    if (want_resume) { // masked: the stack's event code runs as in its interrupt, and calls on_event(6)
        const uint32_t m = g_port->mask();
        if (want_resume) {
            want_resume = false;
            ++g_stats.resumes;
            g_port->reconfigure(g_dev);
        }
        g_port->unmask(m);
    }
    if (config_gen != main_gen || want_config) {
        // Deconfigured or reconfigured: the stack forgot our queued urbs; free the held ones.
        if (g_state == State::configured) ++g_stats.deconfigures;
        free_ours(ring_old, held_old);
        g_state = State::started;
        main_gen = config_gen;
        if (want_config) {
            configure();
            if (!marked_config) {
                marked_config = true;
                mark(mark_configured);
            }
        }
        return 0;
    }
    for (;;) { // held serial urbs, in order, as room frees
        const uint32_t m = g_port->mask();
        if (held_tail == held_head || serial_room() < held[held_tail % kHeld]->done) {
            g_port->unmask(m);
            break;
        }
        Urb* u = held[held_tail % kHeld];
        serial_copy_in(u);
        held_tail = held_tail + 1;
        g_port->unmask(m);
        requeue(u);
    }
    uint32_t urbs = 0, bytes = 0;
    while (urbs != kOutUrbs && ring_tail != ring_head) {
        Urb* u = ring[ring_tail % kRing];
        if (config_gen != main_gen) break; // configured again meanwhile: it may be the new host's (next pass)
        if (!received(u)) break; // held for the handler
        bytes += u->done;
        ring_tail = ring_tail + 1;
        ++urbs;
        ++g_stats.urbs_received;
        requeue(u);
    }
    in_step();
    if (urbs > g_stats.longest_pass_urbs) g_stats.longest_pass_urbs = urbs;
    if (bytes > g_stats.longest_pass_bytes) g_stats.longest_pass_bytes = bytes;
    return urbs;
}

void drop_received() {
    if (g_state == State::off) return;
    rx_off = rx_from = h_left = 0;
    for (;;) {
        const uint32_t m = g_port->mask();
        const bool newer =
            g_state == State::configured && config_gen != main_gen; // the next pump() drops what is older
        const bool empty = newer || g_state != State::configured || ring_tail == ring_head;
        if (empty && !newer) {
            if (g_state != State::configured) ring_old = ring_head; // pump()'s free_ours() drops it
            note_part();
        }
        g_port->unmask(m);
        if (empty) return;
        Urb* u = ring[ring_tail % kRing];
        ring_tail = ring_tail + 1;
        requeue(u); // reads a packet that waited for a buffer: counted above, or in the ring
    }
}
void set_sink_hook(SinkHook hook) { g_sink_hook = hook; }
void set_handler(const Handler* handler) {
    g_handler = handler;
    rx_off = rx_from = h_left = 0;
}
void set_mark_hook(MarkHook hook) {
    g_mark_hook = hook;
    marks_off = false;
    g_stats.marks_written = g_stats.marks_failed = 0;
}
void mark(uint32_t step) {
    if (!g_mark_hook || marks_off) return;
    if (g_mark_hook(step)) ++g_stats.marks_written;
    else {
        marks_off = true;
        ++g_stats.marks_failed;
    } // a failed mark never stops the probe
}
const char* mark_name(uint32_t step) { return step && step < mark_count ? kMarkNames[step] : kMarkNames[0]; }
State state() { return g_state; }
const Stats& stats() { return g_stats; }
const Driver* driver() { return &g_driver; }

}}
