#include "ble_model.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace xyf_sim { namespace bluetooth {
// Fixed SHA-256 of the two samples, isolated from the official applications' pins.
const hash::Digest fixtures[] = {
    {{0x4b, 0x3a, 0xb9, 0xe2, 0xae, 0xbd, 0x76, 0x7b, 0x41, 0x74, 0x7a, 0xcd, 0x4f, 0x5b, 0xcc, 0x96,
      0x6a, 0x0c, 0x68, 0x73, 0x18, 0x64, 0x5c, 0x60, 0x5a, 0x8f, 0xeb, 0x73, 0x58, 0x64, 0x4e, 0x2b}},
    {{0x7c, 0x20, 0xd6, 0xfb, 0x03, 0x8f, 0xc9, 0x6a, 0xc9, 0xbc, 0x9e, 0x4b, 0x08, 0xa7, 0xee, 0x37,
      0xe8, 0xd9, 0xdc, 0x5f, 0x98, 0x5e, 0xaa, 0x6a, 0x6a, 0xc6, 0x81, 0xda, 0x57, 0x8e, 0x01, 0x8e}}};
App factory = App::v101;
Bytes sample(App app) {
    Bytes result(release(app).bytes);
    for (U32 i = 0; i < result.size(); ++i) result[i] = Byte(i * 37 + (i >> 8) + (app == App::v101 ? 13 : 0));
    return result;
}

namespace {
constexpr U32 record_size = 16, page_size = 4096;
const Byte magic[] = {0x19, 0xb6, 0x82, 0x5a};
U32 big(const Byte* p) { return (U32(p[0]) << 24) | (U32(p[1]) << 16) | (U32(p[2]) << 8) | p[3]; }
// The chip's own sums, apart from the updater's: an error in one must not agree with itself. By table: every byte of
// every transfer passes here.
struct Sums {
    uint16_t word[256];
    Byte byte[256];
    Sums() {
        for (U32 i = 0; i < 256; ++i) {
            U32 w = i << 8, b = i;
            for (U32 bit = 0; bit < 8; ++bit) {
                w = w << 1 ^ (w & 0x8000 ? 0x11021 : 0);
                b = b >> 1 ^ (b & 1 ? 0xb2 : 0);
            }
            word[i] = uint16_t(w);
            byte[i] = Byte(b);
        }
    }
};
const Sums sums;
U32 add_crc(U32 crc, const Byte* data, U32 size) {
    for (U32 i = 0; i < size; ++i) crc = (crc << 8 & 0xff00) ^ sums.word[(crc >> 8 ^ data[i]) & 0xff];
    return crc;
}
// A frame off the line: COBS up to its zero, then the sum over all but the last byte.
bool hear(const Wire& wire, Frame& f) {
    Byte raw[256];
    if (wire.size < 7 || wire.size > sizeof(wire.data) ||
        std::memchr(wire.data, 0, wire.size) != wire.data + wire.size - 1)
        return false;
    const U32 end = wire.size - 1;
    U32 n = 0, at = 0;
    while (at < end) {
        const U32 block = wire.data[at++];
        if (block - 1 > end - at) return false;
        std::memcpy(raw + n, wire.data + at, block - 1);
        n += block - 1;
        at += block - 1;
        if (block < 255 && at < end) raw[n++] = 0;
    }
    if (n < 5 || raw[3] + 5u != n) return false;
    Byte check = 0;
    for (U32 i = 0; i < n - 1; ++i) check = sums.byte[check ^ raw[i] ^ 0xa5];
    if (check != raw[n - 1]) return false;
    std::memcpy(&f, raw, n - 1);
    return true;
}
}
Media::Media() : flash(record_size + 60 * page_size) {
    std::copy(magic, magic + 4, flash.begin());
    flash[4] = 1;
    flash[8] = release(factory).patch;
    for (U32 i = record_size; i < flash.size(); ++i) flash[i] = Byte(i * 91 + (i >> 9));
}

