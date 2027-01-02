#include "ui/ble_sender.hpp"
#include "ui/ble_uart.hpp"
#include "ui/key_ui.hpp"
#include "ui/battery.hpp"
#include "platform/clock.hpp"
#include "platform/decimal.hpp"
#include "boot/boot.hpp"
#include "link/ble_journal.hpp"
#include "menu/usb_menu.hpp"
#include "../../native/ble_gate.hpp"

#if (!defined(XYF_BLE_SENDER) && !defined(XYF_SIM)) || defined(XYF_BLE_PROBE) || defined(XYF_BLE_REHEARSAL)
#error The port that can program the Bluetooth chip is only for the sender builds and the simulator.
#endif

namespace xyf_core { namespace ble {
namespace { namespace sender {
namespace boot = xy_forever::xyf_boot;
namespace files = xy_forever::ble_journal;
namespace menu = xy_forever::usb_menu;
namespace screen = xy_forever::key_ui;
namespace B = xyf::battery;
XYF_STOCK_WRAPPER
constexpr U32 uart = 0x88a3e014u + 0x80f8u, update_marker = 0x11b0128cu;

// The clock behind one plain call: called straight, it is a register call here, which the build's audit cannot follow.
__attribute__((noinline)) U32 now() { return xyf::clock::ms(); }
bool fresh_power() { return B::update_power(B::state, now(), menu::usb_resets()); }
bool link_alive() { // processor A hears from us in every wait
    boot::tick();
    return boot::link_up();
}
bool equal(const Original& a, const Original& b) {
    if (a.size != b.size) return false;
    for (U32 i = 0; i != a.size; ++i)
        if (a.bytes[i] != b.bytes[i]) return false;
    return true;
}

// The flow's port: UART1, the progress file, the page. It holds no rule of its own about what may be sent.
struct Port final {
    xyf::ble_uart::Port wire;
    Gate gate;
    Original saved;
    Purpose purpose;
    bool receipt, save_failed, low, stuck;
    U32 drawn, percent, next_percent;
    char line[40];
    // The frame sent last, for its line in the menu log: its answer's time, and the damaged frames that came since.
    const char* what;
    U32 sent_at, took, damaged, data, data_answered, data_slowest;
    bool asked, heard, opens;

    bool open() { return wire.open(); }
    bool end() { return wire.end(); }
    __attribute__((noinline)) static U32 put(char* text, U32 n, const char* more) {
        while (*more) text[n++] = *more++;
        return n;
    }
    // The last frame's line, or the image's frames in one. Never what an answer says.
    __attribute__((noinline)) void log_frame() {
        if (!what) return;
        char text[64], count[11];
        U32 n = 0;
        if (data) {
            n = xyf::decimal_text(text, data_answered);
            n = put(text, n, " answered, slowest ");
            n += xyf::decimal_text(text + n, data_slowest);
        } else if (heard) n = xyf::decimal_text(text, took);
        n = put(text, n,
                data || heard ? " ms" :
                asked         ? "no answer" :
                opens         ? "session, quiet as expected" :
                                "no greeting");
        if (damaged) {
            n = put(text, n, ", damaged frames ");
            n += xyf::decimal_text(text + n, damaged);
        }
        text[n] = 0;
        xyf::decimal_text(count, data);
        menu::menu_log_event("Bluetooth sent", what, data ? count : asked || !heard ? "" : "greeting", text);
        what = nullptr;
        data = data_answered = data_slowest = damaged = 0;
    }
    __attribute__((noinline)) void sent(const Wire& out, bool image, bool session) {
        Frame f;
        if (!decode(out, f)) return; // the opening's zeros
        const U32 at = now();
        if (!image || !data) log_frame();
        const Byte op = f.type == 13 ? f.data[0] : f.type;
        what = image      ? "image" :
               op == 9    ? "version" :
               op == 0x10 ? "session?" :
               op == 0xee ? "enter" :
               op == 0x18 ? "exit" :
               op == 2    ? "prepare" :
               op == 3    ? "header" :
                            "finish";
        if (image) ++data;
        asked = gate.waits();
        heard = false;
        opens = session;
        sent_at = at;
    }
    __attribute__((noinline)) void got(const Wire& in, bool waited) {
        Frame f;
        if (in.size == 1) return;
        if (!decode(in, f)) {
            ++damaged;
            return;
        }
        if (heard || !(asked ? waited && !gate.waits() : f.route == 0x31 && f.type == 5)) return;
        heard = true;
        took = now() - sent_at;
        if (!data) return;
        ++data_answered;
        if (took > data_slowest) data_slowest = took;
    }

