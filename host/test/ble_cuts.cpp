// A cut discards the whole Session, all RAM flags and the chip's volatile state. Fork from
// each persistent snapshot of one uninterrupted run instead of replaying a quadratic prefix.
#include "ble_model.hpp"
#include "ble_owner.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <map>
#include <string>

using namespace xyf_sim::bluetooth;

namespace {
// The way this run goes: to the version that a new chip doesn't have.
U32 now() { return release(other(factory)).patch; }
U32 was() { return release(factory).patch; }
U32 last_chunk() { return now() == 2 ? 988 : 985; }
std::string before, after; // the two versions as the chip says them
void way(App from) {
    factory = from;
    before = std::string(release(from).name) + "+0";
    after = std::string(release(other(from)).name) + "+0";
}
const Bytes samples[] = {{}, sample(App::v101), sample(App::v102)}; // by App
struct Rig : Model {
    bool protocol_harness() override { return true; }
    const Bytes& image;
    const Release& want;
    // waited: how long the chip has been on when XY Forever first reads the port.
    Rig(Media& m, const Bytes& bytes, const Release& row, Chip* kept = nullptr, U32 waited = 1600)
        : Model(m, kept), image(bytes), want(row) {
        target = want.app;
        pass(waited);
    }
    bool whole(const Byte* application) const override { return !std::memcmp(application, image.data(), want.bytes); }
    bool earlier(const Byte* application) const override {
        const Bytes& old = samples[U32(other(target))];
        return Model::earlier(application) || !std::memcmp(application, old.data(), old.size());
    }
    Result boot(Task task = Task::startup) {
        Bytes scratch(want.bytes, 0);
        if (task == Task::update || task == Task::verify || task == Task::install) scratch = image;
        Result result = run(*this, task, scratch.data(), U32(scratch.size()), want, 0);
        assert(!unsafe);
        assert(result != Result::verified || (updated() && whole(media.flash.data() + 16)));
        return result;
    }
    // Only the Blackfin restarted: an open session is left first. A chip that says nothing needs a power cycle, and
    // waiting for that costs nothing.
    void kept_running(Chip kept) {
        const Bytes journal = media.journal, flash = media.flash;
        const bool silent = kept.off || (kept.application && !kept.runs);
        Rig after(media, image, want, &kept);
        const Result result = after.boot();
        if (!silent) {
            assert(result == Result::verified);
            return after.confirmed();
        }
        assert(result == Result::power_cycle && !after.changes && !after.writes && after.flag == pending);
        assert(media.journal == journal && media.flash == flash);
    }
    void confirmed() {
        assert(chip.application && updated() && flag == 0 && media.journal.size() == sizeof(Record));
        assert(whole(media.flash.data() + 16));
        Rig next(media, image, want);
        assert(next.boot() == Result::idle && !next.changes && !next.writes);
    }
    // This start changes nothing and keeps every OS from starting.
    void blocked(Result expected) {
        const Bytes journal = media.journal, flash = media.flash;
        assert(boot() == expected && !changes && !writes && media.journal == journal && media.flash == flash);
    }
};

struct Sweep : Rig {
    U32 part, parts; // parts 0: a sample
    unsigned cuts = 0, restarts = 0;
    std::map<std::string, unsigned> coverage;
    Sweep(Media& m, const Bytes& bytes, const Release& row, U32 one, U32 of)
        : Rig(m, bytes, row), part(one), parts(of) {}
    void point(const char* name, U32 number) override {
        ++coverage[name];
        const bool inside = !std::strncmp(name, "record_", 7); // drawn cells, many times over
        if (!parts && (inside ? number % 4 != 0 : number > 4 && number != 494 && number != last_chunk())) return;
        if (++cuts % (parts ? parts : 1) != part) return;
        Media saved = media;
        Rig after(saved, image, want);
        Result result = after.boot();
        if (media.journal.empty()) {
            assert(result == Result::idle && after.valid() && !after.updated() && !after.changes && !prepares);
        } else if (media.journal.size() == sizeof(Record)) {
            assert(result == Result::idle && chip.application && after.updated() && !after.changes);
        } else {
            if (result != Result::verified) std::fprintf(stderr, "cut %s %u: %s\n", name, number, message(result));
            assert(result == Result::verified && after.screen == "Finishing Bluetooth update: keep the OP-XY on");
            // Once its loader says 1.0.2, a power cut never costs another write.
            assert(after.prepares == (updated() ? 0u : 1u));
            after.confirmed();
            // The moments the chip waits for the Blackfin, not inside one of its own steps.
            for (const char* rest : {"read", "save", "sync", "publish", "marker", "ack", "reply", "loader_greeting"})
                if (!std::strcmp(name, rest)) {
                    Media same = media;
                    Rig(same, image, want).kept_running(chip);
                    ++restarts;
                }
        }
    }
};

void sweep(const Bytes& image, const Release& want, U32 part, U32 parts, Media media = {}) {
    Sweep transfer(media, image, want, part, parts);
    assert(transfer.boot(Task::update) == Result::verified);
    transfer.confirmed();
    for (const char* stage : {"chunk", "accepted", "ack"}) assert(transfer.coverage[stage] == last_chunk());
    for (const char* stage : {"erasing", "erased", "half", "programmed"}) assert(transfer.coverage[stage] == 60);
    for (const char* stage : {"save", "sync", "publish"}) assert(transfer.coverage[stage] == 2);
    assert(transfer.coverage["record"] == 4);
    for (const char* stage : {"record_erasing", "record_word"}) assert(transfer.coverage[stage] == 48);
    for (const char* stage :
         {"marker", "session", "prepare", "invalid", "header", "finish", "exit", "jump", "app_greeting", "clear"})
        assert(transfer.coverage[stage] == 1);
    assert(parts || transfer.restarts > 15);
    std::printf("%u cuts, part %u of %u, %u restarts checked, source events:\n", transfer.cuts, part, parts,
                transfer.restarts);
    for (auto& pair : transfer.coverage) std::printf("  %s %u\n", pair.first.c_str(), pair.second);
}

void faults(const Bytes& image, const Release& want) {
    Media baseline;
    for (bool running : {false, true}) {
        Media media;
        // (the mode check knows 1.0.1's loader alone)
        Rig probe(media, image, want);
        if (running) probe.leave();
        const bool knows = !running && was() == 1;
        assert(probe.boot(Task::probe) == (knows ? Result::probed : Result::peer));
        assert(probe.chip.application == running && !probe.chip.session && probe.exits == knows);
        assert(probe.changes == (knows ? 2u : 0u));
        assert(!probe.prepares && !probe.writes && media.flash == baseline.flash && media.journal.empty());
        Rig start(media, image, want);
        if (running) start.leave();
        start.fault = Fault::busy;
        start.millis = 0xfffffffeu;
        assert(start.boot(Task::update) == Result::verified && start.chunks == last_chunk());
        start.confirmed();
    }
    // A greeting still on its way when the session opens comes before the first erase, and stops nothing.
    Media late;
    Rig crossed(late, image, want);
    crossed.fault = Fault::session_greeting;
    assert(crossed.boot(Task::update) == Result::verified && crossed.prepares == 1);
    crossed.confirmed();
    for (Fault f :
         {Fault::silence,       Fault::bad_crc,        Fault::stale_route,   Fault::foreign,      Fault::wrong_loader,
          Fault::restart,       Fault::lost_prepare,   Fault::lost_chunk,    Fault::lost_finish,  Fault::refuse,
          Fault::forever_busy,  Fault::stuck,          Fault::wrong_runtime, Fault::no_runtime,   Fault::bad_readback,
          Fault::marker_failed, Fault::low_at_prepare, Fault::weak_bit,      Fault::lost_session, Fault::double_session,
          Fault::wrong_target}) {
        Media media;
        Rig bad(media, image, want);
        bad.fault = f;
        assert(bad.boot(Task::update) != Result::verified);
        if (f != Fault::no_runtime && f != Fault::wrong_runtime && f != Fault::stuck && f != Fault::weak_bit)
            assert(!bad.exits);
        if (f == Fault::lost_finish) assert(bad.finishes == 1 && bad.updated());
        if (f == Fault::lost_chunk || f == Fault::restart) assert(bad.chunks == 494 && !bad.valid());
        if (f == Fault::lost_prepare) assert(bad.prepares == 1 && !bad.chunks && !bad.valid());
        if (f == Fault::low_at_prepare || f == Fault::bad_readback || f == Fault::marker_failed) assert(!bad.prepares);
        if (media.journal.empty()) {
            assert(!bad.prepares && media.flash == baseline.flash);
            continue;
        }
        assert(media.journal.size() == sizeof(Record) + want.bytes);
        Media same = media;
        Rig(same, image, want).kept_running(bad.chip);
        Rig retry(media, image, want);
        assert(retry.boot() == Result::verified);
        retry.confirmed();
    }
    Media media;
    Rig empty(media, image, want);
    empty.power = false;
    assert(empty.boot(Task::update) == Result::battery && !empty.commands && !empty.writes);
    empty.flag = pending;
    assert(empty.boot(Task::update) == Result::conflict && !empty.commands);
    Bytes wrong = image;
    wrong.back() ^= 1;
    Rig reject(media, wrong, want);
    assert(reject.boot(Task::update) == Result::corrupt && !reject.commands && !reject.writes);
    Rig interrupted(media, image, want);
    interrupted.fault = Fault::lost_chunk;
    assert(interrupted.boot(Task::update) == Result::transfer);
    Rig refuse(media, image, want);
    assert(refuse.boot(Task::probe) == Result::conflict && !refuse.commands);
    Rig no_power(media, image, want);
    no_power.power = false;
    assert(no_power.boot() == Result::battery && !no_power.commands && !no_power.writes);
    // An answer that is none, or another chip's, costs no try either.
    for (Fault f : {Fault::silence, Fault::bad_crc, Fault::foreign, Fault::wrong_loader}) {
        Rig deaf(media, image, want);
        deaf.fault = f;
        const bool answers = f == Fault::foreign || f == Fault::wrong_loader;
        deaf.blocked(answers ? Result::peer : Result::power_cycle);
    }
    for (U32 n = 2; n <= attempts; ++n) {
        Rig retry(media, image, want);
        retry.fault = Fault::lost_chunk;
        assert(retry.boot() == Result::transfer && !retry.exits && retry.flag == pending);
        assert(media.journal[6] == n);
    }
    for (int i = 0; i < 5; ++i) Rig(media, image, want).blocked(Result::exhausted);
}

// The journal and chip after this many tries, the last one ended by fault f.
Media tries(const Bytes& image, const Release& want, U32 count, Fault f) {
    Media media;
    for (U32 n = 1; n <= count; ++n) {
        Rig turn(media, image, want);
        turn.fault = n == count ? f : Fault::lost_chunk;
        assert(turn.boot(n == 1 ? Task::update : Task::startup) != Result::verified);
        assert(media.journal[6] == n);
    }
    return media;
}

const U32 page = 4096;
const Byte written = 1, unstarted = 2; // the journal's phases
// The owner asks: a fresh set of tries, and the chip ends with the whole application.
void repaired(Media& media, const Bytes& image, const Release& want) {
    Media cut = media;
    Rig fails(cut, image, want);
    fails.fault = Fault::lost_chunk;
    assert(fails.boot(Task::update) == Result::transfer && cut.journal[5] == written && cut.journal[6] == 1);
    Rig asked(media, image, want);
    assert(asked.boot(Task::update) == Result::verified && asked.prepares == 1);
    asked.confirmed();
}
void version(Media& media, U32 last, U32 build = 0) {
    const Byte record[] = {
        0x19, 0xb6, 0x82, 0x5a, 1, 0, 0, 0, Byte(last), Byte(last >> 8), Byte(build), Byte(build >> 8)};
    std::copy(record, record + sizeof(record), media.flash.begin());
}
void erase_record(Media& media) { std::fill(media.flash.begin(), media.flash.begin() + 16, 255); }

// 1: whatever became of the job, a loader without an application blocks the OS, and the owner's yes writes it again.
void dead_ends(const Bytes& image, const Release& want) {
    Media receipt;
    Rig done(receipt, image, want);
    assert(done.boot(Task::update) == Result::verified);
    const Media cut = tries(image, want, 1, Fault::lost_chunk);

    Media lost = cut; // the job is gone, the chip half written
    lost.journal.clear();
    for (int i = 0; i < 4; ++i) Rig(lost, image, want).blocked(Result::broken);
    repaired(lost, image, want);
    for (U32 torn : {4u, 8u}) { // the all-ones forms
        Media half = cut;
        half.journal.clear();
        version(half, now());
        std::fill(half.flash.begin() + torn, half.flash.begin() + 16, 255);
        Rig(half, image, want).blocked(Result::broken);
        repaired(half, image, want);
    }
    Media spent = tries(image, want, attempts, Fault::lost_chunk);
    Rig(spent, image, want).blocked(Result::exhausted);
    repaired(spent, image, want);

    Media back = receipt; // stock put 1.0.1 back
    back.flash = Media().flash;
    Rig(back, image, want).blocked(Result::idle);
    Media stopped = back; // or was cut while it did
    repaired(back, image, want);
    erase_record(stopped);
    Rig(stopped, image, want).blocked(Result::broken);
    repaired(stopped, image, want);

    for (U32 i = 0; i <= sizeof(Record); ++i) { // the last one in the image
        Media damaged = cut;
        damaged.journal[i] ^= 1;
        Rig(damaged, image, want).blocked(i < sizeof(Record) ? Result::broken : Result::corrupt);
        if (i % 16 == 0) repaired(damaged, image, want);
        Media whole;
        whole.journal = cut.journal;
        whole.journal[i] ^= 1;
        Rig(whole, image, want).blocked(Result::corrupt);
    }
    for (U32 size : {1u, 63u, 64u, 100u, want.bytes, want.bytes + 63}) {
        Media damaged = cut;
        damaged.journal.resize(size);
        // Scratch can still hold a valid old image even though this load supplied none.
        Rig stale(damaged, image, want);
        Bytes scratch = image;
        assert(run(stale, Task::startup, scratch.data(), want.bytes, want, 0) != Result::verified);
        assert(!stale.prepares && !stale.writes);
        Rig(damaged, image, want).blocked(size < sizeof(Record) ? Result::broken : Result::corrupt);
        repaired(damaged, image, want);
    }

    // No unfinished update: an unknown version may be a newer application, and stays.
    for (bool record : {false, true})
        for (bool running : {false, true}) {
            Media newer = receipt;
            if (!record) newer.journal.clear();
            version(newer, 7);
            newer.flash[16] ^= 1;
            Rig(newer, image, want).blocked(Result::idle);
            const Media before = newer;
            Rig asked(newer, image, want);
            asked.mixed_runs = 7;
            if (running) asked.leave();
            assert(asked.boot(Task::update) == Result::conflict && !asked.changes && !asked.writes);
            assert(newer.journal == before.journal && newer.flash == before.flash);
        }
    // A torn version and a damaged job. Anything after the record shows an unfinished update, so the owner's yes writes.
    // A record alone, or less, could have been a receipt's: still refused.
    for (U32 size : {U32(sizeof(Record)) + want.bytes, 65u, 64u, 63u}) {
        Media both = cut;
        both.journal[40] ^= 1;
        both.journal.resize(size);
        version(both, now(), 255);
        Rig(both, image, want).blocked(size < sizeof(Record) ? Result::media : Result::corrupt);
        if (size > sizeof(Record)) {
            repaired(both, image, want);
            continue;
        }
        const Media before = both;
        Rig asked(both, image, want);
        assert(asked.boot(Task::update) == Result::conflict && !asked.changes && !asked.writes);
        assert(both.journal == before.journal && both.flash == before.flash);
    }
    for (Fault f : {Fault::silence, Fault::foreign}) { // no answer, no job: nothing to hold against the OS
        Media quiet;
        Rig none(quiet, image, want);
        none.fault = f;
        none.blocked(Result::idle);
    }
}

// 2: frames queue while nobody reads, and past about 13 s the first is damaged.
void queued(const Bytes& image, const Release& want) {
    const Media cut = tries(image, want, 1, Fault::lost_chunk);
    for (U32 waited : {3100u, 3500u, 5000u, 12900u, 13500u, 20000u, 40000u}) {
        Media media;
        Rig first(media, image, want, nullptr, waited);
        assert(first.boot(Task::update) == Result::verified);
        first.confirmed();
        Media again = cut;
        Rig recovery(again, image, want, nullptr, waited);
        assert(recovery.boot() == Result::verified && recovery.prepares == 1);
        recovery.confirmed();
    }
    for (bool reads : {true, false})
        for (U32 save : {3500u, 8000u, 13500u, 20000u}) {
            Media media;
            Rig slow(media, image, want);
            slow.reads_on = reads;
            slow.save_ms = save;
            assert(slow.boot(Task::update) == Result::verified);
            slow.confirmed();
        }
    Media media;
    Rig restarts(media, image, want);
    restarts.fault = Fault::restart; // its greeting ends the transfer before the next chunk
    assert(restarts.boot(Task::update) == Result::transfer && restarts.chunks == 494 && !restarts.exits);
}

// 3: the application's own 1.0.2 proves nothing. Stock started it without a record, over an old last page.
void false_done(const Bytes& image, const Release& want) {
    for (U32 tried : {1u, attempts}) {
        Media media = tries(image, want, tried, Fault::lost_chunk);
        const Bytes old = Media().flash;
        std::copy(image.begin(), image.end(), media.flash.begin() + 16);
        std::copy(old.begin() + 16 + 59 * page, old.end(), media.flash.begin() + 16 + 59 * page);
        Rig started(media, image, want);
        started.mixed_runs = Byte(now());
        started.leave();
        started.pass(1200);
        assert(started.chip.application && started.chip.runs == now() && !started.valid());
        if (tried == attempts) {
            assert(started.boot() == Result::exhausted && !started.writes);
            repaired(media, image, want);
            continue;
        }
        assert(started.boot() == Result::verified && started.prepares == 1);
        started.confirmed();
    }
}

// 4: a cut inside the record's erase or its version words leaves any version.
void torn(const Bytes& image, const Release& want) {
    const Media cut = tries(image, want, 1, Fault::lost_chunk);
    U32 noise = 1;
    for (U32 n = 0; n < 96 + 64; ++n) {
        Media media = cut;
        version(media, n & 1 ? now() : was());
        for (U32 bits = n < 96 ? 1 : n % 7 + 1; bits; --bits) {
            noise = noise * 1103515245u + 12345u;
            const U32 bit = n < 96 ? n : (noise >> 16) % 96;
            media.flash[bit / 8] |= Byte(1 << bit % 8);
        }
        if (media.flash[8] == now() && Rig(media, image, want).updated()) continue; // not torn
        Rig next(media, image, want);
        assert(next.boot() == Result::verified && next.prepares == 1);
        next.confirmed();
    }
}

// 5: one bit that didn't take. The finish accepts it, the loader says 1.0.2, and the application hangs.
void unstartable(const Bytes& image, const Release& want) {
    Media media;
    Rig first(media, image, want);
    first.fault = Fault::weak_bit;
    assert(first.boot(Task::update) == Result::unconfirmed && first.updated() && first.exits == 2);
    assert(media.journal[5] == unstarted && media.journal[6] == 1);
    Media same = media;
    Rig(same, image, want).kept_running(first.chip); // still hanging: only a power cycle helps
    Chip waited = first.chip; // or the loader's watchdog
    Rig woken(same, image, want, &waited, 10000);
    assert(woken.boot() == Result::verified && woken.prepares == 1);
    Rig next(media, image, want);
    assert(next.boot() == Result::verified && next.prepares == 1);
    next.confirmed();

    Media always;
    U32 prepares = 0;
    for (U32 n = 1; n <= attempts; ++n) {
        Rig bad(always, image, want);
        bad.fault = Fault::weak_bit;
        assert(bad.boot(n == 1 ? Task::update : Task::startup) == Result::unconfirmed);
        prepares += bad.prepares;
        assert(always.journal[5] == unstarted && always.journal[6] == n);
    }
    assert(prepares == attempts);
    Rig(always, image, want).blocked(Result::exhausted);
    repaired(always, image, want);

    // At the limit a loader that holds 1.0.2 is started, once.
    for (bool starts : {true, false}) {
        Media held = tries(image, want, attempts, Fault::lost_finish);
        assert(held.journal[5] == written);
        Rig last(held, image, want);
        if (!starts) last.fault = Fault::no_runtime;
        assert(last.boot() == (starts ? Result::verified : Result::unconfirmed) && !last.prepares && last.exits == 1);
        if (starts) last.confirmed();
        else Rig(held, image, want).blocked(Result::exhausted);
    }
    Media running = tries(image, want, attempts, Fault::lost_finish);
    Rig already(running, image, want);
    already.leave(); // stock started it
    assert(already.boot() == Result::verified && !already.prepares);
    already.confirmed();
    for (Fault f : {Fault::silence, Fault::bad_crc, Fault::foreign, Fault::wrong_loader}) {
        Media unknown = tries(image, want, attempts, Fault::lost_chunk);
        Rig quiet(unknown, image, want);
        quiet.fault = f;
        quiet.blocked(f == Fault::foreign || f == Fault::wrong_loader ? Result::peer : Result::power_cycle);
    }
}

// 6: the record is erased and the old application whole: stock started it.
void old_application(const Bytes& image, const Release& want) {
    for (bool erased : {true, false}) {
        Media media = tries(image, want, 1, Fault::lost_chunk);
        media.flash = Media().flash;
        if (erased) erase_record(media);
        else version(media, 65, 3);
        Rig started(media, image, want);
        started.leave();
        started.pass(1200);
        assert(started.chip.runs == was());
        assert(started.boot() == Result::verified && started.prepares == 1);
        started.confirmed();
    }
    // Stock's exit inside a session without a record turns the chip off: a power cycle, then the retry.
    Media media = tries(image, want, 1, Fault::lost_chunk);
    Rig off(media, image, want);
    off.chip.session = true;
    off.leave();
    assert(off.chip.off);
    Chip dead = off.chip;
    Rig(media, image, want).kept_running(dead);
    Rig cold(media, image, want);
    assert(cold.boot() == Result::verified);
    cold.confirmed();
}

// 7: a session that isn't open, or is closing, gets no prepare and no exit. One left open is ended, once per start.
void sessions(const Bytes& image, const Release& want) {
    for (Fault f : {Fault::lost_session, Fault::double_session})
        for (Task task : {Task::update, Task::probe}) {
            if (task == Task::probe && was() != 1) continue;
            Media media;
            Rig bad(media, image, want);
            bad.fault = f;
            assert(bad.boot(task) == Result::peer && !bad.prepares && !bad.exits && media.flash == Media().flash);
            bad.fault = Fault::none;
            if (task == Task::update) bad.kept_running(bad.chip);
        }
    const Media cut = tries(image, want, 1, Fault::lost_chunk), whole = tries(image, want, 1, Fault::lost_finish);
    for (const Media* from : {&cut, &whole})
        for (bool queued : {false, true}) {
            Media media = *from;
            Chip open = {};
            Model(media, &open).pass(queued ? 3000 : 0);
            open.session = true;
            Rig left(media, image, want, &open);
            assert(left.boot() == Result::verified && left.prepares == (from == &cut));
            left.confirmed();
        }
    // A session command that lands while the loader restarts opens another session: that start stops, the next one ends it.
    Media media = cut;
    Chip open = {};
    open.session = open.again = true;
    open.leaving = 111;
    Rig left(media, image, want, &open);
    assert(open.session && !open.leaving && left.boot() == Result::verified);
    left.confirmed();
}

// 8: the application's answer ends with the serial and the owner's name, as they are.
void names(const Bytes& image, const Release& want) {
    const std::string erased(18, '\xff'), said = ";mode:bootloader;product:other;bl_version:1;sw_version:";
    for (const std::string& name : {std::string("Zo\xc3\xab"), std::string("a;b"), std::string(";"), std::string(),
                                    std::string("sw_version:"), said + "9.9.9+9", said + before})
        for (const std::string& serial : {std::string("XXXXXXXX"), erased}) {
            Media media;
            Rig named(media, image, want);
            named.name = name;
            named.serial = serial;
            named.leave();
            assert(named.boot(Task::update) == Result::verified);
            named.confirmed();
            Media newer; // a name that says 1.0.1 hides no newer version, and one that says 1.0.2 completes nothing
            version(newer, 7);
            newer.flash[16] ^= 1;
            Rig other(newer, image, want);
            other.name = name;
            other.mixed_runs = 7;
            other.leave();
            assert(other.boot(Task::update) == Result::conflict && !other.changes && !other.writes);
            Media unproven;
            Rig wrong(unproven, image, want);
            wrong.name = said + after;
            wrong.fault = Fault::wrong_runtime;
            assert(wrong.boot(Task::update) == Result::unconfirmed && unproven.journal[5] == unstarted);
        }
}

// 9: a prepare that arrives for the other loader's slot. The application's record is still there: nothing follows.
void wrong_slot(const Bytes& image, const Release& want) {
    for (bool ones : {false, true}) {
        Media media;
        if (ones) std::fill(media.flash.begin() + 4, media.flash.begin() + 16, 255);
        const Bytes before = media.flash;
        Rig bad(media, image, want);
        bad.fault = Fault::wrong_target;
        assert(bad.boot(Task::update) == Result::transfer && !bad.spare && !bad.exits && media.flash == before);
        bad.fault = Fault::none;
        bad.kept_running(bad.chip);
    }
    // Without a record before, both prepares look the same. The finish refuses, and the next start writes.
    Media media = tries(image, want, 1, Fault::lost_chunk);
    Rig unseen(media, image, want);
    unseen.fault = Fault::wrong_target;
    assert(unseen.boot() == Result::transfer && unseen.spare && !unseen.exits && !unseen.valid());
    Rig next(media, image, want);
    assert(next.boot() == Result::verified);
    next.confirmed();
}

// Independent identity and a public file. Failed loads can leave only a trusted private copy.
struct Owner : Rig {
    Original& original;
    bool deny_backup = false, deny_match = false;
    bool checked = false;
    bool corroborates_receipt() override { return checked; }
    bool protocol_harness() override { return false; }
    bool backup_original(const Byte* line, U32 size) override {
        Original value = {};
        return !deny_backup && !prepares && identity_digest(line, size, other(target), value) &&
               (!original.size || !std::memcmp(value.bytes, original.bytes, value.size));
    }
    bool matches_original(const Byte* line, U32 size) override {
        Original value = {};
        return !deny_match && identity_digest(line, size, target, value) && original.size == value.size &&
               !std::memcmp(value.bytes, original.bytes, value.size);
    }
    bool lose_check_reply = false;
    bool missing = false;
    Owner(Media& media, const Bytes& image, const Release& want, Original& saved)
        : Rig(media, image, want), original(saved) {}
    Original* original_identity() override { return &original; }
    Load load(Record& r, Byte* bytes, U32& n) override {
        if ((!writes && missing) || (writes && lose_check_reply)) return Load::failed;
        return Model::load(r, bytes, n);
    }
};
void product_serial(const Bytes& image, const Release& want) {
    const std::string mac = "mac:AA_BB_CC_DD_EE_FF;", serial = "serial:ABCDEFGH", field = ";product_serial:XYFAKE01";
    const std::string tail = ";name:Zoë;Name;sku:TE033AS001";
    auto digest = [](bool old, const std::string& suffix, Original& out) {
        const std::string line =
            (old ? "mode:normal;product:OP-XY;sw_version:1.0.1+0;" : "mode:normal;product:OP-XY;sw_version:1.0.2+0;") +
            suffix;
        return identity_digest(reinterpret_cast<const Byte*>(line.data()), U32(line.size()),
                               old ? App::v101 : App::v102, out);
    };
    for (const auto& module : {serial, serial + "IJKLMNOPQR"}) {
        Original old = {}, current = {}, plain = {};
        const auto body = mac + module + field + tail;
        assert(digest(true, body, old) && digest(false, body, current) && old.size == 32);
        assert(!std::memcmp(old.bytes, current.bytes, 32));
        assert(digest(false, mac + module + tail, plain) && std::memcmp(old.bytes, plain.bytes, 32));
    }
    for (bool old : {false, true}) {
        Original rejected = {};
        for (const char* bad : {"", "XYFAKE0", "XYFAKE012", "XY;AKE01", "XY FAKE1", "XYFAKE0\xff"})
            assert(!digest(old, mac + serial + ";product_serial:" + bad + tail, rejected));
        assert(!digest(old, mac + serial + field + field + tail, rejected));
        assert(!digest(old, mac + field.substr(1) + tail, rejected));
        assert(!digest(old, mac + serial + field + ";name:;sku:TE033AS001", rejected));
    }
    // Emit the optional field through the synthetic peer's unescaped serial text.
    Media media;
    Original saved = {};
    Owner first(media, image, want, saved);
    first.serial = "ABCDEFGH" + field;
    assert(first.boot(Task::update) == Result::verified);
    // Even with a replayed complete receipt, changing only the product serial requires review.
    Owner replay(media, image, want, saved);
    replay.checked = true;
    replay.serial = "ABCDEFGH;product_serial:XYFAKE02";
    replay.leave();
    replay.blocked(Result::identity);
}

void owner_recovery(const Bytes& image, const Release& want) {
    product_serial(image, want);
    for (const char* raw :
         {"mode:normal;product:OP-XY;sw_version:1.0.1+0;x",
          "mode:normal;product:OP-XY;sw_version:1.0.1+0;mac:AA_BB_CC_DD_EE_FF;serial:;name:x;sku:TE033AS001",
          "mode:normal;product:OP-XY;sw_version:1.0.1+0;mac:AA_BB_CC_DD_EE_FF;serial:AB;name:x"}) {
        Original invalid = {};
        assert(!identity_digest(reinterpret_cast<const Byte*>(raw), U32(std::strlen(raw)), App::v101, invalid));
    }
    // No evidence or saved decision, not even a replayed complete journal plus the
    // exact pinned image, can request a second erase on behalf of the owner.
    {
        Media fresh;
        Original sealed = {};
        Owner denied(fresh, image, want, sealed);
        denied.deny_backup = true;
        assert(denied.boot(Task::update) == Result::identity && !denied.prepares && !denied.writes && !sealed.size);
        Owner interrupted(fresh, image, want, sealed);
        interrupted.fault = Fault::lost_chunk;
        assert(interrupted.boot(Task::update) == Result::transfer && interrupted.prepares == 1 && sealed.size == 32);
        const Media replay = fresh;
        for (U32 n = 0; n != 5; ++n) Owner(fresh, image, want, sealed).blocked(Result::confirmation);
        Owner asked(fresh, image, want, sealed);
        asked.fault = Fault::lost_prepare;
        assert(asked.boot(Task::update) == Result::transfer && asked.prepares == 1 && fresh.journal[6] == 1);
        Owner(fresh, image, want, sealed).blocked(Result::confirmation);
        fresh.journal = replay.journal;
        Owner(fresh, image, want, sealed).blocked(Result::confirmation);
        fresh.flash = Media().flash;
        Owner(fresh, image, want, sealed).blocked(Result::confirmation);
        Owner changed(fresh, image, want, sealed);
        changed.serial = "different";
        assert(changed.boot(Task::update) == Result::identity && !changed.prepares && !changed.writes);
        version(fresh, 7);
        Owner(fresh, image, want, sealed).blocked(Result::conflict);
        Owner unknown(fresh, image, want, sealed);
        assert(unknown.boot(Task::update) == Result::conflict && !unknown.changes && !unknown.writes);
        fresh = replay;
        fresh.journal.back() ^= 1;
        Owner(fresh, image, want, sealed).blocked(Result::corrupt);
        fresh = replay;
        Owner stock(fresh, image, want, sealed);
        stock.mixed_runs = Byte(now());
        stock.leave();
        assert(stock.boot() == Result::launch_confirmation && !stock.changes && !stock.writes);
        Owner gone(fresh, image, want, sealed);
        assert(gone.boot(Task::verify) == Result::conflict && !gone.changes && !gone.writes);
        Original lost = {};
        fresh.journal.clear();
        Owner rescue(fresh, image, want, lost);
        assert(rescue.boot(Task::update) == Result::identity && !rescue.changes && !rescue.writes);
    }
    // A lost finish reply leaves the whole target. Losing the check publication reply next
    // must not permit an exit, and the next start needs no more prepares.
    Media held;
    Original identity = {};
    Owner interrupted(held, image, want, identity);
    interrupted.fault = Fault::lost_finish;
    assert(interrupted.boot(Task::update) == Result::transfer && interrupted.exits == 1); // original only
    Owner(held, image, want, identity).blocked(Result::launch_confirmation);
    Media damaged = held;
    damaged.journal.resize(sizeof(Record));
    Owner(damaged, image, want, identity).blocked(Result::corrupt);
    damaged = held;
    Owner missing_backup(damaged, image, want, identity);
    missing_backup.deny_match = true;
    assert(missing_backup.boot(Task::verify) == Result::identity && !missing_backup.prepares &&
           damaged.journal[5] == 4);
    Owner waiting(held, image, want, identity);
    waiting.lose_check_reply = true;
    assert(waiting.boot(Task::verify) == Result::media && !waiting.exits && !waiting.prepares);
    assert(held.journal[5] == 4 && held.journal[25] == 1);
    Owner back(held, image, want, identity);
    assert(back.boot(Task::verify) == Result::verified && back.exits == 1 && !back.prepares);
    Owner(held, image, want, identity).blocked(Result::launch_confirmation); // public receipt alone
    Owner corroborated(held, image, want, identity);
    corroborated.checked = true;
    corroborated.blocked(Result::idle);
    // Even a valid receipt cannot excuse a contradictory live peer. These checks never
    // request a mode change, a start or an erase.
    for (Fault fault : {Fault::silence, Fault::foreign, Fault::changed_identity, Fault::none}) {
        Owner live(held, image, want, identity);
        live.checked = true;
        live.fault = fault;
        if (fault == Fault::changed_identity || fault == Fault::none) live.leave();
        live.blocked(fault == Fault::silence          ? Result::power_cycle :
                     fault == Fault::foreign          ? Result::peer :
                     fault == Fault::changed_identity ? Result::identity :
                                                        Result::idle);
    }
    for (U32 reported : {0u, was(), 7u}) {
        Media other = held;
        if (!reported) erase_record(other);
        else version(other, reported);
        Owner live(other, image, want, identity);
        live.checked = true;
        live.blocked(!reported ? Result::broken : reported == was() ? Result::confirmation : Result::conflict);
    }
    Media factory = held;
    factory.journal.clear();
    Original no_history = {};
    Owner(factory, image, want, no_history).blocked(Result::idle);
    for (Fault fault : {Fault::silence, Fault::foreign, Fault::none}) {
        Media orphan = factory;
        if (fault == Fault::none) version(orphan, 7);
        Owner unknown(orphan, image, want, no_history);
        unknown.fault = fault;
        unknown.blocked(fault == Fault::silence ? Result::power_cycle :
                        fault == Fault::foreign ? Result::peer :
                                                  Result::conflict);
    }
    Owner changed_peer(factory, image, want, no_history);
    assert(changed_peer.boot(Task::install) == Result::conflict && !changed_peer.prepares && !changed_peer.exits);
    Owner(factory, image, want, identity).blocked(Result::launch_confirmation);
    Owner no_evidence(factory, image, want, no_history);
    assert(no_evidence.boot(Task::verify) == Result::identity && !no_evidence.changes && !no_evidence.writes);

    Media media;
    Original saved = {};
    Owner first(media, image, want, saved);
    first.fault = Fault::changed_identity;
    assert(first.boot(Task::update) == Result::identity && first.prepares == 1 && saved.size);
    assert(media.journal.size() == sizeof(Record) && media.journal[5] == 4 && media.journal[25] == 1);
    const Media mismatch = media;
    Owner(media, image, want, saved).blocked(Result::launch_confirmation);
    media.journal = held.journal; // replay a genuine public receipt over an identity failure
    Owner(media, image, want, saved).blocked(Result::launch_confirmation);
    media.journal.clear();
    Owner(media, image, want, saved).blocked(Result::launch_confirmation);
    media = mismatch;
    // A missed application reply on a subsequent boot must never turn a mismatch into an automatic erase.
    Owner missed(media, image, want, saved);
    missed.fault = Fault::no_runtime;
    assert(missed.boot(Task::verify) == Result::launch_confirmation && !missed.prepares &&
           media.journal[5] == unstarted);
    for (U32 i = 0; i < 4; ++i) Owner(media, image, want, saved).blocked(Result::launch_confirmation);
    Owner repair(media, image, want, saved);
    assert(repair.boot(Task::update) == Result::launch_confirmation && !repair.prepares && !repair.exits);
    Owner check(media, image, want, saved);
    assert(check.boot(Task::verify) == Result::verified && !check.prepares && check.exits == 1);

    media = mismatch;
    for (U32 n = 2; n <= attempts; ++n) {
        Owner retry(media, image, want, saved);
        retry.fault = Fault::changed_identity;
        assert(retry.boot(Task::verify) == Result::identity && !retry.prepares && retry.exits == 1 &&
               media.journal[25] == n);
    }
    Owner(media, image, want, saved).blocked(Result::launch_confirmation);
    Owner confirmed(media, image, want, saved);
    assert(confirmed.boot(Task::verify) == Result::verified && !confirmed.prepares && confirmed.exits == 1);

    media = mismatch;
    media.flash = Media().flash; // stock put the original back
    Owner(media, image, want, saved).blocked(Result::confirmation);
    version(media, 7);
    Owner(media, image, want, saved).blocked(Result::conflict);

    // Lost publication after a launch. A private record alone can only be used on explicit repair.
    media = mismatch;
    media.journal.resize(3);
    Owner torn(media, image, want, saved);
    torn.blocked(Result::launch_confirmation);
    Original lost = {};
    Owner unbound(media, image, want, lost);
    unbound.missing = true;
    assert(unbound.boot(Task::update) == Result::identity && !unbound.writes && !unbound.changes);
    Original other = saved;
    other.size = 0xff; // the backup failed its independent check
    Owner stale(media, image, want, other);
    assert(stale.boot(Task::update) == Result::identity && !stale.changes && !stale.writes);
    Owner restore(media, image, want, saved);
    assert(restore.boot(Task::verify) == Result::verified && !restore.prepares && restore.exits == 1);

    // The store remembers the missing backup even if both copies disappeared and stock started mixed pages.
    media.journal.clear();
    media.flash[16] ^= 1;
    erase_record(media);
    Owner mixed(media, image, want, lost);
    mixed.missing = true;
    mixed.mixed_runs = Byte(now());
    mixed.leave();
    mixed.blocked(Result::media);
}
void wire() {
    const Byte greeting[] = {2, 49, 5, 5, 1, 187, 103, 0}; // independent frame vector
    Wire w;
    Frame f = {};
    f.type = 5;
    f.route = 0x31;
    f.size = 1;
    f.data[0] = 0xbb;
    assert(encode(f, w) && w.size == sizeof(greeting) && !std::memcmp(w.data, greeting, w.size));
    for (U32 i = 0; i < w.size; ++i) {
        w.data[i] ^= 1;
        Frame r;
        assert(!decode(w, r));
        w.data[i] ^= 1;
    }
    for (U32 len = 0; len <= 249; ++len) {
        f.size = Byte(len);
        for (U32 i = 0; i < len; ++i) f.data[i] = Byte(i % 3 == 0 ? 0 : i);
        Frame r;
        assert(encode(f, w) && decode(w, r) && r.size == len && !std::memcmp(r.data, f.data, len));
    }
    assert(crc16(reinterpret_cast<const Byte*>("123456789"), 9) == 0x31c3);
}
}
using Case = void (*)(const Bytes&, const Release&);
const Case cases[] = {dead_ends, queued, false_done, torn, unstartable, old_application, sessions, names, wrong_slot};
// There, back and there again on one chip, with a sample of the cuts on the way back.
void round_trip() {
    Media media;
    for (App to : {App::v102, App::v101, App::v102}) {
        way(other(to));
        const Release want = synthetic(to);
        if (to == App::v101) sweep(samples[U32(to)], want, 0, 0, media);
        Rig turn(media, samples[U32(to)], want);
        assert(!turn.updated() && turn.boot(Task::update) == Result::verified && turn.prepares == 1);
        turn.confirmed();
        media.journal.clear(); // as the sender does after a verified run
    }
}
// Nothing: the protocol and a sample of the cuts. --case N: one of the cases, from 1. --all PART PARTS [IMAGE]: that
// part of every cut. --back first: from 1.0.2 to 1.0.1.
int main(int argc, char** argv) {
    const bool back = argc > 1 && !std::strcmp(argv[1], "--back");
    if (back) --argc, ++argv;
    const App to = back ? App::v101 : App::v102;
    way(other(to));
    const std::string mode = argc > 2 ? argv[1] : "";
    const U32 number = argc > 2 ? U32(std::atoi(argv[2])) : 0;
    Bytes image = samples[U32(to)];
    if (mode == "--case") {
        cases[number - 1](image, synthetic(to));
        std::puts("Bluetooth model passed");
        return 0;
    }
    const bool real = argc > 4;
    if (real) {
        std::ifstream file(argv[4], std::ios::binary);
        file.read(reinterpret_cast<char*>(image.data()), std::streamsize(image.size()));
        if (!file || file.peek() != EOF || !approved(image.data(), release(to))) return 2;
    }
    const Release want = real ? release(to) : synthetic(to);
    assert(approved(image.data(), want) && !approved(image.data(), release(App::none)));
    assert(crc16(image.data(), want.bytes) == (real ? back ? 0x279b : 0x3b4c : back ? 0xb734 : 0x9017));
    if (!number) {
        wire();
        faults(image, want);
        owner_recovery(image, want);
        if (!back) round_trip();
        way(other(to));
    }
    sweep(image, want, number, mode == "--all" ? U32(std::atoi(argv[3])) : 0);
    std::puts("Bluetooth model passed");
}
