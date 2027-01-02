#ifndef XYF_BLE_GATE_HPP
#define XYF_BLE_GATE_HPP
#include "ble_evidence.hpp"
#include "ble_session.hpp"

// The last gate before the serial port that can program the Bluetooth chip (docs/architecture/bluetooth-sender.md).
// It trusts nothing the update flow says: it keeps its own place in the transfer, reads the chip's answers itself, holds
// its own verified copy of the image and builds the one frame allowed next. What is sent must equal that frame byte by
// byte. Anything else ends the run: from then on only the frames that leave a session pass (leave()).
namespace xyf_core { namespace ble { namespace {
// The sending switch, in this one place. Off: no prepare, header, data or finish leaves this processor, whatever asks.
// On is for the emulator's synthetic chip alone (bench_unit). Tests on a computer set it as they run.
#if defined(__bfin__) || defined(__ADSPBLACKFIN__)
#if defined(XYF_BLE_SENDER_EMULATOR)
constexpr bool sending = true;
#else
constexpr bool sending = false;
#endif
#else
bool sending = false;
#endif
// The emulator chip's answer after its version. No OP-XY has this one.
#if defined(XYF_BLE_SENDER_EMULATOR) || !(defined(__bfin__) || defined(__ADSPBLACKFIN__))
const char bench_unit[] = "mac:C0_00_00_00_00_01;serial:DRY-RUN1;product_serial:FAKE0001;name:OP-XY;sku:TE033AS001";
#endif

enum class Purpose : Byte { query, verify, write };
enum class Stop : Byte {
    none,
    frame, // not the frame allowed here
    off,   // sending is switched off
    unit,  // not the emulator's chip
    power,
    decision // no unused hold
};

class Gate {
    enum Step : Byte {
        approach,
        opened,
        prepare,
        emptied,
        header,
        data,
        close,
        ended,
        whole,
        exit,
        loader,
        jump,
        runs,
        compare,
        done
    };
    const Byte* image; // this gate's own copy
    owner::OneAttempt* hold;
    hash::Sha256 sent_hash;
    U32 count, asks, offset, chunk_count;
    Purpose purpose;
    Step step;
    Stop stopped;
    Byte reply_route, reply_type, reply_op, greeted;
    bool opening; // the line was just opened: the zeros that clear the chip's receiver come first (ble_uart.hpp begin)
    bool awaits, accepted, fresh, known, app, in_session, started, jumped, erases, leaves, left, unit, broken;
    bool tried, spoke,
        returned; // 1.0.2's last start: its exit left, the application was heard, the loader says 1.0.2 again
    Version version;

