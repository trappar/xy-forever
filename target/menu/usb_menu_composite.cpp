// XY Forever USB service (usb_menu.hpp): Serial and MTP as one composite USB device.
#include "menu/usb_menu_composite.hpp"
#include "menu/usb_menu_transport.hpp"
#include "menu/usb_menu_mtp_session.hpp"
#include "menu/usb_menu_entry.hpp"
#include "menu/usb_menu_home.hpp"
namespace xy_forever { namespace usb_menu {
#if defined(XYF_MTP_USB)
// ---- Serial + MTP as one composite device ------------------------------------------
// USB is started once per boot and never stopped or restarted inside it (serial and MTP both always on): every
// boot whose boot-time USB check passed (menu_start_usb) starts the composite in the menu loop's first pass
// when the MTP span gate passes, else the stock serial service. Every pass of the menu loop pumps it (composite_turn).
// Not bounded by us: the controller init inside the stock start (88a0bf86) waits 5 ticks of timer 7 (record
// 030); timer 7 is open at a boot's first start.
U32 last_commands XYF_DATA = 0;
U32 mtp_ms XYF_DATA = 0;                     // now() at the last MTP command or operation
U32 turn_ms XYF_DATA = 0;                    // the last composite_turn
using xyf::spans::crc_at; // stock code on B
// Not identity() again (the live serial service changes five words of usb_spans.hpp).
// Rule: the MTP start skips the second identity() (mtp_usb_gate.hpp). The boot-time identity() must have
// passed (menu_start_usb: usb_off 0, menu_usb 2). Then engine_identity()'s spans (mtp_spans.hpp), then the
// driver's own (mtp_usb_spans.hpp, TX start), all on B. In usb_begin: before USB starts.
bool probe_spans() {
    const gate::Spans engine = {xyf::mtp_spans::table, xyf::mtp_spans::count};
    const gate::Spans driver = {xyf::mtp_usb_spans::table, xyf::mtp_usb_spans::count};
    return gate::passes<crc_at>(menu_usb == 2u && !usb_off, engine, driver);
}
// The first pass of the menu loop (menu_start_usb deferred the start): the boot's only start, whatever USB mode says
// (the mode turns serial or MTP off in our own code, live: usb_menu_settings.cpp serial_off, mtp_off; a driver change
// within a boot froze B twice).
void usb_begin() {
    if (probe_spans()) {                                                 // stock code as checked, before any start
        result.stock_callback = cdc_callback();                          // unchanged (menu_release restores it)
        turn_ms = now();
        session_enter();                                                 // the responder on the MTP interface
        if (mu::begin(mu::stock_port(), mtp_handler)) {                  // register, start(0x200)
            composite_on = 1;
            return;
        }
        mtp_on = 0;
    }
    set_cdc_callback(0);
    usb_start();
}
// The MTP mark's clock (mtp_ms): a new command, or an operation still in flight. A long one (a 226 MB
// SendObject: 55 s) counts from its end, not from its command: else, once it answered, the mark
// were off (mtp_seen: no command for 5 s) until the host's next command, a frame or two later.
void mtp_clock() {
    if (mu::stats().mtp_commands != last_commands) {
        last_commands = mu::stats().mtp_commands;
        mtp_ms = now();
    } else if (last_commands && mtp_busy()) mtp_ms = now();
}
// Every pass of home_pump with the composite up: the driver's pass, the MTP mark's clock.
void composite_turn() {
    if (!composite_on) return;
    const U32 t = now();
    if (t - turn_ms > mtp_pass_ms) mtp_pass_ms = t - turn_ms;            // one pass of the menu loop
    turn_ms = t;
    mu::pump();
    mtp_clock();
}
// Speed (2026-11-15): while MTP traffic is active (an operation in flight, IN bytes staged, or a command within
// mtp_recent_ms), the menu-loop pass keeps running driver passes and responder steps: a small operation is
// answered in this pass (command in, data and response out: 1-3 ms instead of two or three 6 ms passes) and a
// transfer streams (each file request's 1 KiB goes out while the next is read). The burst ends after
// mtp_quiet_ms without USB or responder progress, or after mtp_burst_ms (the menu still redraws between
// bursts).
const U32 mtp_burst_ms = 40, mtp_quiet_ms = 3, mtp_recent_ms = 300;
bool mtp_traffic() {
    if (!composite_on || !mtp_live()) return false;
    const ms::Session& m = mslot();
    return m.responder.busy() || m.responder.pending() || now() - mtp_ms <= mtp_recent_ms;
}
void mtp_burst() {
    if (!mtp_traffic()) return;
    ms::Session& m = mslot();
    const U32 start = now();
    U32 moved = now();
    while (now() - start < mtp_burst_ms) {
        const U32 before = m.bytes_in + m.bytes_out + m.steps;
        mu::pump();
        mtp_clock();
        mtp_pump();
        if (m.bytes_in + m.bytes_out + m.steps != before) moved = now();
        else if (now() - moved >= mtp_quiet_ms) break;
    }
}
#endif
}}
