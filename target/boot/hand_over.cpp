#include "boot/hand_over.hpp"
#include "boot/cold.hpp"
#include "platform/hw.hpp"
#include "platform/clock.hpp"
#include "platform/cold_heap.hpp"
#include "platform/crc32.hpp"
#include "spans/span_check.hpp"
#include "spans/usb_spans.hpp"
#include "link/storage_server.hpp"
#include "menu/usb_menu_install.hpp"
#include "../../native/ldr.hpp"
#if !defined(XYF_SIM)
extern "C" {
extern const unsigned char xyf_hand_over_stub[] __asm__("xyf_hand_over_stub");
extern const unsigned char xyf_hand_over_stub_end[] __asm__("xyf_hand_over_stub_end");
void xyf_hand_over_enter() __asm__("xyf_hand_over_enter");
}
#endif
namespace xy_forever { namespace hand_over {
namespace {
volatile U32& word(U32 address) { return *XYF_PTR(volatile U32*, address); }
const U32 soon_units = 39062u; // 100 ms
volatile U32 was_handed XYF_DATA = 0, will_hand XYF_DATA = 0, refused_before XYF_DATA = 0;
const U32 provider_list = 0x8803f6b8u; // {0, begin, end, capacity} (storage_server.cpp mount)
U32 units() { return xyf::clock::cycles_div1024(); }
#if defined(XYF_SIM) // no stock code to check, and no descriptor of its own
const cold::Descriptor own = {cold::descriptor_magic, 1, 0, cold::warm_level, 0, 0, 0};
const U32 own_words = 4;
bool loader_ok() { return true; }
#else
const cold::Descriptor& own = xy_forever_cold_descriptor;
const U32 own_words = sizeof(own) / 4;
// The stock code under the ROM loader, as cold.cpp checked it at this start: the load callback and what it calls.
bool loader_ok() {
    return xyf::spans::crc_at(0x88a346a6u, 0x176) == own.loader_crc32 &&
           xyf::spans::crc_at(0x8803d000u, 0x2a) == own.cache_crc32 &&
           xyf::spans::crc_at(0x0803e0c0u, 0x82) == own.l1_copy_crc32;
}
#endif
void save() { xyf::hw::cache_lines(record_at, sizeof(Record), false); }
}
Record& record() { return *XYF_PTR(Record*, record_at); }

void arrive(U32 role) {
    Record& r = record();
    const bool known = r.magic == record_magic;
    // (a restart zeroes the counter and takes over a second)
    was_handed =
        known && r.state == st_jumped && units() - ((r.jump_low >> 10) | (r.jump_high << 22)) < soon_units ? 1u : 0u;
    refused_before = known && r.state == st_refused ? r.reason : 0u;
    const U32 count = was_handed ? r.count + 1 : 0u, test = was_handed ? r.fault : 0u;
    for (U32 i = 0; i != sizeof(Record) / 4; ++i) word(record_at + 4 * i) = 0;
    r.magic = record_magic;
    r.state = was_handed ? st_taken : st_none;
    r.count = count;
    r.role = role;
    r.fault = test;
    save();
    // The providers the start before registered point into its module. The list is emptied, as storage_server.cpp's mount
    // expects it; its 16 bytes of the stock heap stay taken, once per hand-over.
    if (was_handed && role == 0)
        for (U32 i = 0; i != 4; ++i) word(provider_list + 4 * i) = 0;
}
bool arrived() { return was_handed != 0; }
const char* told() {
    if (was_handed) return "started without a restart";
    if (!refused_before) return nullptr;
    static char text[] XYF_DATA = "restarted after the install, reason 00";
    for (U32 i = 0; i != 2; ++i)
        text[sizeof(text) - 3 + i] = char('0' + (i ? refused_before % 10u : refused_before / 10u));
    return text;
}
bool refuse(U32 reason) {
    Record& r = record();
    r.state = st_refused;
    r.reason = reason;
    save();
    XYF_SIM_LOG("hand-over: refused, reason %u", reason);
    return false;
}

U32 ready() {
    if (!loader_ok()) return r_loader;
    // The stock heap's arena goes on past image_at; its end never goes down.
    cold_heap::Snapshot heap;
    cold_heap::Result result;
    return cold_heap::guard(heap, result) && !fault(record().role ? f_b_heap : f_a_heap) ? fine : r_heap;
}
bool own_image(const unsigned char* image, U32 bytes) {
    static const xyf_core::Range ranges[] = {{entry_at, entry_at + 8}, {module_at, module_end}};
    const xyf_core::Policy policy = {ranges, 2, 0, 0};
    xyf_core::Summary summary;
    if (bytes > image_most || xyf_core::inspect(image, bytes, policy, summary) != xyf_core::Error::ok ||
        summary.entry != entry_at)
        return false;
    const U32 *const words = reinterpret_cast<const U32*>(image), *const ours = reinterpret_cast<const U32*>(&own);
    bool same = false;
    for (U32 at = 0; at + sizeof(own) / 4 <= bytes / 4; ++at) {
        if (words[at] != ours[0] || words[at + 1] != ours[1]) continue;
        for (U32 i = 2; i != own_words; ++i)
            if (words[at + i] != ours[i]) return false;
        same = true;
    }
    return same;
}
bool place(const unsigned char* from, U32 bytes, U32 crc) {
    const volatile U32* words = reinterpret_cast<const volatile U32*>(from);
    for (U32 i = 0; i != (bytes + 3) / 4; ++i) word(image_at + 4 * i) = words[i];
    xyf::hw::cache_lines(image_at, bytes, true); // the check reads what the loader will
    return xyf::crc::update_volatile(0, XYF_PTR(const volatile unsigned char*, image_at), bytes) == crc &&
           !(fault(f_b_copy) && record().role);
}
U32 load_next(unsigned char* to, U32& bytes, U32& crc) {
    if (const U32 reason = ready()) return reason;
    if (storage_server::engine_identity()) return r_stock;
    U32 reason = usb_service::next_image(to, image_most, bytes, crc);
    if (!reason && (!own_image(to, bytes) || fault(f_a_image))) reason = r_image;
    // Whatever it found: back to the user area, or the next start of storage reads a boot partition.
    bool user = false;
    for (U32 tries = 0; tries != 8 && !user; ++tries) user = usb_service::user_area();
    if (!user || fault(f_a_user_area)) return r_user_area;
    return reason ? reason : place(to, bytes, crc) ? fine : r_copy;
}

void decide() { will_hand = 1; }
bool decided() { return will_hand != 0; }

#if !defined(XYF_SIM) // the simulator's: host/sim/runtime.cpp
void go() {
    const U32 bytes = U32(xyf_hand_over_stub_end - xyf_hand_over_stub);
    for (U32 i = 0; i < bytes; i += 4)
        word(stub_at + i) = *reinterpret_cast<const volatile U32*>(xyf_hand_over_stub + i);
    xyf::hw::cache_lines(stub_at, bytes, false);
    for (U32 a = stub_at; a < stub_at + bytes; a += 32) XYF_IFLUSH(a);
    XYF_SSYNC();
    XYF_CSYNC();
    xyf_hand_over_enter();
}
#endif

// The stock code as usb_menu's identity() checks it, but for the five words of its spans #65 and #86 that a USB start
// writes: the stock serial's three, the running flag (88a137a0) and timer 7's open handle (88a321a4), all 0 in the image.
static U32 crc_without(U32 at, U32 bytes) {
    static const U32 words[] = {0x88a134acu, 0x88a134b0u, 0x88a134b8u, 0x88a137a0u, 0x88a321a4u};
    static const unsigned char zero[4] = {0, 0, 0, 0};
    const U32 end = at + bytes;
    U32 crc = 0;
    for (const U32 w : words) {
        if (w < at || w + 4 > end) continue;
        crc = xyf::crc::update_volatile(crc, XYF_PTR(const volatile unsigned char*, at), w - at);
        crc = xyf::crc::update_volatile(crc, zero, 4);
        at = w + 4;
    }
    return xyf::crc::update_volatile(crc, XYF_PTR(const volatile unsigned char*, at), end - at);
}
U32 identity() {
    U32 n = 0;
    for (const auto& span : xyf::usb_spans::table) {
        ++n;
        if (crc_without(span.address(), span.bytes()) != span.crc) return n;
    }
    return 0;
}
bool timer_ok() {
    if (fault(f_b_timer)) return false;
#if !defined(XYF_SIM)
    if (*XYF_PTR(volatile unsigned char*, 0x118039dcu) != 1u)
        return true; // closed: the start opens it, as at every boot
    const U32 ticks = word(0x118039e0u), t = units();
    while (units() - t < soon_units / 5)
        if (word(0x118039e0u) - ticks >= 2u) return true;
    return false;
#else
    return true;
#endif
}
}}
