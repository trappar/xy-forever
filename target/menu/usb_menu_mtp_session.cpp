#include "menu/usb_menu_recovery.hpp"
// XY Forever USB service (usb_menu.hpp): The MTP session.
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_job_slot.hpp"
#include "menu/usb_menu_files.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "menu/usb_menu_stream.hpp"
#include "menu/usb_menu_install.hpp"
#include "menu/usb_menu_pack_list.hpp"
namespace usb_service {
// ---- The MTP session (mtp_session.hpp). Not a job: enabled when the composite starts (the test build)
// or from the menu's MTP mode row / diag.mtp op 0 (the simulator), it stays until STOP / op 1 (session_leave:
// cancel, the open files closed one per pass, A's window closed) or the boot's end. Each pass runs responder
// steps for at most mtp_slice_ms (one file request each). Only an operation in flight holds the file client
// (mtp_busy): serial file commands, jobs and the menu's writes answer busy meanwhile, never wait; the reverse,
// an MTP operation that needs the files while a job, a window close, a serial upload or the Sound packs page's change on
// A (content_holds) runs, waits for them up to mtp_hold_ms (a pack's peek, A's window settling: a client's copy never
// fails on them), then answers Device_Busy (mtp_prepare). An operation without USB progress for mtp_stall_ms is
// cancelled (the responder closes its file and removes a partial upload). A's write window: opened by the first change, kept while operations run, closed
// by the menu loop's settle window_settle_ms after the last one (as after serial writes).

namespace mr = xyf_core::mtp;
static_assert(sizeof(mr::Table) <= XYF_MTP_TABLE_END - XYF_MTP_TABLE_BEGIN, "the object table's room");
static_assert(sizeof(ms::Session) <= mtp_slot_bytes,
              "the session fits its slot"); // diag.mtp (dev, test only): the test transport
const U32 mtp_slice_ms = 8, mtp_stall_ms = 10000, mtp_serving_ms = 1000, mtp_hold_ms = 5000;
volatile U32 mtp_pass_ms XYF_DATA = 0; // the composite's longest menu-loop pass
volatile U32 mtp_on XYF_DATA = 0; // the session is enabled
static uint32_t mtp_window() { // the first change: A's write window
    if (external_change_blocked()) return P::s_busy;
    sweep_yield();
    recovery_checked = recovery_os = recovery_content = 0;
    const U32 code = enter_writes();
    return code ? code : file_client::mount_ready(mounted); // op 8 again if needed, as file.change
}
static bool put_running() { return uploading(); }
bool mtp_busy() { // an operation in flight, or the leave's closes
    if (!mtp_on) return false;
    const U32 stage = mslot().stage;
    return stage == ms::st_leaving || stage == ms::st_closing ||
           (stage == ms::st_running && (mslot().responder.busy() || mslot().files.write_fd >= 0 || // a write
                                        mslot().files.ahead_asked)); // or read out
}
// The files are not free: the operation waits (unanswered) up to mtp_hold_ms, then answers Device_Busy.
static xyf_core::U32 mtp_wait(ms::Session& m) {
    if (!m.held_ms) m.held_ms = now() | 1u;
    if ((now() | 1u) - m.held_ms < mtp_hold_ms) return mr::r_hold; // (held_ms: now() | 1)
    m.held_ms = 0;
    ++m.refused_busy;
    return mr::r_device_busy;
}
static xyf_core::U32 mtp_prepare(void*) { // before an operation that needs the files
    ms::Session& m = mslot();
    stop_idle_gc();
    if (recovery_pending || job_running() || closing || put_running() || startup_busy() ||
        xy_forever::usb_menu::content_holds())
        return mtp_wait(m);
    // A settle closed A's window, or a new confirmation must see the next change even
    // when a previous MTP operation already opened it. Reads leave the confirmation intact.
    if (!writes_due || package_closed) m.files.window = 0;
    // Speed (2026-11-15): A's check at most once per mtp_serving_ms (a request each; the open window
    // already skipped it).
    // a stale request means op 9 goes out next (mount_ready): A is asked first, whatever the cache says.
    const bool serving =
        mounted != file_client::mounted_stale && (writes_due || (m.served_ms && now() - m.served_ms < mtp_serving_ms));
    if (!serving && a_serving()) m.served_ms = now() | 1u;
    if ((!serving && !m.served_ms) || file_client::mount_ready(mounted) != P::s_ok) { // A gone or silent
        m.files.link = 1;
        m.served_ms = 0;
        return mtp_wait(m);
    }
    m.files.link = 0;
    m.held_ms = 0;
    m.op_started_ms = now();
    return 0;
}
static void mtp_log(void*, xyf_core::U32 code, const xyf_core::U32* params, xyf_core::U32 nparams,
                    xyf_core::U32 response, xyf_core::U32 data) {
    ms::Session& m = mslot();
    uint32_t* e = m.log[m.log_count % ms::log_entries];
    e[0] = (code & 0xffffu) | response << 16;
    e[1] = params[0];
    e[2] = params[1];
    e[3] = params[2];
    e[4] = (data & 0xfu) | (nparams & 0xfu) << 4 | now() << 8;
    ++m.log_count;
    if (response && data < 3) {
        const U32 op_ms = now() - m.command_ms; // speed: the command to its response
        ++m.hist[op_ms < 2 ? 0 : op_ms < 5 ? 1 : op_ms <= 20 ? 2 : 3];
        ++m.operations;
        const U32 took = now() - m.op_started_ms;
        if (m.op_started_ms && took > m.longest_op_ms) m.longest_op_ms = took;
        m.op_started_ms = 0;
    }
}
static void mtp_say(bool force) {
#if defined(XYF_SIM)
    static char mtp_numbers[2][12];
    ms::Session& m = mslot();
    const U32 t = now();
    if (!force && t - m.said_ms < job_say_ms) return;
    m.said_ms = t;
    decimal_text(mtp_numbers[0], m.bytes_in);
    decimal_text(mtp_numbers[1], m.bytes_out);
    ::xyf_sim::log("mtp screen: stage=%u in=%s out=%s link=%u", m.stage, mtp_numbers[0], mtp_numbers[1], m.files.link);
    if (m.stage == ms::st_ended) say("MTP mode ended.", m.files.link ? "Processor A did not answer." : "", "", "");
    else if (m.stage != ms::st_running) say("MTP mode", "Leaving...", "", "");
    else say("MTP mode", mtp_numbers[0], mtp_numbers[1], m.files.link ? "A lost: STOP to leave" : "STOP to leave");
#else
    (void)force;                                                         // the device: the menu stays (the MTP mark)
#endif
}
// the unit's own serial number, as the stock USB stack sends it in every mode (iSerialNumber) and the stock
// dev-menu MTP repeats in DeviceInfo: the stock metadata's "serial" (8 characters), from its RAM copy, which the
// stack's controller start (88a08d90 through 88a34edc) takes with each byte outside 0x20..0x7e made '0'. A plain
// memory read; empty (the simulator; a unit without one): DeviceInfo says "0".
static char unit_serial_text[17] XYF_BOOT_ZERO = {};
const char* unit_serial() {
    const U32 metadata_serial = 0x8803d880u;
    U32 n = 0;
    for (; n != sizeof(unit_serial_text) - 1 && byte(metadata_serial + n); ++n) {
        const uint8_t c = byte(metadata_serial + n);
        unit_serial_text[n] = c < 0x20 || c > 0x7e ? '0' : char(c);
    }
    unit_serial_text[n] = 0;
    return unit_serial_text;
}
U32 session_enter() {
    if (mtp_on && mslot().stage != ms::st_ended) return P::s_busy;
    ms::Session& m = mslot();
    ms::files_init(m.files, &mounted, mtp_window);
    mr::FileOps ops = ms::file_ops(m.files);
    ops.prepare = mtp_prepare;
    ops.log = mtp_log;
    m.responder.init(ops, *XYF_PTR(mr::Table*, XYF_MTP_TABLE_BEGIN));
    m.responder.set_serial(unit_serial());
    m.in.length = m.in.sent = 0;
    m.stage = ms::st_running;
    m.bytes_in = m.bytes_out = m.longest_ms = m.steps = m.cancels = m.said_ms = 0;
    m.stalls = m.refused_busy = m.log_count = m.operations = m.longest_op_ms = m.op_started_ms = m.held_ms = 0;
    m.hist[0] = m.hist[1] = m.hist[2] = m.hist[3] = m.command_ms = m.served_ms = 0;
    m.started_ms = m.progress_ms = now();
    mtp_on = 1;
    mtp_say(true);
    return P::s_ok;
}
static U32 session_leave() {
    if (!mtp_on || mslot().stage == ms::st_ended) return P::s_state;
    ms::Session& m = mslot();
    if (m.stage == ms::st_running) {
        m.responder.cancel();
        m.stage = ms::st_leaving;
        mtp_say(true);
    }
    return P::s_ok;
}
void mtp_pump() {
    if (!mtp_on) return;
    ms::Session& m = mslot();
    if (mtp_busy()) { // a file.hash lets go of its file first, a read stream is closed: the read-ahead buffer is MTP's
        hash_suspend();
        read_stream_forget();
        mtp_files_ms = now() | 1u;
    }
    const U32 start = now();
    if (m.stage == ms::st_running) {
        // Speed (cache): the job changes files. Not the idle collection, which runs some 10 s after every start: it only
        // removes blobs, which MTP never lists. Nothing is learnt while a job runs (mtp_prepare), so the first pass forgets.
        if (job_running_not_gc()) m.responder.invalidate();
        const uint16_t off = xy_forever::usb_menu::mtp_off() ? mr::r_access_denied : 0; // USB mode Serial
        m.responder.refuse(boot_running() ? uint16_t(mr::r_device_busy) : off); // a boot runs
        for (;;) { // one file request per step
            if (!m.responder.step()) break;
            ++m.steps;
            m.progress_ms = now();
            if (now() - start >= mtp_slice_ms) break;
        }
        if (!m.responder.busy()) ms::collect(m.files); // a write (read) left out, MTP idle
        if (m.responder.busy()) {
            if (writes_due) writes_ms = now(); // A's window stays while operations run
            if (now() - m.progress_ms > mtp_stall_ms) {
                m.responder.cancel();
#if defined(XYF_MTP_USB)
                xyf::mtp_usb::drop_received();
#endif
                ++m.stalls;
                m.progress_ms = now();
            }
        } else {
            m.progress_ms = now();
            m.held_ms = 0; // (a cancelled wait)
        }
        if (m.files.put[0]) { // a copy into the inbox: a delete mark on its name goes
            inbox_put_name(m.files.put);
            m.files.put[0] = 0;
        }
        mtp_say(false);
    } else if (m.stage == ms::st_leaving) {
        if (m.responder.step()) return; // the cancel: close, remove a partial upload
        U32 i = 0;
        while (i != ms::max_open && m.files.open[i] < 0) ++i;
        const mr::FileOps ops = ms::file_ops(m.files);
        if (i != ms::max_open) ops.close(ops.context, m.files.open[i]); // one request per pass
        else {
            ms::collect(m.files);
            m.stage = ms::st_closing;
            settle_begin();
        } // op 9 when a change opened it
    } else if (m.stage == ms::st_closing && !closing) {
        m.stage = ms::st_ended;
        mtp_say(true);
    }
    const U32 pass = now() - start;
    if (pass > m.longest_ms) m.longest_ms = pass;
}
#if defined(XYF_MTP_USB)
// The composite's MTP interface (mtp_usb::Handler) over the session's responder.
bool mtp_live() { return mtp_on && mslot().stage == ms::st_running; }
uint32_t h_deliver(const uint8_t* data, uint32_t n) {
    ms::Session& m = mslot();
    const bool command = mtp_live() && !m.responder.busy() && n >= 12 && data[4] == 1 && !data[5];
    const U32 took = mtp_live() ? m.responder.receive(data, n) : 0u;
    if (!took) return 0;
    if (command) m.command_ms = now(); // speed: the operation's start
    m.bytes_in += took;
    m.progress_ms = now();
    return took;
}
uint32_t h_pending() { return mtp_live() ? mslot().responder.pending() : 0u; }
uint32_t h_length() { return mtp_live() ? mslot().responder.staged_length() : 0u; }
uint32_t h_take(uint8_t* out, uint32_t n) {
    ms::Session& m = mslot();
    const U32 got = mtp_live() ? m.responder.take(out, n) : 0u;
    m.bytes_out += got;
    if (got) m.progress_ms = now();
    return got;
}
bool h_idle() { return !mtp_live() || !mslot().responder.busy(); }
void h_cancel(bool reset) {
    ms::Session& m = mslot();
    if (!mtp_live() || (!m.responder.busy() && !(reset && m.responder.session_open()))) return;
    if (reset) m.responder.reset();
    else m.responder.cancel();
    ++m.cancels;
}
uint16_t h_status() { return mtp_live() ? uint16_t(mslot().responder.device_status()) : uint16_t(mr::r_ok); }
#endif
// diag.mtp: u8 op, then: 0 enter, 1 leave, 2 one bulk-OUT transfer (s_busy: not taken now, send it again),
// 3 u32 room: bulk-IN bytes (reply u32 status, u32 zlp, bytes), 4 cancel, 5 state (u32 status, then stage,
// bytes in, bytes out, longest pass ms, device status, link, steps, file requests, busy, stalls, refused busy,
// operations, longest operation ms, log count; speed, 2026-11-15: GetObjectInfo answered from the listing, read
// and write requests, their bytes, operations under 2 ms, 2-4, 5-20, over 20 ms, the longest menu-loop pass ms
// (the composite's; 0 without it)), 6 the operations log (u32 status, u32 count, then up to
// log_entries entries of 5 words, oldest first: mtp_session.hpp).
void mtp_tunnel(uint8_t seq, const uint8_t* payload, U32 length) {
    ms::Session& m = mslot();
    const uint8_t op = length ? payload[0] : 0xff;
    const bool live = mtp_on && m.stage == ms::st_running;
    U32 code = P::s_ok, n = 4;
    if (op == 0 && length == 1) code = session_enter();
    else if (op == 1 && length == 1) code = session_leave();
    else if (op == 2 && length > 1 && length - 1 <= mr::buffer_bytes) {
        if (!live) code = P::s_state;
        else {
            U32 took = m.responder.receive(payload + 1, length - 1);
            if (!took) code = P::s_busy;
            while (took && took != length - 1) { // a whole piece is written before the rest is taken
                const U32 more = m.responder.receive(payload + 1 + took, length - 1 - took);
                if (!more && !m.responder.step()) break;
                took += more;
            }
            m.bytes_in += took;
        }
    } else if (op == 3 && length == 5) {
        U32 room = P::get32(payload + 1);
        if (room > read_range_max - 8) room = read_range_max - 8;
        U32 got = 0, zlp = 0;
        if (!live) code = P::s_state;
        else {
            got = m.responder.take(files + 8, ms::phase_room(m.in, room)); // never past a container's end
            zlp = got && ms::phase_zlp(m.in, files + 8, got) ? 1u : 0u;
            m.bytes_out += got;
        }
        P::put32(files + 4, zlp);
        n = 8 + got;
    } else if (op == 4 && length == 1) {
        if (!live) code = P::s_state;
        else {
            m.responder.cancel();
            ++m.cancels;
            m.in.length = m.in.sent = 0;
        }
    } else if (op == 5 && length == 1) {
        const U32 values[22] = {mtp_on ? m.stage : 0u,
                                m.bytes_in,
                                m.bytes_out,
                                m.longest_ms,
                                live ? U32(m.responder.device_status()) : 0u,
                                m.files.link,
                                m.steps,
                                m.files.requests,
                                mtp_busy() ? 1u : 0u,
                                m.stalls,
                                m.refused_busy,
                                m.operations,
                                m.longest_op_ms,
                                m.log_count,
                                m.responder.cache_hits(),
                                m.files.data_requests,
                                m.files.data_bytes,
                                m.hist[0],
                                m.hist[1],
                                m.hist[2],
                                m.hist[3],
                                mtp_pass_ms};
        for (U32 i = 0; i != 22; ++i) P::put32(files + 4 + 4 * i, values[i]);
        n = 92;
    } else if (op == 6 && length == 1) {
        const U32 count = mtp_on ? m.log_count : 0u, first = count > ms::log_entries ? count - ms::log_entries : 0u;
        P::put32(files + 4, count);
        n = 8;
        for (U32 i = first; i != count; ++i)
            for (U32 k = 0; k != 5; ++k, n += 4) P::put32(files + n, m.log[i % ms::log_entries][k]);
    } else code = xyf::unlisted_op::status(payload, length, 6); // not in protocol/v1.json yet
    P::put32(files, code);
    result.last_status = code;
    send(t_mtp_tunnel, seq, files, n);
}
}