    bool stop(Stop why) {
        if (stopped == Stop::none) stopped = why;
        return false;
    }
    bool at_loader(Version v) const { return fresh && known && !app && version == v; }
    bool at_app() const { return known && app && (version == Version::original || version == Version::target); }
    // The one frame: the same bytes on the line, from the zero before it to the one after.
    bool exact(const Wire& wire, Frame& want, bool reply) {
        want.sequence = Byte(count);
        want.route = reply ? Byte(0x83 + ((count & 3) << 4)) : 0x13;
        Wire only;
        if (!encode(want, only) || only.size != wire.size) return false;
        for (U32 i = 0; i < only.size; ++i)
            if (only.data[i] != wire.data[i]) return false;
        reply_route = Byte(0x30 + (want.route >> 4));
        reply_type = Byte(want.type + 1);
        reply_op = want.type == 13 ? want.data[0] : 0;
        awaits = reply;
        ++count;
        return true;
    }
    // A start of 1.0.2. What this gate hears after it says whether the application runs. It counts only after the
    // loader's greeting: in a session, open or closing, the loader never greets and the exit starts nothing.
    // Inline: the build's audit follows every path from the send to one().
    __attribute__((always_inline)) bool start(const Wire& wire) {
        if (!one(wire, 0x18, false)) return false;
        tried = greeted == 0xbb;
        greeted = 0;
        spoke = returned = false;
        return true;
    }
    bool one(const Wire& wire, Byte op, bool reply) {
        Frame f = {};
        f.type = 13;
        f.size = 1;
        f.data[0] = op;
        return exact(wire, f, reply);
    }
    bool ask(const Wire& wire) {
        Frame f = {};
        f.type = 9;
        if (!exact(wire, f, true)) return false;
        known = fresh = false;
        return true;
    }
    // The first thing after an opening, once: three zeros and nothing else. They are no frame to the chip.
    __attribute__((noinline)) bool clears(const Wire& wire) {
        opening = false;
        return wire.size == 3 && !wire.data[0] && !wire.data[1] && !wire.data[2];
    }
    // Everything that can change the chip's flash passes here and nowhere else.
    __attribute__((noinline)) bool programming(const Wire& wire, U32 marker, bool powered) {
        if (!sending) return stop(Stop::off);
        if (!unit) return stop(Stop::unit);
        if (purpose != Purpose::write || marker != pending || !started || !image) return stop(Stop::frame);
        Frame f = {};
        f.type = 13;
        if (step == prepare) {
            // Type 0xb0, the application, 1.0.2, product 0x84000.
            static const Byte only[] = {2, 0, 1, 0, 0, 0, 2, 0, 0, 0xb0, 0, 8, 0x40, 0};
            if (!in_session) return stop(Stop::frame);
            if (!powered) return stop(Stop::power);
            if (!approved(image, release(App::v102).pin)) return stop(Stop::frame);
            f.size = sizeof(only);
            for (U32 i = 0; i < sizeof(only); ++i) f.data[i] = only[i];
            if (!exact(wire, f, true)) return stop(Stop::frame);
            if (!hold || !hold->consume()) return stop(Stop::decision); // spent even if the chip never hears it
            erases = true;
            step = emptied;
        } else if (step == header) {
            const U32 crc = crc16(image, image_bytes);
            static const Byte start[] = {3, 0xbe, 0xef, 0xca, 0xfe, 3, 0, 3, 0xbc, 0x50, 0, 0, 0,    1,
                                         0, 0,    0,    2,    0,    0, 0, 1, 0xf0, 0,    0, 8, 0x40, 0};
            if (!known || app || version != Version::none) return stop(Stop::frame);
            f.size = 65;
            for (U32 i = 0; i < sizeof(start); ++i) f.data[i] = start[i];
            f.data[10] = Byte(crc >> 8);
            f.data[11] = Byte(crc);
            if (!exact(wire, f, true)) return stop(Stop::frame);
            step = data;
        } else if (step == data && accepted && offset < image_bytes) {
            const U32 n = image_bytes - offset < chunk_bytes ? image_bytes - offset : chunk_bytes;
            f.size = Byte(n + 1);
            f.data[0] = 3;
            for (U32 i = 0; i < n; ++i) f.data[i + 1] = image[offset + i];
            if (!exact(wire, f, true) || !sent_hash.update(f.data + 1, n)) return stop(Stop::frame);
            offset += n;
            ++chunk_count;
            if (offset == image_bytes) step = close;
        } else if (step == close && accepted && offset == image_bytes) {
            hash::Digest digest; // of the bytes that left, not of the copy
            if (!sent_hash.finish(digest) || !hash::equal(digest, release(App::v102).pin) || !one(wire, 5, true))
                return stop(Stop::frame);
            step = ended;
        } else return stop(Stop::frame);
        accepted = false;
        return true;
    }
    // Before a session: what the chip itself just said decides.
    bool before(const Wire& wire, Byte op, bool reply, U32 marker) {
        if (op == 9) return ++asks <= 12 && ask(wire);
        if (purpose == Purpose::query) return false;
        if (op == 0x10) return one(wire, op, true);
        if (op == 0xee && reply) { // the application to its loader
            if (!fresh || !at_app()) return false;
            if (sending && !unit) return stop(Stop::unit);
            greeted = 0;
            return one(wire, op, true);
        }
        if (op == 0xee && in_session) { // out of a session left open earlier: the loader restarts
            in_session = false;
            greeted = 0;
            return one(wire, op, false);
        }
        if (op == 0xee) {
            if (purpose != Purpose::write || marker != pending || !known || app) return false;
            if (version != Version::original && !absent(version) && !(version == Version::target && dead()))
                return false;
            if (sending && !unit) return stop(Stop::unit);
            if (!one(wire, op, false)) return false;
            started = true;
            step = opened;
            return true;
        }
        if (op != 0x18 || jumped || in_session) return false;
        const bool target = at_loader(Version::target);
        if (!target && !(purpose == Purpose::write && at_loader(Version::original))) return false;
        jumped = true;
        if (target) return start(wire);
        greeted = 0;
        return one(wire, op, false);
    }
    // After the finish, one order only: still in the session, 1.0.2, out of it, 1.0.2, its start, its two answers.
    bool after(const Wire& wire, Byte op) {
        bool yes = false;
        switch (step) {
        case opened: yes = op == 0x10 && one(wire, op, true); break;
        case emptied: yes = op == 9 && accepted && ask(wire); break;
        case ended: yes = op == 0x10 && accepted && one(wire, op, true); break;
        case whole: yes = op == 9 && in_session && ask(wire); break;
        case exit:
        case jump:
            yes = op == 0x18 && at_loader(Version::target) && (step == jump ? start(wire) : one(wire, op, false));
            greeted = 0;
            break;
        case loader: yes = op == 9 && greeted == 0xbb && ask(wire); break;
        case runs: yes = op == 9 && greeted == 0xaa && ask(wire); break;
        case compare: yes = op == 9 && at_app() && version == Version::target && ask(wire); break;
        default: break;
        }
        if (yes) step = Step(step + 1);
        if (yes && op == 0x10) in_session = false; // until its answer
        if (yes && op == 0x18) in_session = false;
        return yes;
    }
    // Out of a session after a stop. Never the application, and never an exit without one on the chip: that turns it off.
    bool leaving(const Wire& wire, Byte op) {
        if (++asks > 24) return false;
        if (op == 9) return ask(wire);
        if (op == 0x10) {
            in_session = false;
            return one(wire, op, true);
        }
        if (!in_session || left) return false;
        if (op == 0x18 && !at_loader(Version::target) && (erases || !at_loader(Version::original))) return false;
        if (op != 0x18 && op != 0xee) return false;
        left = true;
        in_session = false;
        return one(wire, op, false);
    }

public:
    // For one opening of the line. own: this gate's copy of the image, null for a query or a check.
    void arm(Purpose why, const Byte* own, owner::OneAttempt* decision) {
        image = own;
        hold = decision;
        sent_hash = hash::Sha256();
        count = asks = offset = chunk_count = 0;
        purpose = why;
        step = approach;
        stopped = Stop::none;
        reply_route = reply_type = reply_op = greeted = 0;
        awaits = accepted = fresh = known = app = in_session = started = jumped = erases = leaves = left = unit =
            broken = tried = spoke = returned = false;
        version = Version::unknown;
        opening = true;
    }
    // Whose chip it is: the application's answer, live (hear) or saved before an earlier erase.
    void recognise(const Byte* line, U32 size) {
#if defined(XYF_BLE_SENDER_EMULATOR) || !(defined(__bfin__) || defined(__ADSPBLACKFIN__))
        constexpr U32 head = sizeof("mode:normal;product:OP-XY;sw_version:1.0.1+0;") - 1, n = sizeof(bench_unit) - 1;
        unit = size == head + n;
        for (U32 i = 0; unit && i < n; ++i) unit = line[head + i] == Byte(bench_unit[i]);
#else
        (void)line;
        (void)size;
#endif
    }
    // The same from the digest in a file: of the saved answer, or the one that the progress file names the chip by.
    void recognise(const Original& saved) {
#if defined(XYF_BLE_SENDER_EMULATOR) || !(defined(__bfin__) || defined(__ADSPBLACKFIN__))
        const char head[] = "mode:normal;product:OP-XY;sw_version:1.0.1+0;";
        Byte line[sizeof(head) + sizeof(bench_unit) - 2];
        for (U32 i = 0; i != sizeof(head) - 1; ++i) line[i] = Byte(head[i]);
        for (U32 i = 0; i != sizeof(bench_unit) - 1; ++i) line[sizeof(head) - 1 + i] = Byte(bench_unit[i]);
        Original own = {};
        unit = identity_digest(line, sizeof(line), true, own) && saved.size == own.size;
        for (U32 i = 0; unit && i != own.size; ++i) unit = saved.bytes[i] == own.bytes[i];
#else
        (void)saved;
#endif
    }
    // marker and powered as they are now. True: send exactly this.
    bool admit(const Wire& wire, U32 marker, bool powered) {
        Frame f;
        if (opening) return clears(wire) || stop(Stop::frame);
        if ((stopped != Stop::none && !leaves) || (awaits && !leaves) || broken || !decode(wire, f))
            return stop(Stop::frame);
        const Byte op = f.type == 9 && !f.size ? 9 : f.type == 13 && f.size ? f.data[0] : 0;
        if (leaves) return leaving(wire, op) || stop(Stop::frame);
        if (step == prepare || step == header || step == data || step == close || op == 2 || op == 3 || op == 5)
            return programming(wire, marker, powered);
        const bool yes = step == approach ? before(wire, op, f.route != 0x13, marker) : after(wire, op);
        if (yes && op != 9) fresh = false;
        if (yes && (op == 0x18 || (op == 0xee && f.route != 0x13))) known = false; // it starts something else now
        return yes || stop(Stop::frame);
    }
    // Every frame received, before the flow sees it.
    void hear(const Wire& wire) {
        Frame f;
        if (!decode(wire, f)) return;
        if (f.route == 0x31 && f.type == 5 && f.size) {
            greeted = f.data[0];
            if (greeted == 0xaa) spoke = true;
            if (erases && !leaves && step <= ended) broken = true; // it restarted in the middle
            return;
        }
        if (!awaits || f.route != reply_route || f.type != reply_type || !f.size) return;
        if ((reply_op == 2 || reply_op == 5) && f.data[0] == 0x92) return; // busy: the answer still comes
        awaits = false;
        if (f.type == 10) {
            Identity peer = {};
            known = fresh = metadata(f, peer);
            app = known && !peer.loader;
            version = known ? peer.version : Version::unknown;
            if (app) {
                spoke = true;
                recognise(f.data, f.size);
            }
            if (tried && at_loader(Version::target)) returned = true;
        } else if (reply_op == 0x10) {
            in_session = f.size == 2 && f.data[0] == 0x54 && f.data[1] == 1;
            greeted = 0; // an older one: only a session, open or closing, answers this
        } else accepted = f.size == 1 && f.data[0] == 0x54;
    }
    // From here on no frame can change the chip's flash or start an application.
    void leave() {
        leaves = true;
        broken = awaits = known = fresh = in_session = false;
        asks = 0;
    }
    // 1.0.2 was started and nothing came from it. dead: and the loader, asked afterwards, says 1.0.2 again.
    bool unstarted() const { return tried && !spoke; }
    bool dead() const { return unstarted() && returned; }
    Stop why() const { return stopped; }
    U32 frames() const { return count; }
    U32 chunks() const { return chunk_count; }
    bool opened_session() const { return started; }
    bool erased() const { return erases; } // a prepare left for the chip
    bool answered() const { return known; }
    bool waits() const { return awaits; } // for an answer
    bool application() const { return known && app; }
    Version holds() const { return known ? version : Version::unknown; }
};
}}}
#endif
