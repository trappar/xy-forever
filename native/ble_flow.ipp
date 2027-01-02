// Private, statically bound update engine. Included in xyf_core::ble by exactly three translation units.
// The host has a general Platform. The rehearsal can instantiate only the local, final in-memory peer, the sender only
// its own port, whose every frame passes the gate. The physical UART diagnostic never includes this file.
namespace {
#if defined(XYF_BLE_MEMORY_ONLY)
using FlowPort = rehearsal::Peer;
#elif defined(XYF_BLE_SENDER_PORT)
using FlowPort = sender::Port;
#elif defined(__bfin__) || defined(__ADSPBLACKFIN__) || defined(XYF_BLE_PROBE) || defined(XYF_BLE_REHEARSAL)
#error No device transport for the Bluetooth update engine.
#else
using FlowPort = Platform;
#endif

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
    p[24] = hash::equal(pin, release(App::v102).pin) ? 1 : 0;
    p[25] = Byte(job.starts);
    for (U32 i = 26; i < 32; ++i) p[i] = 0;
    hash::Sha256 sha;
    hash::Digest digest;
    if (!sha.update(p, 32) || !sha.update(pin.bytes, 32)) return false;
    if (job.original && job.original->size &&
        (job.original->size != sizeof(hash::Digest) || !sha.update(job.original->bytes, job.original->size)))
        return false;
    if (!sha.finish(digest)) return false;
    for (U32 i = 0; i < 32; ++i) p[32 + i] = digest.bytes[i];
    return true;
}
bool save(FlowPort& io, const Job& job, const hash::Digest& pin, Byte* image) {
    Record r, check, expected;
    U32 got = 0;
    const U32 size = job.phase == complete || job.starts ? 0 : image_bytes;
    return record(job, pin, r) && io.replace(r, image, size) && io.load(check, image, got) == Load::present &&
           got == size && same(r.bytes, check.bytes, sizeof(r.bytes)) && record(job, pin, expected) &&
           same(expected.bytes, check.bytes, sizeof(r.bytes)) && (!size || approved(image, pin));
}

// Only the legacy protocol harness infers an interrupted write from a damaged record with a tail.
// The owner path uses a separately backed-up identity and checks public records against it.
enum class Stored { none, unreadable, private_only, alone, damaged, unfinished, done };
Stored recall(FlowPort& io, const hash::Digest& pin, Byte* image, Job& job) {
    Record r, canonical;
    U32 size = 0;
    const Load load = io.load(r, image, size);
    if (load != Load::present) return load == Load::missing ? Stored::none : Stored::unreadable;
    job.phase = Phase(r.bytes[5]);
    job.spent = r.bytes[6];
    job.starts = r.bytes[25];
    if (!record(job, pin, canonical) || !same(canonical.bytes, r.bytes, sizeof(r.bytes)))
        return size ? Stored::damaged : Stored::alone;
    if (job.starts && size) return Stored::damaged;
    job.has_image = size == image_bytes;
    if (job.phase != complete) return Stored::unfinished;
    return size ? Stored::damaged : Stored::done;
}

owner::Version observed_version(Version version) {
    return version == Version::original ? owner::Version::original :
           version == Version::target   ? owner::Version::target :
           absent(version)              ? owner::Version::absent :
                                          owner::Version::unknown;
}
owner::Evidence evidence(Stored stored, const Job& job) {
    if (stored == Stored::none) return owner::Evidence::none;
    if (stored == Stored::done) return owner::Evidence::complete;
    // With the backup alone, a fresh request can check a target. No transfer is inferred.
    if (stored == Stored::private_only) return owner::Evidence::checking;
    if (stored != Stored::unfinished) return owner::Evidence::damaged;
    return job.phase == writing ? owner::Evidence::writing :
           job.phase == failed  ? owner::Evidence::failed :
                                  owner::Evidence::checking;
}

// A start's end. waiting: the exit that starts the application wasn't sent.
enum class Start { waiting, failed, running };

