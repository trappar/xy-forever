#ifndef XYF_BLE_SESSION_HPP
#define XYF_BLE_SESSION_HPP
#include "ble_owner.hpp"

// Shared with the isolated mode check. This header contains no image transfer or application-start sequence.
// Internal linkage keeps Blackfin calls direct.
namespace xyf_core { namespace ble { namespace {
// none: the loader says that it holds no application. ones: its record is there, with the versions erased, which is no
// application either. unknown: a newer one, or a record that a power cut tore.
enum class Version { unknown, v101, v102, none, ones }; // the first three as App
static inline bool absent(Version v) { return v == Version::none || v == Version::ones; }
static inline Version version_of(App app) { return app > App::v102 ? Version::unknown : Version(app); }
static inline App app_of(Version v) { return v > Version::v102 ? App::none : App(v); }
struct Identity {
    bool loader;
    Version version;
};
__attribute__((noinline)) bool equals(const Byte* p, U32 n, const char* text) {
    for (U32 i = 0; i < n; ++i)
        if (!text[i] || p[i] != Byte(text[i])) return false;
    return !text[n];
}
Version version(const Byte* p, U32 n) {
    static const char texts[][24] = {"1.0.1+0", "1.0.2+0", "0.0.0+0", "65535.65535.65535+65535", "1.0.65535+65535"};
    static const Version versions[] = {Version::v101, Version::v102, Version::none, Version::ones, Version::ones};
    for (U32 i = 0; i != sizeof(texts) / sizeof(*texts); ++i)
        if (equals(p, n, texts[i])) return versions[i];
    return Version::unknown;
}
// Every official application and loader starts its answer with these keys, in this order. What the owner can set (the
// name) and what may be erased (the serial) comes after them, unescaped. So only the start counts: nothing behind it
// can add to these keys, change or hide them, and an answer that starts otherwise is refused.
bool metadata(const Frame& f, Identity& out) {
    U32 at = 0;
    out.loader = !take(f.data, f.size, at, "mode:normal;");
    if (out.loader) at = 0;
    if (out.loader && !take(f.data, f.size, at, "mode:bootloader;")) return false;
    if (!take(f.data, f.size, at, "product:OP-XY;sw_version:")) return false;
    const U32 from = at;
    for (; at < f.size && f.data[at] != ';'; ++at) {
        const Byte c = f.data[at];
        if (Byte(c - '0') > 9 && c != '.' && c != '+') return false;
    }
    if (at == from) return false;
    out.version = version(f.data + from, at - from);
    return !out.loader || (take(f.data, f.size, at, ";bl_version:1000.0.10+0") && (at == f.size || f.data[at] == ';'));
}

constexpr U32 answer_ms = 1000; // a full queue of old frames comes before the answer
constexpr U32 greeting_ms = 2500;

template<class Port> struct Serial {
    Port& io;
    Byte seq;
    bool heard; // the last query had an answer, whatever it said
    bool transfer; // from prepare on: a greeting means that the chip restarted
    bool send(Frame& f, bool reply) {
        Wire wire;
        f.route = reply ? Byte(0x83 + ((seq & 3) << 4)) : 0x13;
        f.sequence = seq++;
        return encode(f, wire) && io.send(wire);
    }
    // The next frame that decodes. Limited by time, never by count: up to 128 frames can be queued, the first damaged
    // when the chip's buffer wrapped.
    bool next(Frame& f, U32 start, U32 timeout) {
        for (;;) {
            Wire wire;
            const U32 elapsed = io.now_ms() - start;
            if (elapsed >= timeout || !io.receive(wire, timeout - elapsed)) return false;
            if (decode(wire, f)) return true;
        }
    }
    bool greet(Byte flag) {
        Frame f;
        const U32 start = io.now_ms();
        while (next(f, start, greeting_ms))
            if (f.route == 0x31 && f.type == 5 && f.size && f.data[0] == flag) return true;
        return false;
    }
    // Skips logs, greetings and answers to other requests. Never answers them.
    bool exchange(Frame& f, Frame& reply, U32 timeout, bool allow_busy = false) {
        if (!send(f, true)) return false;
        const U32 start = io.now_ms();
        while (next(reply, start, timeout)) {
            if (transfer && reply.route == 0x31 && reply.type == 5) return false;
            if (reply.route != Byte(0x30 + (f.route >> 4)) || reply.type != f.type + 1 || !reply.size) continue;
            if (!allow_busy || reply.data[0] != 0x92) return true;
        }
        return false;
    }
    bool info(Identity& peer) {
        Frame f, r;
        f.type = 9;
        f.size = 0;
        heard = exchange(f, r, answer_ms);
        return heard && metadata(r, peer);
    }
    bool ack(Frame& f, U32 timeout, bool busy = false) {
        Frame r;
        return exchange(f, r, timeout, busy) && r.size == 1 && r.data[0] == 0x54;
    }
    bool command(Byte op) {
        Frame f;
        f.type = 13;
        f.size = 1;
        f.data[0] = op;
        return send(f, false);
    }
    // The same answer to the version comes in and out of a session. This one comes only from an open one: outside it the
    // loader is silent, and while it leaves one it says 54 00.
    bool inside() {
        Frame f, r;
        f.type = 13;
        f.size = 1;
        f.data[0] = 0x10;
        return exchange(f, r, answer_ms) && r.size == 2 && r.data[0] == 0x54 && r.data[1] == 1;
    }
    bool holds(Version expected) {
        Identity peer = {};
        return info(peer) && peer.loader && peer.version == expected;
    }
    // A greeting sent before the session opened is read here, not by prepare, which erases.
    bool open() { return command(0xee) && inside(); }

    // The first hardware test is narrower than launching the application. Require the known loader on this
    // very start. One exit, inside the session only, then prove we are back in the same loader.
    Result probe() {
        if (io.marker()) return Result::conflict;
        if (!io.powered()) return Result::battery;
        if (!holds(Version::v101) || !greet(0xbb)) return Result::peer;
        if (io.marker()) return Result::conflict;
        if (!io.powered()) return Result::battery;
        if (!open() || !holds(Version::v101)) return Result::peer;
        if (!command(0x18) || !greet(0xbb) || !holds(Version::v101)) return Result::unconfirmed;
        return Result::probed;
    }
};
}}}
#endif
