// The sender's last gate alone: the whole run of frames it allows, and at each point everything else refused.
#include "ble_gate.hpp"
#include "ble_model.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace xyf_core { namespace ble {
// The gate compares with the official applications. Synthetic ones stand in here, with their own sums.
const Release& release(App app) {
    static const Release rows[] = {
        {},
        {App::v101, 1, "1.0.1", "", "", 244280, xyf_sim::bluetooth::fixtures[0]},
        {App::v102, 2, "1.0.2", "", "", 244816, xyf_sim::bluetooth::fixtures[1]},
    };
    return rows[app == App::v101 ? 1 : app == App::v102 ? 2 : 0];
}
bool image_size(U32 bytes) { return bytes == 244280 || bytes == 244816; }
bool approved(const Byte* image, const Release& want) {
    hash::Sha256 sha;
    hash::Digest got;
    return image && want.bytes && sha.update(image, want.bytes) && sha.finish(got) && hash::equal(got, want.pin);
}
}}
using namespace xyf_core;
using namespace xyf_core::ble;
namespace {
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
        if (!(x)) {                                                                                                    \
            std::fprintf(stderr, "%s:%d: %s (frame %u)\n", __FILE__, __LINE__, #x, unsigned(at_frame));                \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    while (0)
U32 at_frame = 0;
const std::string me = "mac:C0_00_00_00_00_01;serial:DRY-RUN1;product_serial:FAKE0001;name:OP-XY;sku:TE033AS001",
                  loader = ";bl_version:1000.0.10+0";
std::string app(const char* v) { return "mode:normal;product:OP-XY;sw_version:" + std::string(v) + "+0;" + me; }
std::string boot(const char* v) { return "mode:bootloader;product:OP-XY;sw_version:" + std::string(v) + "+0" + loader; }

// One step of a good run: a request, its reply (none: empty), the greeting that follows it (0: none).
struct Turn {
    Frame f;
    std::string reply;
    Byte greeting;
};
using Run = std::vector<Turn>;
Frame frame(Byte type, const std::string& data) {
    Frame f = {};
    f.type = type;
    f.size = Byte(data.size());
    std::memcpy(f.data, data.data(), data.size());
    return f;
}
Turn ask(const std::string& answer) { return {frame(9, ""), answer, 0}; }
Turn op(Byte code, const std::string& answer, Byte greeting = 0) {
    return {frame(13, std::string(1, char(code))), answer, greeting};
}
const std::string ok(1, char(0x54)), open = ok + char(1);
// The way this run goes, and that version's numbers, written down here again.
App to = App::v102;
std::vector<Byte> image;
const char *was, *now;
U32 chunks, last; // of the image, and the whole run's last frame
App other_way() { return to == App::v102 ? App::v101 : App::v102; }
void way(App target) {
    to = target;
    image = xyf_sim::bluetooth::sample(target);
    was = target == App::v102 ? "1.0.1" : "1.0.2";
    now = target == App::v102 ? "1.0.2" : "1.0.1";
    chunks = target == App::v102 ? 988 : 985;
    last = chunks + 19;
}
// The whole run: from the loader, one attempt, to the new application's identity.
Run whole() {
    Run r = {ask(boot(was)),     ask(boot(was)), op(0x18, "", 0xaa), ask(app(was)), ask(app(was)),
             op(0xee, ok, 0xbb), ask(boot(was)), op(0xee, ""),       op(0x10, open)};
    std::string prepare("\x02\0\x01\0\0\0-\0\0\xb0\0\x08\x40\0", 14);
    prepare[6] = to == App::v102 ? 2 : 1;
    r.push_back({frame(13, prepare), ok, 0});
    r.push_back(ask(boot("0.0.0")));
    std::string head("\x03\xbe\xef\xca\xfe\x03\0\x03----\0\x01\0\0\0-\0\0\0\x01\xf0\0\0\x08\x40\0", 28);
    head.resize(65);
    const U32 size = U32(image.size()), crc = crc16(image.data(), size);
    head[8] = char(to == App::v102 ? 0xbc : 0xba);
    head[9] = char(to == App::v102 ? 0x50 : 0x38);
    head[17] = to == App::v102 ? 2 : 1;
    head[10] = char(crc >> 8);
    head[11] = char(crc);
    r.push_back({frame(13, head), ok, 0});
    for (U32 i = 0; i < size; i += chunk_bytes)
        r.push_back(
            {frame(13, "\x03" + std::string(image.begin() + i, image.begin() + std::min(i + chunk_bytes, size))), ok,
             0});
    for (const Turn& t : {op(5, ok), op(0x10, open), ask(boot(now)), op(0x18, "", 0xbb), ask(boot(now)),
                          op(0x18, "", 0xaa), ask(app(now)), ask(app(now))})
        r.push_back(t);
    return r;
}
struct Bench {
    Gate gate;
    std::shared_ptr<owner::OneAttempt> hold = std::make_shared<owner::OneAttempt>(true); // a copy shares it
    U32 marker = pending;
    bool powered = true;
    explicit Bench(Purpose p = Purpose::write, bool clear = true, App target = to) {
        gate.arm(p, target, image.data(), hold.get());
        if (clear) CHECK(gate.admit({{0, 0, 0}, 3}, marker, powered));
    }
    Wire wire(const Turn& t, int shift = 0) const {
        Frame f = t.f;
        const U32 n = gate.frames() + U32(shift);
        f.sequence = Byte(n);
        f.route = t.reply.empty() ? 0x13 : Byte(0x83 + ((n & 3) << 4));
        Wire w;
        CHECK(encode(f, w));
        return w;
    }
    bool send(const Turn& t) { return gate.admit(wire(t), marker, powered); }
    void hear(Byte route, Byte type, const std::string& data) {
        Frame f = frame(type, data);
        f.route = route;
        Wire w;
        CHECK(encode(f, w));
        gate.hear(w);
    }
    void greet(Byte flag) { hear(0x31, 5, std::string(1, char(flag))); }
    void answer(const Turn& t) {
        const U32 n = gate.frames() - 1;
        if (!t.reply.empty()) hear(Byte(0x38 + (n & 3)), t.f.type + 1, t.reply);
        if (t.greeting) greet(t.greeting);
    }
    void go(const Run& r, U32 from, U32 to) {
        for (U32 i = from; i != to; ++i) {
            CHECK(send(r[i]));
            answer(r[i]);
        }
    }
};
bool programs(const Frame& f) { return f.type == 13 && (f.data[0] == 2 || f.data[0] == 3 || f.data[0] == 5); }

// Refused, and the run is over: the right frame after it is refused too.
void refuses(const Bench& b, const Wire& wrong, const Turn& right) {
    Gate g = b.gate;
    CHECK(!g.admit(wrong, b.marker, true));
    CHECK(g.why() != Stop::none);
    CHECK(!g.admit(b.wire(right), b.marker, true));
}
void refuses(const Bench& b, const Turn& wrong, const Turn& right) { refuses(b, b.wire(wrong), right); }

void every_wrong_frame() {
    const Run r = whole();
    CHECK(r.size() == last + 1);
    Bench b;
    for (U32 i = 0; i != r.size(); ++i) {
        at_frame = i;
        const Turn& t = r[i];
        const bool sample = i < 15 || i > last - 10 || i % 97 == 0;
        if (sample && programs(t.f)) {
            for (U32 k = 0; k != t.f.size; ++k) { // a changed byte, the type 0xb1 and the offset among them
                Turn w = t;
                w.f.data[k] ^= k & 1 ? 0x80 : 1;
                refuses(b, w, t);
            }
            for (int d : {-1, 1}) { // another length
                Turn w = t;
                w.f.size = Byte(w.f.size + d);
                if (w.f.size <= sizeof(w.f.data)) refuses(b, w, t); // (longer than a frame holds)
            }
            for (U32 other : {i - 1, i + 1, i + 2, 9u, 11u, 12u, last - 8, last - 7}) // order, repeat, another offset
                if (std::memcmp(&r[other].f, &t.f, sizeof(Frame))) refuses(b, r[other], t);
            Bench low = b;
            low.marker = 0;
            CHECK(!low.send(t));
        }
        if (sample) {
            refuses(b, b.wire(t, 1), t); // another sequence
            refuses(b, b.wire(t, -1), t);
            Wire w = b.wire(t);
            w.data[w.size - 2] ^= 1; // a damaged checksum or code
            refuses(b, w, t);
            w = b.wire(t);
            if (w.size != sizeof(w.data)) {
                w.data[w.size++] = 0;
                refuses(b, w, t);
            }
            for (U32 code = 0; code < 256;
                 code += i == 11 ? 17 : 1) { // any other order of one byte (the header is slow)
                if (code == t.f.data[0] && t.f.size) continue;
                const bool fits = i < 9 && (code == 0x10 || code == 0xee); // harmless, checked by what the chip said
                Gate g = b.gate;
                const bool yes = g.admit(b.wire(op(Byte(code), code == 0xee ? "" : ok)), b.marker, true);
                CHECK(!yes || fits);
            }
        }
        CHECK(b.send(t));
        if (sample && !t.reply.empty()) {
            const Turn& next = r[std::min<U32>(i + 1, last)];
            Gate g = b.gate; // no reply, then a damaged one
            CHECK(!g.admit(b.wire(next), b.marker, true));
            if (programs(t.f)) {
                Bench bad = b, again = b;
                bad.hear(Byte(0x38 + (i & 3)), 14, std::string(1, char(0x84)));
                CHECK(!bad.send(next));
                again.answer(t); // the chip restarted in the middle
                again.greet(0xbb);
                CHECK(!again.send(next));
                Bench stale = b; // an older answer
                stale.hear(Byte(0x38 + ((i + 1) & 3)), 14, ok);
                CHECK(!stale.send(next));
            }
        }
        b.answer(t);
    }
    CHECK(b.gate.chunks() == chunks && b.gate.erased() && b.gate.why() == Stop::none);
    for (const Turn& t : {r[0], r[9], r[12], r[last - 7], r[last - 2]}) { // one frame too many
        Gate g = b.gate;
        CHECK(!g.admit(b.wire(t), b.marker, true));
    }
}
void switched_off() {
    const Run r = whole();
    sending = false;
    Bench b;
    b.go(r, 0, 9);
    for (const Turn& t : {r[9], r[11], r[12], r[last - 7]}) {
        Gate g = b.gate;
        CHECK(!g.admit(b.wire(t), pending, true) && g.why() == Stop::off);
    }
    CHECK(!b.send(r[9]) && !b.gate.erased() && b.hold->consume()); // not even the hold is spent
    b.gate.leave(); // out of the session by its exit, never the application
    b.go({op(0x10, open), ask(boot(was))}, 0, 2);
    Gate wrong = b.gate;
    CHECK(!wrong.admit(b.wire(r[9]), pending, true));
    b.go({op(0x18, "", 0xbb), ask(boot(was))}, 0, 2);
    CHECK(!b.send(op(0x18, "")));
    sending = true;
}
void holds_and_units() {
    const Run r = whole();
    Bench b;
    b.go(r, 0, 9);
    Bench low = b;
    low.powered = false;
    CHECK(!low.send(r[9]) && low.gate.why() == Stop::power && !low.gate.erased());
    b.hold->consume();
    CHECK(!b.send(r[9]) && b.gate.why() == Stop::decision && !b.gate.erased());
    Bench other; // another unit: refused before its session
    other.go(r, 0, 4);
    Turn named = r[4];
    named.reply.replace(named.reply.find("FAKE"), 4, "REAL");
    other.go({named}, 0, 1);
    CHECK(!other.send(r[5]) && other.gate.why() == Stop::unit);
    Bench empty; // no application to say whose it is, and nothing saved
    empty.go({ask(boot("0.0.0"))}, 0, 1);
    CHECK(!empty.send(r[7]) && empty.gate.why() == Stop::unit);
    Bench query(Purpose::query);
    for (U32 code = 0; code != 256; ++code) {
        Gate g = query.gate;
        CHECK(!g.admit(query.wire(op(Byte(code), ok)), pending, true));
    }
    Bench check(Purpose::verify); // a check starts the target and nothing else
    check.go({ask(boot(now))}, 0, 1);
    CHECK(!Bench(check).send(r[7]) && !Bench(check).send(r[9]));
    check.go({op(0x18, "", 0xaa), ask(app(now))}, 0, 2);
    Bench old(Purpose::verify);
    old.go({ask(boot(was))}, 0, 1);
    CHECK(!old.send(op(0x18, "")));
}
// After an erase without an application on the chip an exit would turn it off.
void leaving() {
    const Run r = whole();
    Bench b;
    b.go(r, 0, 500);
    b.gate.leave();
    b.go({op(0x10, open), ask(boot("0.0.0"))}, 0, 2);
    CHECK(!Bench(b).send(op(0x18, "")) && !Bench(b).send(r[500]) && !Bench(b).send(r[last - 7]));
    b.go({op(0xee, "", 0xbb), ask(boot("0.0.0"))}, 0, 2);
    CHECK(!b.send(op(0xee, "")));
}
// A target that doesn't start: written again only after this gate saw its start fail, in this run.
void rewriting() {
    const Run r = whole();
    const Turn there = ask(boot(now)), start = op(0x18, "");
    Original own = {}, other;
    const std::string line = app(was);
    CHECK(identity_digest(reinterpret_cast<const Byte*>(line.data()), U32(line.size()), other_way(), own));
    other = own;
    other.bytes[31] ^= 1;
    const auto fresh = [&](const Original& saved) {
        Bench b;
        b.gate.recognise(saved);
        b.greet(0xbb);
        b.go({there}, 0, 1);
        return b;
    };
    // An exit in a session that nobody noticed, or in one that is closing, is no start.
    for (const std::string& state : {std::string(), open, ok + char(0)}) {
        Bench quiet;
        quiet.gate.recognise(own);
        if (!state.empty()) {
            quiet.greet(0xbb); // from before the session
            quiet.go({op(0x10, state)}, 0, 1);
        }
        quiet.go({there}, 0, 1);
        if (state == open) {
            CHECK(!quiet.send(start));
            continue;
        }
        quiet.go({start, there}, 0, 2);
        CHECK(!quiet.gate.unstarted() && !quiet.gate.dead() && !quiet.send(r[7]));
    }
    Bench b = fresh(own);
    CHECK(!Bench(b).send(r[7])); // no start yet
    CHECK(b.send(start) && b.gate.unstarted() && !b.gate.dead());
    CHECK(!Bench(b).send(r[7])); // nothing heard after it
    Bench runs = b, late = b, older = b, one = b;
    runs.greet(0xaa);
    runs.greet(0xbb);
    runs.go({there}, 0, 1);
    CHECK(!runs.gate.dead() && !runs.send(r[7]));
    late.go({ask(app(now))}, 0, 1); // no greeting, but it answers
    late.go({there}, 0, 1);
    CHECK(!late.gate.dead() && !late.send(r[7]));
    older.go({ask(boot("1.0.3"))}, 0, 1);
    CHECK(!older.send(r[7]));
    one.greet(0xbb); // a greeting alone, it may be an old one
    CHECK(!one.gate.dead() && !one.send(r[7]));
    b.greet(0xbb);
    b.go({there}, 0, 1);
    CHECK(b.gate.dead() && !Bench(b).send(r[9]) && !Bench(b).send(start));
    b.go(r, 7, 9);
    b.go(r, 9, last + 1); // the one erase and the whole transfer
    CHECK(b.gate.chunks() == chunks && !b.hold->consume());
    for (const Original& saved : {other, Original{}}) { // whose chip it is, from a file: another's, or nobody's
        Bench wrong = fresh(saved);
        wrong.go({start, there}, 0, 2);
        CHECK(!wrong.send(r[7]) && wrong.gate.why() == Stop::unit);
    }
    Bench check(Purpose::verify); // a check never writes, whatever it saw
    check.gate.recognise(own);
    check.greet(0xbb);
    check.go({there, start, there}, 0, 3);
    CHECK(check.gate.dead() && !check.send(r[7]));
}
}
// The zeros after an opening: these three, first and once.
void opening() {
    const Turn first = ask(boot(was));
    const Wire zeros = {{0, 0, 0}, 3};
    const Bench opened(Purpose::write, false), cleared;
    refuses(opened, first, first);
    for (const Wire& wrong : {Wire{{0, 0, 0}, 2}, Wire{{0, 0, 0, 0}, 4}, Wire{{0, 1, 0}, 3}, Wire{{}, 0}})
        refuses(opened, wrong, first);
    refuses(cleared, zeros, first);
    Bench b;
    CHECK(b.send(first) && b.gate.frames() == 1);
    b.answer(first);
    refuses(b, zeros, first);
}
// The version the gate was told decides: the other one's frames are refused wherever they differ, its image never leads
// to an erase, and without a version in the table nothing starts, opens or programs.
void another_target() {
    const Run r = whole();
    const App mine = to;
    way(other_way());
    const Run theirs = whole();
    const auto their_image = image;
    way(mine);
    Bench b;
    b.go(r, 0, 9);
    refuses(b, theirs[9], r[9]);
    b.go(r, 9, 11);
    refuses(b, theirs[11], r[11]);
    Bench wrong;
    wrong.go(r, 0, 9);
    for (U32 i = 0; i != image.size(); ++i) image[i] = their_image[i % their_image.size()]; // where the gate looks
    CHECK(!wrong.send(r[9]) && !wrong.gate.erased() && wrong.hold->consume());
    way(mine);
    for (App target : {App::none, App(7)})
        for (Purpose p : {Purpose::write, Purpose::verify})
            for (const char* v : {was, now, "0.0.0"}) {
                Bench none(p, true, target);
                Original own = {};
                identity_digest(reinterpret_cast<const Byte*>(app(was).data()), U32(app(was).size()), other_way(), own);
                none.gate.recognise(own);
                none.greet(0xbb);
                none.go({ask(boot(v))}, 0, 1);
                CHECK(!Bench(none).send(op(0x18, "")));
                if (none.send(r[7])) { // (no application: a session may open, and nothing comes of it)
                    none.go({r[8]}, 0, 1);
                    CHECK(!Bench(none).send(theirs[9]) && !none.send(r[9]) && !none.gate.erased());
                }
            }
}
int main() {
    sending = true;
    for (App target : {App::v102, App::v101}) {
        way(target);
        opening();
        every_wrong_frame();
        switched_off();
        holds_and_units();
        leaving();
        rewriting();
        another_target();
    }
    std::puts("Bluetooth gate passed");
}
