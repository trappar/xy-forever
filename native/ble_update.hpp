#ifndef XYF_BLE_UPDATE_HPP
#define XYF_BLE_UPDATE_HPP

#include "hash.hpp"
// OP-XY Bluetooth application only. The Blackfin diagnostic links framing and the mode check alone.
namespace xyf_core { namespace ble {
constexpr U32 image_bytes = 244816, chunk_bytes = 248;
constexpr U32 attempts = 3; // writes without being asked; each time the owner asks gives as many again
constexpr U32 pending = 0xab0d;
// startup: finish an unfinished update, else only ask the chip. update: the owner asked for an update or a repair.
// inventory is read-only. install is the normal, owner-confirmed 1.0.1 -> 1.0.2 transition.
// update is the separate repair path and the protocol fault harness.
enum class Task { startup, probe, update, inventory, install };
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
    identity
};
const char* message(Result r);
// The owner's yes (Task::update) is what goes on from here.
bool repairable(Result r);

// One atomic file. A write reservation includes image_bytes. Owner start checks and receipts have no tail.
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
bool approved(const Byte* image, const hash::Digest& pin);
extern const hash::Digest official_102;
extern const char candidate[]; // untrusted until checked against official_102 on every use

// One exclusive transport per boot. No independent greeting handler.
// The owner's original application reply, kept outside the file tree. Never log this or parse
// delimiters in the owner-supplied name. A real storage provider for it is still required.
struct Original {
    Byte size, bytes[249];
};
struct Platform {
    virtual Original* original_identity() { return nullptr; }
    // When the public file and the independent record disagree, only a fresh owner request
    // may use the latter to recover the original identity. Never an automatic write grant.
    virtual const Record* trusted_record() { return nullptr; }
    // size: what follows the record in the file, whatever its length. It goes to image only when image isn't null and
    // it is exactly image_bytes. Only genuine absence is missing; a file shorter than a record is failed.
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

// The trusted caller selects the pin and board revision, never the input file or journal.
// scratch holds image_bytes for the whole call. update requires the exact candidate there.
// Invoke at cold entry, before any boot choice, and again when the owner asks: the caller clears the marker first, which
// this boot's own run may have left. Inventory does not grant permission. Only idle, probed, current
// and verified leave boot unblocked.
Result run(Platform& io, Task task, Byte* scratch, U32 candidate_size, const hash::Digest& pin, U32 revision);
}}
#endif
