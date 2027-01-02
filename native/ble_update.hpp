#ifndef XYF_BLE_UPDATE_HPP
#define XYF_BLE_UPDATE_HPP

#include "hash.hpp"
// OP-XY Bluetooth application only.
namespace xyf_core { namespace ble {
constexpr U32 image_room = 244816, chunk_bytes = 248; // room: for the larger application (Release::bytes)
constexpr U32 attempts = 3; // owner's target launch checks, or writes in the isolated protocol harness
constexpr U32 pending = 0xab0d;
// startup: finish an unfinished update, else only ask the chip. update: the owner asked for an update or a repair.
// inventory is read-only. install is the normal, owner-confirmed transition from the other version.
// update is the separate repair path and the protocol fault harness. verify is a
// distinct physical hold to check a target. It can never request a transfer. rewrite is the
// sender's alone: a target that failed to start before, started once more and written if it fails again.
enum class Task { startup, probe, update, inventory, install, verify, rewrite };
enum class Result {
    idle,
    probed,
    verified,
    media,
    corrupt,
    exhausted,
    battery,
    peer,
    transfer,
    unconfirmed,
    conflict,
    power_cycle,
    broken, // no unfinished update, and the loader says that it holds no application
    original,
    current,
    identity,
    confirmation, // a new physical hold is required before another erase attempt
    degraded, // an earlier repair lacked an independent identity, never verified
    launch_confirmation // a first application launch can migrate identity data
};
const char* message(Result r);
// The owner's yes (Task::update) is what goes on from here.
bool repairable(Result r);

// One atomic file. A write reservation includes the image. Owner start checks and receipts have no tail.
// It says what was being done, never what the chip holds.
struct Record {
    Byte bytes[64];
};
enum class Load { missing, failed, present };
struct Wire {
    Byte data[256];
    U32 size;
};
struct Frame {
    Byte route, sequence, type, size, data[249];
};
bool encode(const Frame& frame, Wire& wire);
bool decode(const Wire& wire, Frame& frame);
U32 crc16(const Byte* data, U32 size);
// The two applications XY Forever can write. This table is the only place that says what they are (ble_image.cpp).
enum class App : Byte { none, v101, v102 };
struct Release {
    App app;
    Byte patch;             // the 1 or 2 of 1.0.1 and 1.0.2
    const char *name, *os;  // "1.0.1", "OP-XY 1.2.1"
    const char* file;       // where it is staged, untrusted until checked against pin on every use
    U32 bytes;
    hash::Digest pin;       // SHA-256
};
const Release& release(App app); // none, or a value outside the table: a row without a name, a file or bytes
static inline App other(App app) { return app == App::none || app > App::v102 ? App::none : App(3 - U32(app)); }
bool image_size(U32 bytes);                                // one of the two
bool approved(const Byte* image, const Release& want); // its first want.bytes, by the pin. Never for a row without

// One exclusive transport per boot. No independent greeting handler.
// Only the digest of the original application's identity suffix belongs in recovery evidence.
// The complete answer stays in a separate private backup. Neither is permission to erase.
struct Original {
    Byte size, bytes[249];
};
struct Platform {
    virtual Original* original_identity() { return nullptr; }
    virtual bool backup_original(const Byte*, U32) { return false; }
    virtual bool matches_original(const Byte*, U32) { return false; }
    // A public completion record alone cannot clear a previously detected mismatch.
    virtual bool corroborates_receipt() { return false; }
    // Explicit test-only opt-in. A missing owner provider must never select automatic writes.
    virtual bool protocol_harness() { return false; }
    // size: what follows the record in the file, whatever its length. It goes to image only when image isn't null and
    // it is one application's size. Only genuine absence is missing; a file shorter than a record is failed.
    virtual Load load(Record& record, Byte* image, U32& size) = 0;
    // Takes seconds. It goes on reading the port meanwhile and drops what comes: the loader greets every 100 ms, and
    // what nobody reads queues inside the chip.
    virtual bool replace(const Record& record, const Byte* image, U32 size) = 0;
    virtual bool powered() = 0;
    virtual U32 marker() = 0;
    virtual void mark(U32 value) = 0;
    // Stays on the screen until the next line or the end of run().
    virtual void show(const char* line) = 0;
    virtual void progress(U32 acknowledged_bytes) = 0;
    virtual bool send(const Wire& wire) = 0;
    // The next bytes up to a zero, whole or not (more than wire holds: size 0). False only once timeout_ms is over.
    // They may be old: clearing the host's buffers doesn't clear the chip's queue, so the caller tells a reply from
    // the rest.
    virtual bool receive(Wire& wire, U32 timeout_ms) = 0;
    virtual U32 now_ms() = 0;
};

// The trusted caller selects the version and board revision, never the input file or journal.
// scratch has image_room for the whole call. update requires the exact candidate there.
// Invoke at cold entry, before any boot choice, and again when the owner asks: the caller clears the marker first, which
// this boot's own run may have left. Inventory does not grant permission. Only idle, probed, current
// and verified leave boot unblocked.
Result run(Platform& io, Task task, Byte* scratch, U32 candidate_size, const Release& want, U32 revision);
}}
#endif
