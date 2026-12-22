// target/link/storage_server_a_stage.ipp: the production A quarantine seam, with independently addressed stock request
// fields: count, queue and body stay distinct. State/admission and storage effects are covered by
// test_a_install_stage's full simulator.
#include "doctest.h"
#include "platform/hw.hpp"
#include <stdint.h>
#include <map>

namespace {
using U32 = uintptr_t;
std::map<U32, U32> fields;
U32& word(U32 address) { return fields[address]; }
U32 byte(U32 address) { return fields[address]; }
namespace xyf {
namespace clock {
U32 ms() { return 1; }
}
namespace usbp {
enum { s_ok = 0, s_bad_request = 1, s_busy = 2 };
U32 get32(const uint8_t* p) { return U32(p[0]) | U32(p[1]) << 8 | U32(p[2]) << 16 | U32(p[3]) << 24; }
}
}
namespace usbp = xyf::usbp;   // the stand-in (::xyf holds the hardware layer)
namespace xy_forever { namespace a_install_stage {
enum { handle = 0x41535447, magic = 0x31534941, version = 1, header_bytes = 32, begin = 0, digest = 3, preflight = 5 };
unsigned applied = 0;
struct State {
    U32 active, admitted;
    bool expired(U32) { return false; }
    void clear() { active = admitted = 0; }
    U32 apply(const uint8_t*, U32, uint8_t*, U32, U32, U32& value) {
        ++applied;
        value = 1;
        return 0;
    }
};
}}
namespace file_engine {
enum : uint32_t { query_class = 7, list_page = 0x80000000u, list_bytes = 1024 };
}
namespace file_client {
enum { piece_max = 4096 };
}
namespace peer_services {
bool boot_request(U32, U32, U32, U32) { return false; }
}
namespace file_boot {
uint8_t staging[512];
const U32 staging_bytes = sizeof(staging);
void discard_prepared() { FAIL("discarded"); } // preflight must not discard the normal lease
}
enum { write_class = 0x11907710, sector_class = 9, error_busy = 16, entry_read = 1 };
bool window_open = false;
U32 engine = entry_read;
bool boot_selected() { return false; }
bool held_files() { return false; }
U32 flushed = 0; // the stock cache flush of a reply body
template<U32 address, typename R, typename... Args> R stock(Args... args) {
    if (address != 0x889f4f10u) FAIL("a stock call");
    const U32 values[] = {U32(args)...};
    flushed = values[1];
    return R();
}
struct Stock121PeerSession {
    unsigned replies = 0;
    U32 result = 0, error = 0;
    void reply(U32, U32 r, U32 e) {
        ++replies;
        result = r;
        error = e;
    }
};
#define XYF_A_STAGE 1
#define __attribute__(x) // The firmware's ELF data section has no role in this host-only seam test.
#include "link/storage_server_a_stage.ipp"
#undef __attribute__
}  // namespace

TEST_CASE("stock request layout and malformed quarantine") {
    const U32 request = 0x1000;
    const uint8_t body[32] = {0x41, 0x49, 0x53, 0x31, 1, 0, 0, 0, 5};
    auto frame = [&](U32 queue, U32 count, U32 length, U32 pointer) {
        fields.clear();
        word(request) = write_class;
        word(request + 5) = 0x2b;
        word(request + 8) = ais::handle;
        word(request + 0xc) = queue;
        word(request + 0x18) = count;
        word(request + 0x1c) = 0;
        word(request + 0x20) = pointer;
        word(request + 0x24) = length;
        a_stage.clear();
        ais::applied = 0;
    };
    // A real unlinked stock request has zero queue linkage and a separate count.
    // A nonzero next-link must likewise never be interpreted as the write count.
    for (U32 queue : {U32(0), U32(0x12345678)}) {
        frame(queue, sizeof(body), sizeof(body), reinterpret_cast<U32>(body));
        Stock121PeerSession s;
        REQUIRE(stage_query(request, s));
        REQUIRE((s.replies == 1 && s.result == 0 && s.error == 1 && ais::applied == 1));
    }
    // Queue linkage matching the body cannot rescue a wrong count, length or pointer.
    for (auto shape : {0, 1, 2, 3, 4}) {
        frame(32,
              shape == 0 ? 0 :
              shape == 1 ? 31 :
                           32,
              shape == 2 ? 31 :
              shape == 3 ? 4097 :
                           32,
              shape == 4 ? 0 : reinterpret_cast<U32>(body));
        a_stage.active = 1;
        Stock121PeerSession s;
        REQUIRE(stage_query(request, s));
        REQUIRE((s.replies == 1 && s.result == usbp::s_bad_request));
        REQUIRE((!a_stage.active && !ais::applied));
    }
    // An inactive sentinel in the wrong operation stays quarantined before any FD dispatch.
    frame(0, 32, 32, reinterpret_cast<U32>(body));
    word(request + 5) = 0x15;
    Stock121PeerSession s;
    REQUIRE(stage_query(request, s));
    REQUIRE((s.replies == 1 && s.result == U32(0xffffffff) && s.error == error_busy));
    REQUIRE(!ais::applied);
}
// B's master waits for a body of the size it asked for, a refusal included: the stock entry's, or a page's.
TEST_CASE("a refused readdir answers with the body its request waits for") {
    const U32 request = 0x1000;
    for (bool page : {false, true}) {
        fields.clear();
        word(request) = sector_class;
        word(request + 5) = 0x2f;
        word(request + 0x18) = page ? U32(file_engine::list_page) : 0;
        Stock121PeerSession s;
        storage_busy_reply(request, s);
        const U32 bytes = page ? 1024 : 0x10c;
        REQUIRE((s.replies == 1 && s.result == U32(0xffffffff) && s.error == error_busy));
        REQUIRE((word(request + 0x24) == bytes && flushed == bytes && sizeof(zero_body) >= bytes));
    }
}