struct Session : Serial<FlowPort> {
    explicit Session(FlowPort& port) : Serial<FlowPort>{port, 0, false, false} {}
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
    // Save independently before leaving the original app. A public digest can detect a change
    // but cannot replace a backup, authorize a repair or establish a successful launch by itself.
    bool identity(Original& saved, bool capture) {
        Frame f = {}, r;
        f.type = 9;
        Original got = {};
#if defined(XYF_BLE_SENDER_PORT)
        heard = exchange(f, r, answer_ms);
        if (!heard || !identity_digest(r.data, r.size, capture, got)) return false;
#else
        if (!exchange(f, r, answer_ms) || !identity_digest(r.data, r.size, capture, got)) return false;
#endif
        if (saved.size && (saved.size != got.size || !same(saved.bytes, got.bytes, got.size))) return false;
        if (capture) {
            if (!io.backup_original(r.data, r.size)) return false;
            saved = got;
            return true;
        }
        return saved.size && io.matches_original(r.data, r.size);
    }
#if defined(XYF_BLE_SENDER_PORT)
    // After identity() said no: another chip's only if a whole answer came.
    Result stranger() const { return heard ? Result::identity : Result::unconfirmed; }
    // An application that hangs ends by the loader's watchdog, after 10 s.
    void returns() {
        for (U32 n = 5; n && io.gate.unstarted() && !greet(0xbb); --n) {}
    }
#else
    Result stranger() const { return Result::identity; }
#endif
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
Result finish(FlowPort& io, Session& link, Job& job, const hash::Digest& pin, Byte* image, bool in_session) {
    if (job.original) {
        if (job.starts >= attempts) return Result::exhausted;
        ++job.starts;
        job.phase = checking;
        if (!save(io, job, pin, image)) return Result::media;
    }
    const Start start = link.launch(Version::target, in_session);
    if (start == Start::waiting) return Result::unconfirmed;
    if (start == Start::running && job.original && job.original->size && !link.identity(*job.original, false))
        return link.stranger();
    job.phase = start == Start::running ? complete : failed;
    if (job.phase == complete) job.starts = 0;
    if (!save(io, job, pin, image)) return Result::media;
#if defined(XYF_BLE_SENDER_PORT)
    if (start == Start::failed) link.returns();
#endif
    if (start == Start::failed) return job.original ? Result::launch_confirmation : Result::unconfirmed;
    io.mark(0);
    return io.marker() == 0 ? Result::verified : Result::conflict;
}

Result run_flow(FlowPort& io, Task task, Byte* image, U32 size, const hash::Digest& pin, U32 revision) {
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
#if defined(XYF_BLE_SENDER_PORT)
    const bool rewriting = task == Task::rewrite;
    bool dead = false; // 1.0.2 was started in this run and doesn't run
#else
    constexpr bool rewriting = false, dead = false;
#endif
    const bool verifying = task == Task::verify || rewriting;
    const bool fresh = installing || task == Task::update || verifying;
    if (verifying && !io.original_identity()) return Result::conflict;
    if (task != Task::probe && !io.original_identity() && !io.protocol_harness()) return Result::conflict;
    if (installing && (!io.original_identity() || !hash::equal(pin, release(App::v102).pin))) return Result::conflict;
    if (fresh && (size != image_bytes || !approved(image, pin))) return Result::corrupt;
    const U32 product = 0x84000u | revision;
    Job job = {writing, 0, product, 0, false, io.original_identity()};
    Stored stored = recall(io, pin, task == Task::startup ? image : nullptr, job);
    if (job.original) {
        if (job.original->size && job.original->size != sizeof(hash::Digest)) return Result::identity;
        if (!job.original->size && (stored == Stored::unfinished || stored == Stored::done)) return Result::degraded;
        if ((stored == Stored::done && !io.corroborates_receipt()) ||
            (job.original->size && (stored == Stored::none || stored == Stored::unreadable))) {
            // An independent identity backup survives deletion of the public job. A new
            // owner decision may check a target, but no boot may infer a completed update.
            stored = Stored::private_only;
            job.phase = checking;
            job.spent = 1;
            job.starts = 0;
        }
    }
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
        // Even complete loss of owner history cannot make an unidentified peer safe.
        if (job.original && !known) return link.heard ? Result::peer : Result::power_cycle;
        if (job.original && peer.version == Version::unknown) return Result::conflict;
        if (job.original && stored == Stored::done) {
            // A corroborated receipt is history. The live chip can still contradict it.
            // Query a running target again without changing mode or starting the app.
            if (absent(peer.version)) return Result::broken;
            if (peer.version == Version::original) return Result::confirmation;
            if (!peer.loader && !link.identity(*job.original, false)) return Result::identity;
            return Result::idle;
        }
        if (job.original && known && peer.version == Version::target && stored == Stored::private_only)
            return Result::launch_confirmation;
        if (job.original && known && absent(peer.version) && !job.original->size) return Result::identity;
        if (known && peer.loader && absent(peer.version)) return Result::broken;
        if (stored == Stored::unreadable || stored == Stored::private_only) return Result::media;
        return stored == Stored::damaged || stored == Stored::alone ? Result::corrupt : Result::idle;
    }
    if (!known) return link.heard ? Result::peer : Result::power_cycle;
    const bool bound = unfinished || stored == Stored::done || stored == Stored::private_only;
    bool owner_write = false;
    if (job.original) {
        if (!bound && job.original->size) return Result::identity;
        if (verifying && peer.version != Version::target) return Result::conflict;
        if (!fresh && job.phase == writing && (!job.has_image || !approved(image, pin))) return Result::corrupt;
        // A new install must still see the version presented for the hold.
        if (installing && peer.version != Version::original) return Result::conflict;
        const auto action = owner::decide(observed_version(peer.version), evidence(stored, job), fresh,
                                          job.original->size != 0, job.starts);
        if (action == owner::Action::review)
            return peer.version == Version::unknown ? Result::conflict : Result::identity;
        if (action == owner::Action::idle)
            return peer.version == Version::target && bound ? Result::current : Result::identity;
        // A running target could have been started by stock over a mixture. Its identity
        // must agree, but only a subsequent answer from its loader can establish the version.
        if (!peer.loader && peer.version == Version::target && job.original->size &&
            !link.identity(*job.original, false))
            return link.stranger();
        if (peer.version == Version::target && !verifying) return Result::launch_confirmation;
        if (action == owner::Action::confirm) return Result::confirmation;
        owner_write = fresh && !verifying && (action == owner::Action::write || action == owner::Action::capture);
    }
    // A cut between the first rename and its authorization can leave an intact original but
    // no identity. Capture it on the next explicit request as for a fresh install.
    const bool capture = fresh && job.original && peer.version == Version::original;
    if (capture) {
        // Start only a known version after the loader's own fresh reply. Never launch an
        // original just to recover a partial write. Recovery uses the saved answer instead.
#if defined(XYF_BLE_SENDER_PORT)
        // In a session that an earlier restart left open the loader never greets.
        if (peer.loader && !link.greet(0xbb) && !link.leave()) return Result::unconfirmed;
        if (peer.loader && link.launch(Version::original, false) != Start::running) return Result::unconfirmed;
#else
        if (peer.loader && (!link.greet(0xbb) || link.launch(Version::original, false) != Start::running))
            return Result::unconfirmed;
#endif
        if (!link.identity(*job.original, true)) return link.stranger();
        peer.loader = false;
    }
    // Only an unfinished update explains a version nobody knows. Without one it may be a newer application.
    const bool explained = !job.original && (unfinished || stored == Stored::damaged);
    if (!explained && peer.version == Version::unknown) return Result::conflict;
    if (!link.loader(peer)) return Result::power_cycle;
    if (!explained && peer.version == Version::unknown) return Result::conflict;
    if (capture && peer.version != Version::original) return Result::conflict;
    if (job.original) {
        const auto action = owner::decide(observed_version(peer.version), evidence(stored, job), fresh,
                                          job.original->size != 0, job.starts);
        if (action == owner::Action::verify && bound) {
            if (!verifying) return Result::launch_confirmation;
            if (job.starts == attempts) job.starts = 0;
#if defined(XYF_BLE_SENDER_PORT)
            const Result started = finish(io, link, job, pin, image, false);
            // The one way on from a 1.0.2: this hold may write it, and the gate saw the same on the line.
            if (!rewriting || started != Result::launch_confirmation || !link.holds(Version::target) || !io.gate.dead())
                return started;
            dead = true;
#else
            return finish(io, link, job, pin, image, false);
#endif
        }
        // A transition from a running target into a loader exposing a missing application
        // must stop for a new physical decision. A restart or replay never authorizes an erase.
        if (!dead && (!owner_write || action != owner::Action::write || job.original->size != sizeof(hash::Digest)))
            return Result::confirmation;
        if (peer.version == Version::original && !capture) return Result::conflict;
    }
    if (verifying && !dead) return Result::conflict;
    if (fresh) job.spent = job.starts = 0;
    else {
        if (!io.protocol_harness() || job.original) return Result::conflict;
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
}