bool Model::valid() const { return !std::memcmp(media.flash.data(), magic, 4); }
bool Model::ours(const Byte* p) const { return big(p) == 0x10000 && big(p + 4) == U32(newer()) << 16; }
bool Model::earlier(const Byte* application) const {
    static const Bytes flash = Media().flash;
    return !std::memcmp(application, flash.data() + record_size, 60 * page_size);
}
bool Model::updated() const {
    const Byte version[] = {1, 0, 0, 0, newer(), 0, 0, 0};
    return valid() && !std::memcmp(media.flash.data() + 4, version, sizeof(version));
}
U32 Model::random() {
    noise ^= noise << 13;
    noise ^= noise >> 17;
    noise ^= noise << 5;
    return noise;
}

void Model::mark(U32 value) {
    if (fault != Fault::marker_failed) flag = value;
    point(value ? "marker" : "clear");
}
Load Model::load(Record& record, Byte* image, U32& size) {
    point("read");
    if (media.journal.empty()) return Load::missing;
    if (media.journal.size() < sizeof(record)) return Load::failed;
    size = U32(media.journal.size() - sizeof(record));
    std::memcpy(&record, media.journal.data(), sizeof(record));
    if (image && image_size(size)) std::memcpy(image, media.journal.data() + sizeof(record), size);
    if (writes && fault == Fault::bad_readback) record.bytes[8] ^= 1;
    return Load::present;
}
bool Model::replace(const Record& record, const Byte* image, U32 size) {
    ++writes;
    point("save", writes);
    for (U32 ms = 0; ms < save_ms; ms += 100) {
        pass(100);
        if (reads_on) chip.tail = chip.head;
    }
    Bytes next(record.bytes, record.bytes + sizeof(record));
    next.insert(next.end(), image, image + size);
    point("sync", writes);
    media.journal.swap(next);
    point("publish", writes);
    return true;
}

