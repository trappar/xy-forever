#include "ui/ble_rehearsal.hpp"
#include "platform/clock.hpp"
#include "boot/boot.hpp"
#include "menu/usb_menu.hpp"
#include "ui/battery.hpp"
#include "../../native/ble_session.hpp"

#if (!defined(XYF_BLE_REHEARSAL) && !defined(XYF_SIM)) || defined(XYF_BLE_PROBE)
#error The memory peer is only for the isolated rehearsal and the simulator.
#endif

namespace xyf_core { namespace ble {
namespace { namespace rehearsal {
namespace boot = xy_forever::xyf_boot;
constexpr U32 total = (image_bytes + chunk_bytes - 1) / chunk_bytes;
static_assert(total == 988 && image_bytes % chunk_bytes == 40, "review the transfer profile");
const char old_app[] = "mode:normal;product:OP-XY;sw_version:1.0.1+0;"
                       "mac:00_00_00_00_00_01;serial:DRY-RUN1;product_serial:FAKE0001;name:OP-XY;sku:TE033AS001";
const char new_app[] = "mode:normal;product:OP-XY;sw_version:1.0.2+0;"
                       "mac:00_00_00_00_00_01;serial:DRY-RUN1;product_serial:FAKE0001;name:OP-XY;sku:TE033AS001";
const char old_loader[] = "mode:bootloader;product:OP-XY;sw_version:1.0.1+0;bl_version:1000.0.10+0";
const char empty_loader[] = "mode:bootloader;product:OP-XY;sw_version:0.0.0+0;bl_version:1000.0.10+0";
const char new_loader[] = "mode:bootloader;product:OP-XY;sw_version:1.0.2+0;bl_version:1000.0.10+0";

bool identical(const Byte* a, const Byte* b, U32 size) {
    for (U32 i = 0; i < size; ++i)
        if (a[i] != b[i]) return false;
    return true;
}
template<U32 N> bool exact(const Byte* value, U32 size, const char (&text)[N]) {
    return size == N - 1 && identical(value, reinterpret_cast<const Byte*>(text), size);
}

// A fixed, independent transcript. Nothing here takes a transport or a function pointer.
struct Peer final {
    Byte* image;
    owner::OneAttempt& decision;
    U32 start;
    Original identity;
    Record record;
    Wire reply;
    U32 stage, flag, requests, received, acknowledged, chunks;
    Byte greeting;
    bool backed, compared;
    bool protocol_harness() { return false; }
    Original* original_identity() { return &identity; }
    bool backup_original(const Byte* data, U32 size) {
        if (backed || !exact(data, size, old_app)) return false;
        backed = true;
        return true;
    }
    bool matches_original(const Byte* data, U32 size) {
        compared = backed && exact(data, size, new_app);
        return compared;
    }
    bool corroborates_receipt() { return false; }
    U32 marker() { return flag; }
    void mark(U32 value) { flag = value; }
    void show(const char*) {} // The menu keeps the rehearsal warning up.
    U32 now_ms() { return xyf::clock::ms(); }
    bool powered() {
        return xyf::battery::update_power(xyf::battery::state, now_ms(), xy_forever::usb_menu::usb_resets());
    }
    void progress(U32 count) {
        if (count == received && count > acknowledged) acknowledged = count;
    }
    Load load(Record& out, Byte* data, U32& size) {
        if (!stage) return Load::missing;
        out = record;
        size = stage == 1 ? image_bytes : 0;
        if (size && (!data || !identical(data, image + image_bytes, size))) return Load::failed;
        return Load::present;
    }
    bool replace(const Record& next, const Byte* data, U32 size) {
        const Byte phases[] = {1, 4, 3}; // reserve, check, complete
        if (stage >= sizeof(phases) || next.bytes[5] != phases[stage] || next.bytes[6] != 1 || next.bytes[7] != 0xb0 ||
            next.bytes[25] != (stage == 1 ? 1u : 0u) || size != (stage == 0 ? image_bytes : 0u) || data != image ||
            !backed || (stage == 1 && chunks != total) || (stage == 2 && !compared))
            return false;
        record = next;
        for (U32 i = 0; i < size; ++i) image[image_bytes + i] = data[i];
        ++stage;
        return true;
    }
    bool respond(const Frame& f, const Byte* data, U32 size) {
        Frame r;
        r.type = f.type + 1;
        r.sequence = f.sequence;
        r.route = Byte(0x30 + (f.route >> 4));
        r.size = Byte(size);
        for (U32 i = 0; i < size; ++i) r.data[i] = data[i];
        return encode(r, reply);
    }
    template<U32 N> bool info(const Frame& f, const char (&text)[N]) {
        return f.type == 9 && !f.size && respond(f, reinterpret_cast<const Byte*>(text), N - 1);
    }
    bool receive(Wire& out, U32) {
        if (reply.size) {
            out = reply;
            reply.size = 0;
            return true;
        }
        if (!greeting) return false;
        Frame f = {};
        f.route = 0x31;
        f.type = 5;
        f.size = 1;
        f.data[0] = greeting;
        greeting = 0;
        return encode(f, out);
    }
    bool send(const Wire& wire);
};

bool Peer::send(const Wire& wire) {
    Frame f;
    const U32 n = requests++;
    const bool asks = n != 2 && n != 7 && n != 1003 && n != 1005;
    if (n >= 1008 || reply.size || greeting || !decode(wire, f) || f.sequence != Byte(n) ||
        f.route != (asks ? 0x83 + ((n & 3) << 4) : 0x13))
        return false;
    if (!(n & 31u)) {
        boot::tick();
        if (!boot::link_up() || now_ms() - start >= 5000) return false;
    }
    // Original loader -> original application -> capture -> loader -> update session.
    if (n == 0) greeting = 0xbb;
    if (n == 0 || n == 1 || n == 6) return info(f, old_loader);
    if (n == 3 || n == 4) return info(f, old_app);
    if (n == 10) return info(f, empty_loader);
    if (n == 1002 || n == 1004) return info(f, new_loader);
    if (n == 1006 || n == 1007) return info(f, new_app);
    if (f.type != 13 || !f.size) return false;
    const Byte ok[] = {0x54, 1};
    const Byte* p = f.data;
    switch (n) {
    case 2:
    case 1003:
    case 1005:
        if (n != 2 && (stage != 2 || flag != pending)) return false;
        greeting = n == 1003 ? 0xbb : 0xaa;
        return f.size == 1 && *p == 0x18;
    case 5: greeting = 0xbb; return backed && f.size == 1 && *p == 0xee && respond(f, ok, 1);
    case 7: return stage == 1 && flag == pending && f.size == 1 && *p == 0xee;
    case 8:
    case 1001: return f.size == 1 && *p == 0x10 && respond(f, ok, 2);
    default: break;
    }
    if (stage != 1 || flag != pending) return false;
    if (n == 9) {
        // Simulated product revision 0. The real one-use decision is spent at this point alone.
        const Byte prepare[] = {2, 0, 1, 0, 0, 0, 2, 0, 0, 0xb0, 0, 8, 0x40, 0};
        if (!powered() || !decision.consume() || f.size != sizeof(prepare) || !identical(p, prepare, sizeof(prepare)))
            return false;
    } else if (n == 11) {
        // The loader header has a fixed destination, size, version and zero padding.
        const U32 crc = crc16(image + image_bytes, image_bytes);
        const Byte header[65] = {3,         0xbe, 0xef, 0xca, 0xfe, 3, 0, 3, 0xbc, 0x50, Byte(crc >> 8),
                                 Byte(crc), 0,    1,    0,    0,    0, 2, 0, 0,    0,    1,
                                 0xf0,      0,    0,    8,    0x40, 0};
        if (f.size != sizeof(header) || !identical(p, header, sizeof(header))) return false;
    } else if (n == 1000) {
        if (f.size != 1 || *p != 5 || chunks != total || received != image_bytes || acknowledged != image_bytes ||
            !approved(image + 2 * image_bytes, release(App::v102).pin))
            return false;
    } else {
        const U32 count = image_bytes - received < chunk_bytes ? image_bytes - received : chunk_bytes;
        if (!count || f.size != count + 1 || *p != 3 || acknowledged != received ||
            !identical(p + 1, image + image_bytes + received, count))
            return false;
        for (U32 i = 0; i < count; ++i) image[2 * image_bytes + received + i] = p[i + 1];
        received += count;
        ++chunks;
    }
    return respond(f, ok, 1);
}
}}

#define XYF_BLE_MEMORY_ONLY
#include "../../native/ble_flow.ipp"
#undef XYF_BLE_MEMORY_ONLY

bool rehearse(Byte* scratch, owner::OneAttempt& decision, U32& chunks) {
    rehearsal::Peer peer = {scratch, decision, xyf::clock::ms(), {}, {}, {}, 0, 0, 0, 0, 0, 0, 0, false, false};
    const Result result = run_flow(peer, Task::install, scratch, image_bytes, release(App::v102).pin, 0);
    chunks = peer.chunks;
    return result == Result::verified && peer.requests == 1008 && peer.stage == 3 && !peer.flag && peer.compared &&
           !decision.consume() && peer.chunks == rehearsal::total && !peer.reply.size && !peer.greeting &&
           peer.now_ms() - peer.start < 5000 && rehearsal::boot::link_up();
}
}}