    // The one call that puts bytes on the line, and the gate right before it.
    __attribute__((noinline)) bool send(const Wire& out) {
        const U32 image = gate.chunks();
        const bool session = gate.opened_session();
        if (!wire.ready() || !gate.admit(out, marker(), fresh_power())) return false;
        stock<0x11a04b42u, void>(uart, out.data, out.size, 0u);
        sent(out, gate.chunks() != image, gate.opened_session() != session);
        return true;
    }
    __attribute__((noinline)) bool receive(Wire& in, U32 timeout_ms) {
        if (!wire.receive(in, timeout_ms)) return false;
        const bool waited = gate.waits();
        gate.hear(in);
        got(in, waited);
        return true;
    }
    U32 now_ms() { return now(); }
    U32 marker() { return wire.marker(); }
    // A word in RAM the stock updater uses the same way. Cleared after every run (session): stock never sees it set.
    void mark(U32 value) { *XYF_PTR(volatile U32*, update_marker) = value; }
    // Both readings asked again, and every waiting message of the power controller taken first.
    bool powered() {
        if (purpose == Purpose::query) return true; // changes nothing
        B::state.asked = 0;
        B::pass(menu::usb_resets(), false);
        const U32 start = now_ms();
        do screen::bluetooth_pass(nullptr);
        while (!B::answered(B::state) && now_ms() - start < 600 && link_alive());
        low = !fresh_power();
        return !low;
    }
    void show(const char* text) { screen::bluetooth_pass(sending ? text : "Testing: keep the OP-XY on"); }
    // Four times a second at most, between an answer and the next frame: nothing is on the line then.
    void progress(U32 sent) {
        while (percent != 100 && sent >= next_percent) { // 2448 bytes: 1 %, without a division
            ++percent;
            next_percent += image_bytes / 100;
        }
        if (sent != image_bytes && now_ms() - drawn < 250) return;
        drawn = now_ms();
        const char* text = sent == image_bytes ? "Checking Bluetooth 1.0.2..." : "Updating Bluetooth: ";
        U32 n = 0;
        for (; text[n]; ++n) line[n] = text[n];
        if (sent != image_bytes) {
            n += xyf::decimal_text(line + n, percent);
            line[n++] = '%';
        }
        line[n] = 0;
        screen::bluetooth_pass(line);
    }
    Original* original_identity() { return &saved; }
    bool protocol_harness() { return false; }
    bool corroborates_receipt() { return receipt; }
    bool backup_original(const Byte* data, U32 size) {
        if (files::keep_original(data, size)) return true;
        save_failed = true;
        return false;
    }
    bool matches_original(const Byte* data, U32 size) {
        Original now = {};
        return identity_digest(data, size, false, now) && equal(now, saved);
    }
    // The progress file names the chip by its digest: another chip's is no progress of this one.
    Load load(Record& record, Byte* image, U32& size) {
        Original whose = {};
        receipt = false;
        const Load got = files::load(record, image, size, &whose);
        if (got != Load::present) return got;
        if (!saved.size || !equal(whose, saved)) return Load::failed;
        receipt = record.bytes[5] == 3;
        return got;
    }
    bool replace(const Record& record, const Byte* image, U32 size) {
        if (files::replace(record, image, size, &saved, files::Publish::closed)) return true;
        save_failed = true;
        return false;
    }
};
}}

#define XYF_BLE_SENDER_PORT
#include "../../native/ble_flow.ipp"
#undef XYF_BLE_SENDER_PORT

namespace { namespace sender {
Port port XYF_DATA = {};
const char* kept XYF_DATA = nullptr; // why no OS starts
xyf::ble_sender::Chip known XYF_DATA = {};
App wanted XYF_DATA = App::none; // look's, for the hold after it
enum class Next : Byte { none, install, update, verify, rewrite };
Next next XYF_DATA = Next::none;

// What the last run heard of the version, for the pages (chip()).
void note() {
    const Version holds = port.gate.holds();
    known.asked = true;
    known.answered = port.gate.answered();
    known.now = holds == Version::original ? App::v101 : holds == Version::target ? App::v102 : App::none;
}
// A stop can leave the chip in a session, where its loader waits for ever. Leave it there for nobody: with a whole
// application by its exit, else by the session command, which restarts the loader whatever the flash holds. Then ask.
void settle() {
    Session link(port);
    link.seq = Byte(port.gate.frames());
    port.gate.leave();
    Identity peer = {};
    if (link.info(peer) && !peer.loader) return;
    if (!link.inside() && !link.inside()) {
        const bool waits = link.greet(0xbb);
        port.stuck = !(link.info(peer) && !peer.loader) && !waits;
        return;
    }
    const bool whole = link.info(peer) && peer.loader &&
                       (peer.version == Version::target || (peer.version == Version::original && !port.gate.erased()));
    if (!whole || !link.command(0x18)) link.command(0xee);
    port.stuck = !link.greet(0xbb); // it is still in there: no OS could reach it
    link.info(peer);
}
// Every use of the serial port: opened, one run, closed, and the marker cleared.
Result session(Purpose purpose, Task task, Byte* image, const Byte* own, owner::OneAttempt* hold) {
    XYF_SIM_ONLY(sending = xyf_sim::ble_sending());
    port.purpose = purpose;
    port.gate.arm(purpose, own, hold);
    port.receipt = port.save_failed = port.low = port.stuck = false;
    port.what = nullptr;
    port.damaged = port.data = port.data_answered = port.data_slowest = 0;
    port.drawn = port.percent = 0;
    port.next_percent = image_bytes / 100;
    static_assert(xyf::ble_sender::work_bytes == owner::header_bytes + 2 * image_bytes + xyf::ble_uart::batch_bytes,
                  "room for it");
    port.wire.batch = image + 2 * image_bytes;
    port.wire.at = port.wire.count = 0;
    if (port.saved.size) port.gate.recognise(port.saved); // (a chip without an application can't say which one it is)
    port.mark(0);
    if (!xyf::ble_uart::begin(port)) return Result::power_cycle;
    Result result = run_flow(port, task, image, image_bytes, release(App::v102).pin, 0);
    if (purpose != Purpose::query && result != Result::verified) settle();
    port.log_frame();
    port.mark(0);
    note();
    if (!port.end()) result = Result::power_cycle;
    return result;
}
bool from_loader(Version v) { return port.gate.answered() && !port.gate.application() && port.gate.holds() == v; }

xyf::ble_sender::Said said(const char* line, const char* then = nullptr) { return {line, then}; }
const char power_cycle[] = "Turn the OP-XY off and on, then open this page.";
const char unfinished[] = "Bluetooth unfinished: open Settings, About";
const char* reason(Result result) {
    const Stop stop = port.gate.why();
    if (stop == Stop::off) return "Stopped before the erase, as planned";
    if (stop == Stop::unit) return "This build is for the emulator only";
    if (stop == Stop::power || port.low) return "Power changed: check it, then try again";
    if (port.save_failed || result == Result::media) return "Can't save the progress";
    if (stop != Stop::none) return "Stopped by the last check";
    if (!boot::link_up()) return "Internal link lost";
    if (result == Result::launch_confirmation && port.gate.unstarted()) return "Bluetooth 1.0.2 doesn't start";
    if (result == Result::corrupt) return "Can't verify the Bluetooth file";
    if (result == Result::identity) return "This is not the chip the update began on";
    return port.gate.answered() ? "Bluetooth didn't answer as expected" : "Bluetooth stopped answering";
}
}}
}}

