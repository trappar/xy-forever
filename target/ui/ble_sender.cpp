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

#if (!defined(XYF_BLE_SENDER) && !defined(XYF_SIM)) || defined(XYF_BLE_PROBE)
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
    bool answer; // the saved answer is there and names the same chip as saved
    App target;
    U32 drawn, percent;
    char line[40];
    // The frame sent last, for its line in the menu log: its answer's time, and the damaged frames that came since.
    const char* what;
    U32 sent_at, took, damaged, data, data_answered, data_slowest;
    U32 slowest, all_damaged, repeated, last; // of the whole run. last: the frame received last, by its first words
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
            ++all_damaged;
            return;
        }
        const U32 is = U32(f.sequence) << 24 | U32(f.type) << 16 | U32(f.size) << 8 | f.data[0];
        if (is == last) ++repeated;
        last = is;
        if (heard || !(asked ? waited && !gate.waits() : f.route == 0x31 && f.type == 5)) return;
        heard = true;
        took = now() - sent_at;
        if (asked && took > slowest) slowest = took;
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
    void show(const char*) {} // the page has its own words
    // Before a sum over the whole image (55 ms), with no answer awaited: the page's next picture.
    void quiet() { screen::bluetooth_frame(0, 0); }
    // Four times a second at most, between an answer and the next frame: nothing is on the line then.
    void progress(U32 sent) {
        const U32 all = release(target).bytes;
        while (percent != 100 && sent * 100 >= (percent + 1) * all) ++percent; // without a division
        wire.done = sent; // the bar goes there (bluetooth_frame)
        wire.all = all;
        if (sent != all && now_ms() - drawn < 250) return;
        drawn = now_ms();
        const char* text = sent == all ? "Checking Bluetooth..." : "Updating Bluetooth: ";
        U32 n = 0;
        for (; text[n]; ++n) line[n] = text[n];
        if (sent != all) {
            n += xyf::decimal_text(line + n, percent);
            line[n++] = '%';
        }
        line[n] = 0;
        screen::bluetooth_pass(line);
    }
    Original* original_identity() { return &saved; }
    bool protocol_harness() { return false; }
    bool corroborates_receipt() { return receipt; }
    // A damaged record says nothing, its digest of the chip neither. load() compared that one with the saved answer's.
    bool witnessed() { return answer; }
    bool backup_original(const Byte* data, U32 size) {
        if (files::keep_original(data, size)) return true;
        save_failed = true;
        return false;
    }
    bool matches_original(const Byte* data, U32 size) {
        Original now = {};
        return identity_digest(data, size, target, now) && equal(now, saved);
    }
    // The progress file names the chip by its digest: another chip's is no progress of this one.
    Load load(Record& record, Byte* image, U32& size) {
        Original whose = {};
        receipt = false;
        const Load got = files::load(record, image, size, &whose);
        if (got != Load::present) return got;
        if (!equal(whose, saved)) return Load::failed; // (both none: an install that began with nothing saved)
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
Port port XYF_BOOT_ZERO = {};
const char* kept XYF_DATA = nullptr; // why no OS starts
App began XYF_DATA = App::none;      // the version of that unfinished install, none when no file tells
xyf::ble_sender::Chip known XYF_DATA = {};
App wanted XYF_DATA = App::none; // look's, for the hold after it
enum class Next : Byte { none, install, update, verify, rewrite };
Next next XYF_DATA = Next::none;

// What the last run heard of the version, for the pages (chip()) and the log.
void note() {
    const Version holds = port.gate.holds();
    known.asked = true;
    known.answered = port.gate.answered();
    known.now = app_of(holds);
    menu::menu_log_event("Bluetooth holds",
                         known.now != App::none ? release(known.now).name :
                         absent(holds)          ? "no application" :
                         known.answered         ? "another version" :
                                                  "no answer",
                         port.gate.application() ? "running" : "in its loader");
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
    const App app = link.info(peer) && peer.loader ? app_of(peer.version) : App::none;
    const bool whole = app != App::none && (app == port.target || !port.gate.erased());
    if (!whole || !link.command(0x18)) link.command(0xee);
    port.stuck = !link.greet(0xbb); // it is still in there: no OS could reach it
    link.info(peer);
}
// Every use of the serial port: opened, one run, closed, and the marker cleared.
Result session(Purpose purpose, Task task, App target, Byte* image, const Byte* own, owner::OneAttempt* hold) {
    XYF_SIM_ONLY(sending = xyf_sim::ble_sending());
    port.purpose = purpose;
    port.target = target;
    port.gate.arm(purpose, target, own, hold);
    port.receipt = port.save_failed = port.low = port.stuck = false;
    port.what = nullptr;
    port.damaged = port.data = port.data_answered = port.data_slowest = 0;
    port.slowest = port.all_damaged = port.repeated = 0;
    port.last = ~0u;
    port.drawn = port.percent = 0;
    static_assert(xyf::ble_sender::work_bytes == owner::header_bytes + 2 * image_room + xyf::ble_uart::batch_bytes,
                  "room for it");
    port.wire.batch = image + 2 * image_room;
    port.wire.at = port.wire.count = port.wire.done = port.wire.all = 0;
    port.mark(0);
    known.closed = false;
    if (!xyf::ble_uart::begin(port)) return Result::power_cycle;
    Result result = run_flow(port, task, image, release(target).bytes, release(target), 0);
    if (purpose != Purpose::query && result != Result::verified) settle();
    port.log_frame();
    port.mark(0);
    note();
    known.closed = port.end();
    if (!known.closed) result = Result::power_cycle;
    return result;
}
bool from_loader(App app) {
    return app != App::none && port.gate.answered() && !port.gate.application() && app_of(port.gate.holds()) == app;
}

using xyf::ble_sender::power_cycle;
using xyf::ble_sender::Said;
// One of two texts, by the version it names.
const char* by(App app, const char* v101, const char* v102) { return app == App::v101 ? v101 : v102; }
const char unfinished[] = "Install Bluetooth again before you boot.";
const char more_power[] = "Connect USB power, or charge the battery to more than 50%.";
const char again[] = "Open this page again.";
const Said not_finished = {"The Bluetooth installation did not finish", "Install it again before you boot."};
const Said no_answer = {"Bluetooth does not answer", power_cycle};

// What the saved files say. None of it is permission to write.
struct Story {
    Load job;
    bool complete, rewritable;
    App target;     // the progress file's, none when it can't be read
    bool history;   // the earlier application's answer is there
    App before;     // and its version
    Original whose; // the chip's digest, by that answer, else by the progress file
};
// The version a record is of: its size and its four version words.
App named(const Record& record) {
    const Release& r = release(App(record.bytes[21]));
    Byte want[12];
    be32(want, r.bytes);
    version_words(want + 4, r);
    return same(want, record.bytes + 12, sizeof(want)) ? r.app : App::none;
}
void read(Story& s) {
    Record record = {};
    Original line;
    U32 size = 0;
    s.whose = {};
    s.job = files::load(record, nullptr, size, &s.whose);
    s.target = s.job == Load::present ? named(record) : App::none;
    if (s.job == Load::present && s.target == App::none) s.job = Load::failed;
    s.complete = s.job == Load::present && record.bytes[5] == complete && !size;
    // Its start failed again after the one that ended the transfer: the next hold may write it. The file only asks. What
    // the gate sees in that hold decides.
    s.rewritable = s.job == Load::present && record.bytes[5] == failed && record.bytes[25] >= 2;
    s.before = App::none;
    const Load answer = files::original(line);
    known.saved = answer != Load::missing;
    if (answer == Load::present)
        for (U32 i = 1; i != 3; ++i)
            if (identity_digest(line.bytes, line.size, App(i), s.whose)) s.before = App(i);
    s.history = s.before != App::none;
}
// What the chip has after a run that stopped, or what to do.
const char* rest() {
    if (port.stuck || !port.gate.answered()) return power_cycle;
    const App app = app_of(port.gate.holds());
    if (kept || app == App::none) return not_finished.next;
    return by(app, "Bluetooth is still 1.0.1.", "Bluetooth is still 1.0.2.");
}
Said damaged(App app) {
    return {"The Bluetooth file is damaged",
            by(app, "Add OP-XY 1.2.1 again on the website.", "Add OP-XY 1.2.6 again on the website.")};
}
Said stopped(Result result) {
    const Stop stop = port.gate.why();
    if (stop == Stop::off) return {"The test stopped before the erase", rest()};
    if (stop == Stop::power || port.low) return xyf::ble_sender::power_changed();
    if (port.save_failed || result == Result::media) return {"XY Forever can't save the progress", rest()};
    if (stop != Stop::none) return {"XY Forever stopped the installation", rest()};
    if (!boot::link_up()) return {"Internal link lost", "Turn the OP-XY off and on."};
    if (result == Result::launch_confirmation && port.gate.unstarted())
        return {by(port.target, "Bluetooth 1.0.1 does not start", "Bluetooth 1.0.2 does not start"),
                from_loader(port.target) ? "Install it again." : power_cycle};
    if (result == Result::corrupt) return damaged(port.target);
    if (result == Result::identity && port.saved.size) return {"The installation began on a different chip", nullptr};
    if (port.gate.answered()) return {"Bluetooth gave a wrong answer", power_cycle};
    return no_answer;
}
}}
}}

