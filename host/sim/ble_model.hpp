#ifndef XYF_BLE_MODEL_HPP
#define XYF_BLE_MODEL_HPP
#include "../../native/ble_update.hpp"
#include <string>
#include <vector>

namespace xyf_sim { namespace bluetooth {
using namespace xyf_core;
using namespace xyf_core::ble;
using Bytes = std::vector<Byte>;
extern const hash::Digest fixtures[2]; // the SHA-256 of sample(), 1.0.1's then 1.0.2's
static inline Release synthetic(App app = App::v102) { // the table's row, for sample()
    Release r = release(app);
    r.pin = fixtures[app == App::v102];
    return r;
}
Bytes sample(App app = App::v102); // synthetic, of its size
extern App factory; // what a new Media holds: 1.0.1 unless a test goes the other way

// These survive cutting both processors. The Nordic keeps only a validity record and
// programmed bytes, not the RAM page buffer, its current session, or the host offset.
struct Media {
    Bytes journal;
    Bytes flash; // the record, then the application's 60 pages
    Media(); // the version in factory, whole
};
// The Nordic's RAM. Only its own power-on clears it: a Blackfin restart leaves an open session open. All zero: the
// loader at power-on.
struct Chip {
    bool application, session, off, prepared, header; // none of the first three: the loader, outside a session
    bool spare; // the last prepare was for the other loader's slot
    bool again; // a session command came while it was leaving: it starts in a session
    Byte leaving; // ms until it restarts, after a session command inside a session. It still takes commands
    Byte sequence;
    Byte runs; // the application: 0 hangs (the loader's watchdog ends it), else the last number of the version it says
    U32 millis; // since it last started, or changed to the application
    U32 received, crc, expected_crc, product;
    Byte page[4096];
    // What it sends waits here until the host reads. Full, it starts over: what is left begins inside a frame.
    Byte ring[1024];
    U32 head, tail;
};
enum class Fault {
    none,
    silence,
    bad_crc,
    stale_route,
    foreign,
    wrong_loader,
    restart, // the chip restarts at chunk 494
    lost_prepare,
    lost_chunk,
    lost_finish,
    refuse,
    busy,
    forever_busy,
    stuck,
    wrong_runtime,
    no_runtime,
    bad_readback,
    marker_failed,
    low_at_prepare,
    session_greeting, // one more loader greeting, sent just before the session opened
    weak_bit, // one flash bit never programs, and the finish doesn't notice
    lost_session, // the session command never arrives
    double_session, // or arrives twice
    wrong_target, // prepare arrives with type 0xb1, and a checksum that fits
    changed_identity, // the application after the update reports different identity bytes
    late_chunk, // the answer to chunk 494 takes longer than anyone waits (ble_board.cpp)
    lost_identity, // the new application's second answer, which names the chip
    lost_leave, // the exit or session command that leaves a session never arrives
    lost_question, // no answer until the port was opened once more (ble_board.cpp)
    stuck_send, // what is sent never leaves the port once the chip has said its version: it can't close (ble_board.cpp)
    stuck_later // the same, from the second opening on
};

class Model : public Platform {
public:
    // kept: the chip a Blackfin restart left running, with what it still has to send. None: the chip powers on too.
    explicit Model(Media& storage, Chip* kept = nullptr) : media(storage), chip(kept ? *kept : own) {}
    Model(const Model&) = delete;
    Media& media;
    Chip own = {};
    Chip& chip;
    Fault fault = Fault::none;
    App target = other(factory); // the version being installed
    U32 millis = 0, flag = 0, prepares = 0, chunks = 0, finishes = 0, exits = 0, writes = 0, commands = 0;
    U32 named = 0; // the new application's answers
    U32 changes = 0; // commands other than a query
    U32 save_ms = 3500; // how long a journal write takes
    bool reads_on = true; // the port is read meanwhile, as Platform::replace asks
    U32 spare = 0; // transfer commands sent after a prepare for the other loader's slot
    // What the owner and the factory stored: the application puts both in its answer as they are.
    std::string name = "OP-XY", serial = "XXXXXXXX", mac = "AA_BB_CC_DD_EE_FF";
    bool settles = false; // the sender leaves a session after a reply that never came: with two queries, nothing else
    Byte mixed_runs = 0; // Chip::runs of an application that is neither version whole
    bool power = true;
    std::string screen;
    // A power cycle: the same Media in a new Model. A Blackfin restart: the same Media and Chip.
    virtual void point(const char*, U32 = 0) {}
    bool powered() override { return power && !(fault == Fault::low_at_prepare && chip.session); }
    U32 marker() override { return flag; }
    void mark(U32 value) override;
    void show(const char* line) override { screen = line; }
    U32 now_ms() override { return millis; }
    Load load(Record& record, Byte* image, U32& size) override;
    bool replace(const Record& record, const Byte* image, U32 size) override;
    void progress(U32 acknowledged_bytes) override;
    bool send(const Wire& wire) override;
    bool receive(Wire& wire, U32 timeout_ms) override;
    // Time passes and nobody reads the port.
    void pass(U32 ms);
    // How many of the next ms, at most this many, pass without anything that pass() does at an ms.
    U32 quiet(U32 most) const;
    // What the loader does on exit, whoever sends it: stock does without asking.
    void leave();
    bool valid() const;
    bool updated() const; // the loader says the target's version
    bool unsafe = false; // the updater did what it never may

protected:
    virtual bool persist_flash() { return true; }
    virtual bool whole(const Byte*) const { return false; } // the new application, every byte
    virtual bool earlier(const Byte* application) const; // the other one

private:
    Byte awaits = 0; // the route of a reply not read yet
    bool asked = false; // the last command was a query, answered
    U32 noise = 0x2545f491;
    U32 random();
    Byte newer() const { return release(target).patch; }
    bool ours(const Byte* words) const; // the target's version, as four u16s
    void emit(Byte route, Byte type, const Byte* data, U32 size);
    void greet();
    bool program_page(U32 number);
    bool request(const Frame& f);
    void info(Byte route);
};
}}
#endif