namespace xyf { namespace ble_sender {
using namespace xyf_core;
using namespace xyf_core::ble;
using namespace xyf_core::ble::sender;

bool sends() {
    XYF_SIM_ONLY(sending = xyf_sim::ble_sending());
    return sending;
}
#if defined(XYF_BLE_HOST_STARTS)
__attribute__((noinline)) bool host_starts() { return !sends(); }
#endif
bool saved_image(Byte* image) {
    Record record;
    Original whose = {};
    U32 size = 0;
    return files::load(record, image, size, &whose) == Load::present && size == image_bytes &&
           approved(image, release(App::v102).pin);
}
const char* blocked() { return kept; }
const Chip& chip() {
    known.unfinished = kept != nullptr;
    known.target = kept ? App::v102 : App::none;
    return known;
}
void startup() {
    Record record;
    Original whose = {};
    U32 size = 0;
    const Load got = files::load(record, nullptr, size, &whose);
    const bool finished = got == Load::present && record.bytes[5] == 3 && !size;
    kept = got == Load::missing || finished ? nullptr : unfinished;
}

namespace {
// Its start failed again after the one that ended the transfer: the next hold may write it. The file only asks. What the
// gate sees in that hold decides.
bool rewritable(Load job, const Record& record) {
    return job == Load::present && record.bytes[5] == failed && record.bytes[25] >= 2;
}
}

void ask(Byte* work) {
    next = Next::none;
    files::staged(known.have);
    if (!known.have[1] && !known.have[2] && !kept) return;
    session(Purpose::query, Task::inventory, work + owner::header_bytes, nullptr, nullptr);
}

Said look(Byte* work, App target, bool& verify) {
    wanted = App::none;
    if (target != App::v102) return said("Not in this build yet");
    wanted = target;
    Record record;
    Original whose = {}, line;
    U32 size = 0;
    verify = false;
    next = Next::none;
    const Load job = files::load(record, nullptr, size, &whose);
    const bool history =
        files::original(line) == Load::present && identity_digest(line.bytes, line.size, true, port.saved);
    if (!history) port.saved = job == Load::present ? whose : Original{};
    session(Purpose::query, Task::inventory, work + owner::header_bytes, nullptr, nullptr);
    const Version holds = port.gate.holds();
    xy_forever::usb_menu::menu_log_event("Bluetooth holds",
                                         holds == Version::original ? "1.0.1" :
                                         holds == Version::target   ? "1.0.2" :
                                         absent(holds)              ? "no application" :
                                         port.gate.answered()       ? "another version" :
                                                                      "no answer",
                                         port.gate.application() ? "running" : "in its loader");
    if (!port.gate.answered()) return said("Bluetooth doesn't answer", power_cycle);
    if (from_loader(Version::original) || (holds == Version::original && job == Load::missing)) {
        // Its loader erases this version's record before anything else: nothing was erased.
        if ((job != Load::missing || history) && !files::forget(true)) {
            startup();
            return said("Can't save the progress");
        }
        kept = nullptr;
        port.saved = {};
        next = Next::install;
        return said(nullptr);
    }
    // The saved answer goes after a verified run. There without a progress file, nobody saw this 1.0.2 run.
    const bool unproven = job == Load::missing && history && !port.gate.application();
    if (holds == Version::target && !unproven &&
        (job == Load::missing || (job == Load::present && record.bytes[5] == 3))) {
        kept = nullptr;
        if (job == Load::present) files::forget(true);
        return said("Bluetooth 1.0.2 is installed");
    }
    if (holds == Version::unknown) return said("Unknown Bluetooth version");
    if (!port.saved.size) return said("Can't repair: no record of this chip");
    if ((absent(holds) || unproven) && !kept) kept = unfinished;
    if (holds == Version::target && rewritable(job, record)) {
        next = Next::rewrite;
        return said(nullptr, "If 1.0.2 still doesn't start, it is written again.");
    }
    verify = holds == Version::target;
    next = verify ? Next::verify : Next::update;
    return said(nullptr);
}

Said install(Byte* work, App target, owner::OneAttempt& hold) {
    if (target == App::none || target != wanted) return said("Check again first");
    Byte* const image = work + owner::header_bytes;
    Byte* const own = image + image_bytes;
    const Next what = next;
    next = Next::none;
    if (what == Next::none) return said("Check again first");
    const bool verify = what == Next::verify;
    for (U32 i = 0; i != image_bytes; ++i) own[i] = image[i];
    if (!approved(own, release(App::v102).pin)) return said("Can't verify the Bluetooth file");
    if (verify && !hold.consume()) return said("Check again first");
    const U32 start = now();
    const Result result = session(verify ? Purpose::verify : Purpose::write,
                                  verify                ? Task::verify :
                                  what == Next::rewrite ? Task::rewrite :
                                  what == Next::install ? Task::install :
                                                          Task::update,
                                  image, own, verify ? nullptr : &hold);
    char elapsed[11], frames[11], chunks[11];
    decimal_text(elapsed, now() - start);
    decimal_text(frames, port.gate.frames());
    decimal_text(chunks, port.gate.chunks());
    xy_forever::usb_menu::menu_log_event("Bluetooth frames sent", frames, "of them image", chunks);
    xy_forever::usb_menu::menu_log_event("Bluetooth erase", port.gate.erased() ? "sent" : "not sent", elapsed, "ms");
    Said end = said(reason(result), "Press button 2 to check again.");
    if (result == Result::verified) {
        // The progress file says complete: if it can't go, it blocks nothing.
        files::forget(true);
        kept = nullptr;
        end = said("Bluetooth 1.0.2 is running");
    } else {
        // The loader's own word, after the run: 1.0.1 means that nothing was erased.
        if (from_loader(Version::original)) files::forget(true);
        startup();
        if (port.stuck || !port.gate.answered()) end.next = power_cycle;
        else if (port.gate.holds() == Version::original && !kept) end.next = "Bluetooth is still 1.0.1.";
        else if (result == Result::power_cycle) end.next = power_cycle;
        else if (result == Result::launch_confirmation && from_loader(Version::target)) {
            Record record;
            Original whose = {};
            U32 size = 0;
            const Load job = files::load(record, nullptr, size, &whose);
            if (rewritable(job, record)) end.next = "Press button 2: the next hold can write it again.";
        }
    }
    xy_forever::usb_menu::menu_log_event("Bluetooth:", end.line, end.next ? end.next : "");
    return end;
}
}}