namespace xyf { namespace ble_sender {
using namespace xyf_core;
using namespace xyf_core::ble;
using namespace xyf_core::ble::sender;

const char power_cycle[] = "Turn the OP-XY off and on, then open this page.";
bool sends() {
    XYF_SIM_ONLY(sending = xyf_sim::ble_sending());
    return sending;
}
#if defined(XYF_BLE_HOST_STARTS)
__attribute__((noinline)) bool host_starts() { return !sends(); }
#endif
Said power_changed() { return {"The power changed", more_power}; }
Said damaged_file(App app) { return damaged(app); }
bool saved_image(Byte* image, App target) {
    Record record;
    Original whose = {};
    U32 size = 0;
    return files::load(record, image, size, &whose) == Load::present && size == release(target).bytes &&
           approved(image, release(target));
}
const char* blocked() { return kept; }
const Chip& chip() {
    known.unfinished = kept != nullptr;
    known.target = kept ? began : App::none;
    return known;
}
void staged(App app) { known.have[U32(app)] = true; }
void startup() {
    Story s;
    read(s);
    kept = s.job == Load::missing || s.complete ? nullptr : unfinished;
    began = s.target != App::none ? s.target : other(s.before);
}
namespace {
// Asks the chip for its version, then decides what the saved files mean with that answer. ask() and look() both go by
// this alone, and it is the only place where a question changes whether an install is unfinished.
enum class Found { silent, clean, unsaved, unknown, open };
Found examine(const Story& s, App target, Byte* work) {
    port.saved = s.whose;
    port.answer = s.history;
    // Asked once more if nothing came: on an OP-XY the first question after a long quiet can stay without an answer
    // (docs/architecture/bluetooth-line.md). Not where the port itself failed.
    for (U32 n = 2; n; --n)
        if (session(Purpose::query, Task::inventory, App::none, work + owner::header_bytes, nullptr, nullptr) ==
                Result::power_cycle ||
            port.gate.answered())
            break;
    const Version holds = port.gate.holds();
    const App app = app_of(holds);
    if (!port.gate.answered()) return Found::silent;
    // The saved answer goes after a verified run. There without a progress file, nobody saw the new version run.
    const bool history = s.job == Load::missing && s.history && (absent(holds) || from_loader(other(s.before)));
    const bool open = s.job == Load::failed || (s.job == Load::present && (!s.complete || absent(holds))) || history;
    const App which = !open ? App::none : s.target != App::none ? s.target : other(s.before);
    // The loader erases a version's record before anything else. With the earlier one still there nothing was erased.
    const bool unchanged = from_loader(other(which != App::none ? which : target));
    if (app != App::none && (!open || unchanged)) {
        if ((s.job != Load::missing || s.history) && !files::forget(true) && app != target) {
            startup();
            return Found::unsaved;
        }
        kept = nullptr;
        port.saved = {};
        return Found::clean;
    }
    if (holds == Version::unknown) return Found::unknown;
    kept = unfinished;
    began = which;
    return Found::open;
}
}
void ask(Byte* work, bool always) {
    next = Next::none;
    files::staged(known.have);
    Story s;
    read(s);
    if (always || known.have[1] || known.have[2] || kept || s.history) examine(s, App::none, work);
}

Said look(Byte* work, App target, bool& verify) {
    verify = false;
    next = Next::none;
    wanted = App::none;
    if (!release(target).bytes) return {again, nullptr};
    files::staged(known.have); // (this can be the first question of the start)
    Story s;
    read(s);
    const Found found = examine(s, target, work);
    const App app = app_of(port.gate.holds());
    if (found == Found::silent || !known.closed) return no_answer;
    if (found == Found::unsaved) return {"XY Forever can't save the progress", rest()};
    if (found == Found::unknown) return {"Unknown Bluetooth version", nullptr};
    if (found == Found::clean) {
        if (app == target) return {by(app, "Bluetooth 1.0.1 is installed", "Bluetooth 1.0.2 is installed"), nullptr};
        wanted = target;
        next = Next::install;
        return {nullptr, nullptr};
    }
    // An unfinished install is finished as what it was. The other version can come after it.
    if (began != App::none && began != target)
        return {not_finished.line, by(began, "Install 1.0.1 again first.", "Install 1.0.2 again first.")};
    wanted = target;
    if (app == target && s.rewritable) {
        next = Next::rewrite;
        return {nullptr, "If it does not start, XY Forever installs it again."};
    }
    verify = app == target;
    next = verify ? Next::verify : Next::update;
    return {nullptr, nullptr};
}

Said install(Byte* work, App target, owner::OneAttempt& hold) {
    Byte* const image = work + owner::header_bytes;
    Byte* const own = image + image_room;
    const Release& want = release(target);
    const Next what = next;
    next = Next::none;
    if (what == Next::none || !want.bytes || target != wanted) return {again, nullptr};
    const bool verify = what == Next::verify;
    for (U32 i = 0; i != want.bytes; ++i) own[i] = image[i];
    if (!approved(own, want)) return damaged(target);
    if (verify && !hold.consume()) return {again, nullptr};
    const U32 start = now();
    const Result result = session(verify ? Purpose::verify : Purpose::write,
                                  verify                ? Task::verify :
                                  what == Next::rewrite ? Task::rewrite :
                                  what == Next::install ? Task::install :
                                                          Task::update,
                                  target, image, own, verify ? nullptr : &hold);
    char elapsed[11], frames[11], chunks[11];
    decimal_text(elapsed, now() - start);
    decimal_text(frames, port.gate.frames());
    decimal_text(chunks, port.gate.chunks());
    xy_forever::usb_menu::menu_log_event("Bluetooth frames sent", frames, "of them image", chunks);
    xy_forever::usb_menu::menu_log_event("Bluetooth erase", port.gate.erased() ? "sent" : "not sent", elapsed, "ms");
    decimal_text(frames, port.all_damaged);
    decimal_text(chunks, port.repeated);
    decimal_text(elapsed, port.slowest);
    xy_forever::usb_menu::menu_log_event("Bluetooth frames received damaged", frames, "repeated", chunks);
    xy_forever::usb_menu::menu_log_event("Bluetooth slowest answer", elapsed, "ms");
    Said end;
    if (result == Result::verified) {
        xy_forever::usb_menu::menu_log_event("Bluetooth chip", port.saved.size ? "the same as before" :
                                                                                 "not compared: nothing was saved");
        // The progress file says complete: if it can't go, it blocks nothing.
        files::forget(true);
        kept = nullptr;
        end = {by(target, "Bluetooth 1.0.1 is installed", "Bluetooth 1.0.2 is installed"), nullptr};
    } else {
        // The loader's own word, after the run: the earlier version means that nothing was erased.
        if (from_loader(other(target))) files::forget(true);
        const char* const was = kept;
        startup();
        // An install that began with nothing saved, and has still saved nothing: no file says that it is unfinished.
        if (!kept && app_of(port.gate.holds()) == App::none) kept = was;
        end = result == Result::power_cycle && port.gate.why() == Stop::none && !port.low ? no_answer : stopped(result);
    }
    xy_forever::usb_menu::menu_log_event("Bluetooth:", end.line, end.next ? end.next : "");
    return end;
}
}}