// Time and what the chip sends by itself: the loader's greeting every 100 ms outside a session, the application's
// every second. An application that hangs ends with the watchdog the loader started.
void Model::pass(U32 ms) {
    for (; ms; --ms) {
        ++millis;
        ++chip.millis;
        if (chip.leaving && !--chip.leaving) {
            const bool again = chip.again;
            chip = {};
            chip.session = again;
        }
        if (!chip.application && !chip.session && !chip.off && chip.millis % 100 == 0) greet();
        if (chip.application && chip.runs && chip.millis % 1000 == 500) greet();
        if (chip.application && !chip.runs && chip.millis == 10000) chip = {};
    }
}
U32 Model::quiet(U32 most) const {
    const U32 at = chip.millis;
    U32 next = most + 1;
    const auto event = [&](U32 ms) { next = std::min(next, ms); };
    if (chip.leaving) event(chip.leaving);
    if (!chip.application && !chip.session && !chip.off) event(100 - at % 100);
    if (chip.application && chip.runs) event(1000 - (at + 500) % 1000);
    if (chip.application && !chip.runs && at < 10000) event(10000 - at);
    return next - 1;
}
void Model::greet() {
    if (!chip.application && !chip.session && !chip.off && chip.millis == 100)
        emit(0x32, 3, reinterpret_cast<const Byte*>("BL: Reset 00000000\n"), 19);
    const Byte flag = chip.application ? 0xaa : 0xbb;
    emit(0x31, 5, &flag, 1);
}
void Model::emit(Byte route, Byte type, const Byte* data, U32 size) {
    if (chip.application && fault == Fault::no_runtime) return;
    Frame f = {};
    f.route = fault == Fault::stale_route ? route ^ 1 : route;
    f.sequence = chip.sequence++;
    f.type = type;
    f.size = Byte(size);
    std::memcpy(f.data, data, size);
    Wire wire;
    if (!encode(f, wire)) return;
    if (fault == Fault::bad_crc) wire.data[wire.size - 2] ^= 0x80;
    for (U32 i = 0; i < wire.size; ++i) chip.ring[chip.head++ % sizeof(chip.ring)] = wire.data[i];
    while (chip.head - chip.tail >= sizeof(chip.ring)) chip.tail += sizeof(chip.ring);
}
void Model::info(Byte route) {
    const Byte* p = media.flash.data() + 4;
    U32 v[4] = {0, 0, 0, 0};
    if (chip.application) {
        v[0] = 1;
        v[2] = fault == Fault::wrong_runtime ? release(other(target)).patch : chip.runs;
    } else if (valid())
        for (U32 i = 0; i < 4; ++i) v[i] = p[i * 2] | U32(p[i * 2 + 1]) << 8;
    char text[250];
    const bool application = chip.application;
    const std::string reported = fault == Fault::changed_identity && chip.runs == newer() ? "changed" : serial;
    const std::string own = ";mac:" + mac + ";serial:" + reported + ";name:" + name + ";sku:TE033AS001";
    const int n = std::snprintf(text, sizeof(text), "mode:%s;product:%s;sw_version:%u.%u.%u+%u%s",
                                application ? "normal" : "bootloader", fault == Fault::foreign ? "other" : "OP-XY",
                                unsigned(v[0]), unsigned(v[1]), unsigned(v[2]), unsigned(v[3]),
                                application                  ? own.c_str() :
                                fault == Fault::wrong_loader ? ";bl_version:900.0.1+0;boot_slot:0" :
                                                               ";bl_version:1000.0.10+0;boot_slot:0");
    emit(route, 10, reinterpret_cast<const Byte*>(text), U32(n));
}
// Each erase and word can be cut inside: any cells may have changed by then.
bool Model::program_page(U32 number) {
    Byte* out = media.flash.data() + record_size + number * page_size;
    if (number >= 60 || !chip.prepared || valid()) {
        unsafe = true;
        return false;
    }
    for (U32 i = 0; i < page_size; i += 4) {
        const U32 cells = random();
        for (U32 k = 0; k < 4; ++k) out[i + k] |= Byte(cells >> 8 * k);
    }
    point("erasing", number);
    std::memset(out, 255, page_size);
    point("erased", number);
    std::memcpy(out, chip.page, page_size / 2);
    for (U32 i = 0; i < 4; ++i) out[page_size / 2 + i] = chip.page[page_size / 2 + i] | Byte(random());
    point("half", number);
    std::memcpy(out + page_size / 2, chip.page + page_size / 2, page_size / 2);
    if (fault == Fault::weak_bit && number == 30) out[0] ^= 1;
    point("programmed", number);
    std::memset(chip.page, 255, sizeof(chip.page));
    return true;
}
void Model::leave() {
    if (chip.application || chip.off) return;
    if (chip.session) {
        const bool restarts = valid();
        chip = {};
        chip.off = !restarts; // nothing but power brings it back
        return;
    }
    // Outside a session it jumps, whatever the flash holds.
    const Byte* application = media.flash.data() + record_size;
    chip = {};
    chip.application = true;
    chip.runs = whole(application) ? newer() : earlier(application) ? release(other(target)).patch : mixed_runs;
}
bool Model::request(const Frame& f) {
    const Byte* p = f.data;
    const Byte route = Byte(0x30 + (f.route >> 4));
    const auto ack = [&](Byte code) { emit(route, 14, &code, 1); };
    if (chip.off || (chip.application && !chip.runs)) return true;
    if (f.type == 9 && !f.size) {
        point("info");
        if (chip.application && chip.runs == newer() && ++named == 2 && fault == Fault::lost_identity) return true;
        info(route);
        return true;
    }
    if (f.type != 13 || !f.size) {
        unsafe = true;
        return false;
    }
    if (p[0] == 0xee && f.size == 1) {
        if (chip.application != (f.route != 0x13)) {
            unsafe = true;
            return false;
        }
        if (chip.session) {
            if (chip.leaving) chip.again = true;
            else chip.leaving = 111;
            return true;
        }
        if (chip.application) {
            ack(0x54);
            pass(125);
            Chip next = {};
            std::memcpy(next.ring, chip.ring, sizeof(next.ring)); // on the line before the restart
            next.head = chip.head;
            next.tail = chip.tail;
            chip = next;
            point("enter");
        } else {
            if (fault == Fault::session_greeting) greet();
            chip.session = true;
            point("session");
        }
        return true;
    }
    if (p[0] == 0x18 && f.size == 1) {
        // Never without the loader's own answer just before, and never without a valid record.
        if (!valid() || chip.application || !asked) unsafe = true;
        ++exits;
        if (fault == Fault::stuck) chip = {};
        else leave();
        point(chip.application ? "jump" : "exit");
        return true;
    }
    if (!chip.session) return true; // the loader says nothing to these outside a session
    if (p[0] == 0x10 && f.size == 1) {
        const Byte state[] = {0x54, Byte(!chip.leaving)};
        emit(route, 14, state, 2);
        return true;
    }
    // The try is saved before anything that changes the flash.
    if (marker() != pending || media.journal.size() != sizeof(Record) + release(target).bytes ||
        media.journal[5] != 1) {
        unsafe = true;
        return false;
    }
    if (fault == Fault::refuse) {
        ack(0x46);
        return true;
    }
    if (p[0] == 2 && f.size == 14 && p[9] == 0xb1) { // the application and its record stay
        chip.spare = true;
        chip.header = false;
        chip.received = 0;
        ack(0x54);
        return true;
    }
    if (chip.spare) { // it takes the header and every chunk, into the other loader's slot, and refuses the finish
        ++spare;
        if (chip.header) chip.received += f.size - 1u;
        chip.header = true;
        ack(p[0] == 5 ? 0x84 : 0x54);
        return true;
    }
    if (p[0] == 2 && f.size == 14 && p[9] == 0xb0 && ours(p + 1) && (big(p + 10) >> 10) == 0x210) {
        chip.product = big(p + 10);
        ++prepares;
        point("prepare");
        const Bytes before(media.flash.begin(), media.flash.begin() + record_size);
        // Early in the erase only a few cells have changed: the record still reads, with another version.
        for (U32 draw = 1; draw <= 48; ++draw) {
            for (U32 i = 0; i < record_size; ++i) media.flash[i] = before[i];
            for (U32 bits = (draw + 3) / 4; bits; --bits) {
                const U32 bit = random() % (record_size * 8);
                media.flash[bit / 8] |= Byte(1 << bit % 8);
            }
            point("record_erasing", draw);
        }
        std::fill(media.flash.begin(), media.flash.begin() + record_size, 255);
        if (!persist_flash()) return false;
        chip.prepared = true;
        chip.spare = chip.header = false;
        chip.received = chip.crc = 0;
        std::memset(chip.page, 255, sizeof(chip.page));
        point("invalid");
        if (fault == Fault::busy || fault == Fault::forever_busy) ack(0x92);
        if (fault != Fault::lost_prepare && fault != Fault::forever_busy) ack(0x54);
        return true;
    }
    if (chip.prepared && p[0] == 3 && !chip.header && f.size == 65 && big(p + 1) == 0xbeefcafe && p[5] == 3 &&
        big(p + 6) == release(target).bytes && ours(p + 12) && big(p + 20) == 0x1f000 && big(p + 24) == chip.product &&
        std::all_of(p + 28, p + 65, [](Byte b) { return !b; })) {
        chip.expected_crc = U32(p[10]) << 8 | p[11];
        chip.header = true;
        point("header");
        ack(0x54);
        return true;
    }
    if (chip.header && p[0] == 3 && chip.received < release(target).bytes &&
        f.size == 1 + std::min(chunk_bytes, release(target).bytes - chip.received)) {
        ++chunks;
        point("chunk", chunks);
        if (fault == Fault::restart && chunks == 494) {
            chip = {};
            return true;
        }
        // The finish compares this, over what arrived: nothing reads the flash back.
        chip.crc = add_crc(chip.crc, p + 1, f.size - 1u);
        for (U32 i = 1; i < f.size; ++i) {
            chip.page[chip.received % page_size] = p[i];
            ++chip.received;
            if (chip.received % page_size == 0 && !program_page(chip.received / page_size - 1)) return false;
        }
        point("accepted", chunks);
        if (fault != Fault::lost_chunk || chunks != 494) ack(0x54);
        return true;
    }
    if (chip.header && p[0] == 5 && f.size == 1 && chip.received == release(target).bytes) {
        ++finishes;
        point("finish");
        if (!program_page(chip.received / page_size)) return false;
        if (chip.crc != chip.expected_crc) {
            ack(0x84);
            return true;
        }
        // Real stock writes the validity word first. A torn version is observable.
        const Byte settings[] = {0x19, 0xb6, 0x82, 0x5a, 1, 0, 0, 0, newer(), 0, 0, 0, 0, 0, 0, 0};
        for (U32 i = 0; i < 16; i += 4) {
            for (U32 draw = 0; draw < 12; ++draw) {
                for (U32 k = i; k < i + 4; ++k) media.flash[k] = settings[k] | Byte(random());
                point("record_word", i * 4 + draw);
            }
            std::memcpy(media.flash.data() + i, settings + i, 4);
            point("record", i + 4);
        }
        if (!persist_flash()) return false;
        if (fault == Fault::busy) ack(0x92);
        if (fault != Fault::lost_finish) ack(0x54);
        return true;
    }
    unsafe = true;
    return false;
}
void Model::progress(U32 bytes) {
    if (bytes != chip.received || awaits) unsafe = true;
    point("ack", chunks);
}
bool Model::send(const Wire& wire) {
    Frame f;
    // A reply that never came ends the session's work: nothing is sent after it, least of all an exit.
    if (!hear(wire, f) || (f.route != 0x13 && (f.route & 0xcf) != 0x83) ||
        (awaits && !(settles && (f.type == 9 || f.data[0] == 0x10)))) {
        unsafe = true;
        return false;
    }
    ++commands;
    changes += f.type != 9 && f.data[0] != 0x10;
    awaits = f.route == 0x13 ? 0 : Byte(0x30 + (f.route >> 4));
    if (f.type == 13 && f.data[0] == 2 && fault == Fault::wrong_target) f.data[9] = 0xb1;
    const bool opens = f.type == 13 && f.data[0] == 0xee && !chip.application && !chip.session;
    const bool leaves = f.type == 13 && (f.data[0] == 0xee || f.data[0] == 0x18) && chip.session;
    bool taken = (opens && fault == Fault::lost_session) || (leaves && fault == Fault::lost_leave) || request(f);
    if (opens && fault == Fault::double_session) taken = request(f);
    asked = false;
    return taken;
}

bool Model::receive(Wire& wire, U32 timeout_ms) {
    const U32 start = millis;
    for (;;) {
        if (fault == Fault::silence) chip.tail = chip.head;
        for (U32 n = 1; n <= chip.head - chip.tail; ++n) {
            if (chip.ring[(chip.tail + n - 1) % sizeof(chip.ring)]) continue;
            wire.size = n <= sizeof(wire.data) ? n : 0;
            for (U32 i = 0; i < wire.size; ++i) wire.data[i] = chip.ring[(chip.tail + i) % sizeof(chip.ring)];
            chip.tail += n;
            pass(1);
            Frame f;
            if (!decode(wire, f)) return true;
            if (f.type == 5) point(f.data[0] == 0xaa ? "app_greeting" : "loader_greeting");
            if (awaits && f.route == awaits && f.data[0] != 0x92) {
                awaits = 0;
                asked = f.type == 10;
                if (!chunks || f.type != 14 || finishes) point("reply");
            }
            return true;
        }
        if (millis - start >= timeout_ms) return false;
        pass(1);
    }
}
}}
