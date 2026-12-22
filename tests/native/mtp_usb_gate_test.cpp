// target/usb/mtp_usb_gate.hpp: whether the MTP USB driver may start. The start uses the boot-time
// identity() result and still scans engine_identity()'s and the driver's own spans: census words changed -> start;
// an MTP or a driver span changed -> refused; boot-time check failed -> refused.
// Model memory: one byte per device address, derived from the address; the stock image is that memory
// with no word changed, so each table's CRCs are taken from it, at the real tables' addresses and lengths.
// A change sets one 32-bit word to a different value, as the device census saw (2026-11-15).
#include "doctest.h"
#include "usb/mtp_usb_gate.hpp"
#include "spans/mtp_spans.hpp"
#include "spans/mtp_usb_spans.hpp"
#include "spans/usb_spans.hpp"
#include "platform/crc32.hpp"

namespace g = xyf::mtp_usb_gate;
namespace {
const uint32_t max_changes = 8;
uint32_t changed[max_changes];                 // word addresses that differ from the image now
uint32_t n_changed = 0;
uint8_t byte_at(uint32_t a, bool image) {
    uint8_t b = uint8_t((a * 2654435761u) >> 24);
    if (!image)
        for (uint32_t i = 0; i != n_changed; ++i)
            if ((a & ~3u) == changed[i]) b ^= 0xa5u;
    return b;
}
uint32_t crc_of(uint32_t address, uint32_t length, bool image) {
    uint32_t c = 0;
    for (uint32_t i = 0; i != length; ++i) {
        const uint8_t b = byte_at(address + i, image);
        c = xyf::crc::update(c, &b, 1);
    }
    return c;
}
uint32_t crc_now(uint32_t address, uint32_t length) { return crc_of(address, length, false); }
// A real table's addresses and lengths, with the model image's CRCs.
struct Table {
    uint32_t rows[128][3];
    g::Spans spans;
    Table(const uint32_t (*real)[3], uint32_t count) {
        REQUIRE_MESSAGE(count <= 128, "table fits");
        for (uint32_t i = 0; i != count; ++i) {
            rows[i][0] = real[i][0];
            rows[i][1] = real[i][1];
            rows[i][2] = crc_of(real[i][0], real[i][1], true);
        }
        spans.table = rows;
        spans.count = count;
    }
};
void set_changes(const uint32_t* words, uint32_t n) {
    n_changed = n;
    for (uint32_t i = 0; i != n; ++i) changed[i] = words[i];
}
const uint32_t census[] = {0x88a134acu, 0x88a134b0u, 0x88a134b8u, 0x88a137a0u, 0x88a321a4u};   // usb_spans #65, #86
}

TEST_CASE("the start gate against the span model") {
    const Table usb(xyf::usb_spans::table, xyf::usb_spans::count);
    const Table engine(xyf::mtp_spans::table, xyf::mtp_spans::count);
    const Table driver(xyf::mtp_usb_spans::table, xyf::mtp_usb_spans::count);

    // Nothing changed: start.
    set_changes(0, 0);
    REQUIRE_MESSAGE(g::passes<crc_now>(true, engine.spans, driver.spans), "clean: start");

    // The live serial service changed the census words: identity() would refuse, the MTP checks still pass, and the
    // boot-time check passed: start.
    set_changes(census, 5);
    REQUIRE_MESSAGE(!g::match<crc_now>(usb.spans), "census: usb spans differ");
    REQUIRE_MESSAGE(g::passes<crc_now>(true, engine.spans, driver.spans), "census: start");

    // An MTP span differs (with the census words too): refused.
    const uint32_t engine_word = (xyf::mtp_spans::table[40][0] + 4u) & ~3u;
    const uint32_t with_engine[] = {census[0], census[1], census[2], census[3], census[4], engine_word};
    set_changes(with_engine, 6);
    REQUIRE_MESSAGE(!g::passes<crc_now>(true, engine.spans, driver.spans), "engine: refused");

    // The driver's own span differs: refused.
    const uint32_t driver_word = xyf::mtp_usb_spans::table[0][0] + 0x10u;
    const uint32_t with_driver[] = {census[0], census[1], census[2], census[3], census[4], driver_word};
    set_changes(with_driver, 6);
    REQUIRE_MESSAGE(g::match<crc_now>(engine.spans), "driver: outside every engine span");
    REQUIRE_MESSAGE(!g::passes<crc_now>(true, engine.spans, driver.spans), "driver: refused");

    // The boot-time identity() had failed: refused, even with nothing changed now.
    set_changes(0, 0);
    REQUIRE_MESSAGE(!g::passes<crc_now>(false, engine.spans, driver.spans), "boot failed: refused");
}
