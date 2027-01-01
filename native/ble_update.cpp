#include "ble_session.hpp"
#if defined(__bfin__) || defined(__ADSPBLACKFIN__) || defined(XYF_BLE_PROBE) || defined(XYF_BLE_REHEARSAL)
#error No device build may link the Bluetooth writer.
#endif

namespace xyf_core { namespace ble {
const char* message(Result r) {
    switch (r) {
    case Result::idle: return "No Bluetooth update";
    case Result::probed: return "Bluetooth mode check passed";
    case Result::verified: return "Bluetooth 1.0.2 is running";
    case Result::media: return "Bluetooth storage failed. Press button 4 to repair.";
    case Result::corrupt: return "Bluetooth data is damaged. Press button 4 to repair.";
    case Result::exhausted: return "Bluetooth repair failed. Press button 4 to try again.";
    case Result::battery: return "Charge it, then press button 4 to repair Bluetooth.";
    case Result::peer: return "Bluetooth chip did not identify itself";
    case Result::transfer: return "Bluetooth write interrupted";
    case Result::unconfirmed: return "Bluetooth application not confirmed";
    case Result::conflict: return "Bluetooth update not possible";
    case Result::power_cycle: return "Bluetooth: turn the OP-XY off and on";
    case Result::original: return "Bluetooth 1.0.1 installed";
    case Result::current: return "Bluetooth 1.0.2 already installed";
    case Result::identity: return "Bluetooth identity needs review";
    case Result::broken: return "Bluetooth doesn't work. Press button 4 to repair.";
    }
    return "Bluetooth error";
}
bool repairable(Result r) {
    return r == Result::media || r == Result::corrupt || r == Result::exhausted || r == Result::battery ||
           r == Result::broken;
}
namespace {
void be32(Byte* p, U32 v) {
    for (U32 i = 0; i < 4; ++i) p[i] = Byte(v >> (24 - i * 8));
}
void target_version(Byte* p) {
    be32(p, 0x00010000);
    be32(p + 4, 0x00020000); // four big-endian u16s: 1.0.2+0
}
bool same(const Byte* a, const Byte* b, U32 n) {
    for (U32 i = 0; i < n; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

// Once the owner's loader reports the target, reserve each application start independently.
// Neither checking nor failed grants any more automatic erases, even if stock changes the version.
enum Phase : Byte { writing = 1, failed = 2, complete = 3, checking = 4 };
struct Job {
    Phase phase;
    U32 spent, product, starts;
    bool has_image;
    Original* original;
};
// Bytes 0..31 are canonical. Bind the checksum to the externally pinned SHA-256 too.
// Reconstructing the record excludes other versions, future fields and inconsistent flags.
bool record(const Job& job, const hash::Digest& pin, Record& r) {
    if (job.spent < 1 || job.spent > attempts || job.phase < writing || job.phase > checking) return false;
    if (job.starts > attempts || (job.starts && (!job.original || (job.phase != checking && job.phase != failed))) ||
        (!job.starts && job.phase == checking))
        return false;
    Byte* p = r.bytes;
    p[0] = 'X';
    p[1] = 'B';
    p[2] = 'L';
    p[3] = 'E';
    // 3: a deliberate repair when even the independent identity record was lost. Never claim
    // to have verified an identity that was unavailable at the time of the repair.
    p[4] = !job.original ? 1 : job.original->size ? 2 : 3;
    p[5] = job.phase;
    p[6] = Byte(job.spent);
    p[7] = 0xb0;
    be32(p + 8, job.product);
    be32(p + 12, image_bytes);
    target_version(p + 16);
    p[24] = hash::equal(pin, official_102) ? 1 : 0;
    p[25] = Byte(job.starts);
    for (U32 i = 26; i < 32; ++i) p[i] = 0;
    hash::Sha256 sha;
    hash::Digest digest;
    if (!sha.update(p, 32) || !sha.update(pin.bytes, 32)) return false;
    if (job.original && job.original->size &&
        (job.original->size > sizeof(job.original->bytes) || !sha.update(job.original->bytes, job.original->size)))
        return false;
    if (!sha.finish(digest)) return false;
    for (U32 i = 0; i < 32; ++i) p[32 + i] = digest.bytes[i];
    return true;
}
bool save(Platform& io, const Job& job, const hash::Digest& pin, Byte* image) {
    Record r, check, expected;
    U32 got = 0;
    const U32 size = job.phase == complete || job.starts ? 0 : image_bytes;
    return record(job, pin, r) && io.replace(r, image, size) && io.load(check, image, got) == Load::present &&
           got == size && same(r.bytes, check.bytes, sizeof(r.bytes)) && record(job, pin, expected) &&
           same(expected.bytes, check.bytes, sizeof(r.bytes)) && (!size || approved(image, pin));
}

// Only the legacy protocol harness infers an interrupted write from a damaged record with a tail.
// The owner path needs a canonical private record even to re-use the original identity.
enum class Stored { none, unreadable, private_only, alone, damaged, unfinished, done };
Stored recall(Platform& io, const hash::Digest& pin, Byte* image, Job& job) {
    Record r, canonical;
    U32 size = 0;
    const Load load = io.load(r, image, size);
    if (load != Load::present) {
        const Record* grant = job.original ? io.trusted_record() : nullptr;
        if (!grant) return load == Load::missing ? Stored::none : Stored::unreadable;
        r = *grant;
    }
    job.phase = Phase(r.bytes[5]);
    job.spent = r.bytes[6];
    job.starts = r.bytes[25];
    if (!record(job, pin, canonical) || !same(canonical.bytes, r.bytes, sizeof(r.bytes)))
        return size ? Stored::damaged : Stored::alone;
    if (load != Load::present) return Stored::private_only;
    if (job.starts && size) return Stored::damaged;
    job.has_image = size == image_bytes;
    if (job.phase != complete) return Stored::unfinished;
    return size ? Stored::damaged : Stored::done;
}

// A start's end. waiting: the exit that starts the application wasn't sent.
enum class Start { waiting, failed, running };

struct Session : Serial<Platform> {
    explicit Session(Platform& port) : Serial<Platform>{port, 0, false, false} {}
    // A session that a Blackfin restart left open: one more session command restarts the loader, whatever the flash
    // holds. It never turns the chip off, as exit can.
    bool leave() { return inside() && command(0xee) && greet(0xbb); }
    // From either mode to the loader outside a session: only there it greets. Only it knows what the flash holds.
    bool loader(Identity& peer) {
        const bool application = !peer.loader;
        if (application) {
            Frame f;
            f.type = 13;
            f.size = 1;
            f.data[0] = 0xee;
            if (!ack(f, answer_ms)) return false;
        }
        return (greet(0xbb) || leave()) && (!application || (info(peer) && peer.loader));
    }
    bool program(U32 product, const Byte* image) {
        Frame f = {};
        f.type = 13;
        f.data[0] = 2;
        f.size = 14;
        target_version(f.data + 1);
        f.data[9] = 0xb0; // application, never a bootloader slot
        be32(f.data + 10, product);
        if (io.marker() != pending || !io.powered()) return false;
        transfer = true;
        if (!ack(f, 5000, true)) return false;
        // A type that arrived as 0xb1 erases the spare loader's record instead, and the application's stays.
        if (!holds(Version::none)) return false;
        const U32 check = crc16(image, image_bytes);
        f.data[0] = 3;
        f.size = 65;
        be32(f.data + 1, 0xbeefcafe);
        f.data[5] = 3;
        be32(f.data + 6, image_bytes);
        f.data[10] = Byte(check >> 8);
        f.data[11] = Byte(check);
        target_version(f.data + 12);
        be32(f.data + 20, 0x1f000);
        be32(f.data + 24, product);
        if (!ack(f, 1000)) return false;
        for (U32 at = 0; at < image_bytes; at += chunk_bytes) {
            const U32 n = image_bytes - at < chunk_bytes ? image_bytes - at : chunk_bytes;
            for (U32 j = 0; j < n; ++j) f.data[j + 1] = image[at + j];
            f.size = Byte(n + 1);
            if (io.marker() != pending || !ack(f, 1000)) return false;
            io.progress(at + n);
        }
        f.size = 1;
        f.data[0] = 5;
        return io.marker() == pending && ack(f, 5000, true);
    }
    // Only the application knows its identity. Preserve the complete answer, including arbitrary
    // bytes in the name. These two releases have equal-length version strings and identical field
    // order. A different suffix after first start requires review, never a speculative rewrite.
    bool identity(Original& saved, bool capture) {
        Frame f = {}, r;
        f.type = 9;
        Identity peer = {};
        constexpr U32 prefix = sizeof("mode:normal;product:OP-XY;sw_version:1.0.1+0;") - 1;
        if (!exchange(f, r, answer_ms) || !metadata(r, peer) || peer.loader ||
            peer.version != (capture ? Version::original : Version::target) || r.size <= prefix)
            return false;
        if (capture) {
            saved.size = r.size;
            for (U32 i = 0; i < r.size; ++i) saved.bytes[i] = r.data[i];
            return true;
        }
        return r.size == saved.size && same(saved.bytes + prefix, r.data + prefix, r.size - prefix);
    }
    // Within a session exit resets to the loader. Outside it, exit jumps into the app
    // unconditionally. Each follows the loader's own answer that it holds that version.
    Start launch(Version expected, bool in_session) {
        if (in_session && (!inside() || !holds(expected) || !command(0x18))) return Start::waiting;
        transfer = false;
        if (in_session && !greet(0xbb)) return Start::waiting;
        if (!holds(expected) || !command(0x18)) return Start::waiting;
        Identity peer = {};
        const bool runs = greet(0xaa) && info(peer) && !peer.loader && peer.version == expected;
        return runs ? Start::running : Start::failed;
    }
};
// Every completion, and every start of the new application, goes through here.
Result finish(Platform& io, Session& link, Job& job, const hash::Digest& pin, Byte* image, bool in_session) {
    if (job.original) {
        if (job.starts >= attempts) return Result::exhausted;
        ++job.starts;
        job.phase = checking;
        if (!save(io, job, pin, image)) return Result::media;
    }
    const Start start = link.launch(Version::target, in_session);
    if (start == Start::waiting) return Result::unconfirmed;
    if (start == Start::running && job.original && job.original->size && !link.identity(*job.original, false))
        return Result::identity;
    job.phase = start == Start::running ? complete : failed;
    if (job.phase == complete) job.starts = 0;
    if (!save(io, job, pin, image)) return Result::media;
    if (start == Start::failed) return job.original ? Result::exhausted : Result::unconfirmed;
    io.mark(0);
    return io.marker() == 0 ? Result::verified : Result::conflict;
}
}

Result run(Platform& io, Task task, Byte* image, U32 size, const hash::Digest& pin, U32 revision) {
    if (!image || revision > 999 || io.marker() != 0) return Result::conflict;
    Session link(io);
    Identity peer = {};
    if (task == Task::inventory) {
        if (!link.info(peer)) return Result::peer;
        return peer.version == Version::original ? Result::original :
               peer.version == Version::target   ? Result::current :
                                                   Result::conflict;
    }
    const bool installing = task == Task::install;
    if (installing && (!io.original_identity() || !hash::equal(pin, official_102))) return Result::conflict;
    if ((task == Task::update || installing) && (size != image_bytes || !approved(image, pin))) return Result::corrupt;
    const U32 product = 0x84000u | revision;
    Job job = {writing, 0, product, 0, false, io.original_identity()};
    const Stored stored = recall(io, pin, task == Task::startup ? image : nullptr, job);
    const bool unfinished = stored == Stored::unfinished;
    if ((task == Task::probe || installing) && stored != Stored::none && stored != Stored::done)
        return Result::conflict;
    if (unfinished) {
        io.mark(pending);
        if (io.marker() != pending) return Result::conflict;
        io.show("Finishing Bluetooth update: keep the OP-XY on");
    }
    const bool asks = task == Task::startup && !unfinished; // a query changes nothing and needs no power
    if (!asks && !io.powered()) return Result::battery;

    if (task == Task::probe) return link.probe();
    const bool known = link.info(peer);
    if (asks) {
        if (known && peer.loader && absent(peer.version)) return Result::broken;
        if (stored == Stored::unreadable || stored == Stored::private_only) return Result::media;
        return stored == Stored::damaged || stored == Stored::alone ? Result::corrupt : Result::idle;
    }
    if (!known) return link.heard ? Result::peer : Result::power_cycle;
    const bool bound = unfinished || stored == Stored::done || stored == Stored::private_only;
    if (job.original && !bound && job.original->size) return Result::identity;
    if (job.original && task == Task::startup &&
        (job.phase == failed || (job.phase == checking && job.starts >= attempts)))
        return Result::exhausted;
    // A cut between the first rename and its authorization can leave an intact original but
    // no identity. Capture it on the next explicit request as for a fresh install.
    const bool capture = installing || (task == Task::update && job.original && !job.original->size &&
                                        peer.version == Version::original);
    if (capture) {
        if (peer.version == Version::target) return Result::current;
        if (peer.version != Version::original) return Result::conflict;
        // Start only a known version after the loader's own fresh reply. Never launch an
        // original just to recover a partial write. Recovery uses the saved answer instead.
        if (peer.loader && (!link.greet(0xbb) || link.launch(Version::original, false) != Start::running))
            return Result::unconfirmed;
        if (!link.identity(*job.original, true)) return Result::identity;
        peer.loader = false;
    }
    // Only an unfinished update explains a version nobody knows. Without one it may be a newer application.
    const bool explained = job.original ? unfinished && job.phase == writing : unfinished || stored == Stored::damaged;
    if (!explained && peer.version == Version::unknown) return Result::conflict;
    if (!link.loader(peer)) return Result::power_cycle;
    if (!explained && peer.version == Version::unknown) return Result::conflict;
    if (capture && peer.version != Version::original) return Result::conflict;
    if (task == Task::update && job.original && peer.version == Version::target) {
        // A torn publication can leave the private identity intact. Verify the running application
        // against it before considering any erase. A missing authority cannot attest a target.
        if (!bound) return Result::identity;
        if (!unfinished || job.phase != failed) {
            job.starts = 0;
            return finish(io, link, job, pin, image, false);
        }
    }
    if (task == Task::update && job.original && !job.original->size && !absent(peer.version) && !bound)
        return Result::identity;
    if (task == Task::update || installing) job.spent = job.starts = 0;
    else {
        // Prepare erases the version record before any page and only finish writes it: a loader that answers 1.0.2 holds
        // the whole transfer, and only its start is left. Only the protocol harness automatically retries failed.
        if (peer.version == Version::target && job.phase != failed) return finish(io, link, job, pin, image, false);
        if (job.phase == checking) return Result::exhausted;
        if (job.spent == attempts) return Result::exhausted;
        if (!job.has_image || !approved(image, pin)) return Result::corrupt;
    }
    // Reserve the whole try before the first command that changes the chip's flash: a reset from here on costs one.
    job.phase = writing;
    ++job.spent;
    if (!save(io, job, pin, image)) return Result::media;
    io.mark(pending);
    if (io.marker() != pending) return Result::conflict;
    if (!unfinished) io.show("Updating Bluetooth: keep the OP-XY on");
    if (!link.open()) return Result::peer;
    if (!link.program(product, image)) return Result::transfer;
    return finish(io, link, job, pin, image, true);
}
}}
