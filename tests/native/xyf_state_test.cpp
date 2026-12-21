// target/records/state.hpp: A/B state slots (power-safe boot state without rename).
#include "doctest.h"
#include "records/state.hpp"
#include <string.h>
using namespace xyf;

// parse_slot and consider parse in place: each gets its own copy.
static bool parsed(const char* text, uint32_t n, state::Slot& slot) {
    char copy[600];
    memcpy(copy, text, n);
    return state::parse_slot(copy, n, slot);
}
static void weigh(state::Choice& c, state::Source source, const char* text, uint32_t n) {
    char copy[600];
    memcpy(copy, text, n);
    state::consider(c, source, copy, n);
}
TEST_CASE("A/B state slots") {
    store::State s = {};
    strcpy(s.default_id, "opxy-121");
    strcpy(s.once, "granular");
    char a[512], b[512];
    const uint32_t na = state::write_slot(s, 7, a, sizeof(a));
    static const char want[] = "{\"schema\":\"xy-forever.state\",\"schema_version\":1,\"default\":\"opxy-121\","
                               "\"once\":\"granular\",\"seq\":7,\"crc32\":\"";
    REQUIRE((na && !strncmp(a, want, sizeof(want) - 1) && a[na - 1] == '\n' && a[na - 2] == '}'));
    state::Slot slot;
    REQUIRE((parsed(a, na, slot) && slot.seq == 7 && !strcmp(slot.state.default_id, "opxy-121") &&
             !strcmp(slot.state.once, "granular")));
    for (uint32_t i = 0; i + 1 < na; ++i) {      // the LF after the record is JSON whitespace
        a[i] ^= 1;
        REQUIRE(!parsed(a, na, slot));
        a[i] ^= 1;
    }  // any other flip breaks it
    REQUIRE(!parsed(a, na - 3, slot));                                                       // truncated (power loss)
    strcpy(s.default_id, "opxy-125");
    s.once[0] = 0;
    const uint32_t nb = state::write_slot(s, 8, b, sizeof(b));
    state::Choice c = {};
    weigh(c, state::source_a, a, na);
    weigh(c, state::source_b, b, nb);
    REQUIRE((c.source == state::source_b && c.seq == 8 && !strcmp(c.state.default_id, "opxy-125")));
    state::Source target;
    uint32_t seq;
    state::next_write(c, target, seq);
    REQUIRE((target == state::source_a && seq == 9));
    // b torn mid-write: a still wins; next write replaces b.
    state::Choice d = {};
    weigh(d, state::source_a, a, na);
    weigh(d, state::source_b, b, nb - 5);
    REQUIRE((d.source == state::source_a && !strcmp(d.state.default_id, "opxy-121")));
    state::next_write(d, target, seq);
    REQUIRE((target == state::source_b && seq == 8));
    // No slots: the next write goes to a with seq 1.
    state::Choice e = {};
    weigh(e, state::source_a, "default=legacy\n", 15);     // not a slot
    REQUIRE(e.source == state::source_none);
    state::next_write(e, target, seq);
    REQUIRE((target == state::source_a && seq == 1));
    store::State empty = {};
    const uint32_t ne = state::write_slot(empty, 3, b, sizeof(b));
    REQUIRE((ne && parsed(b, ne, slot) && slot.seq == 3 && !slot.state.default_id[0]));
    REQUIRE(state::write_slot(s, 1, b, 20) == 0);
    // A bad id or a wrong CRC refuses the slot.
    char bad[] =
        "{\"schema\":\"xy-forever.state\",\"schema_version\":1,\"default\":\"Bad\",\"seq\":1,\"crc32\":\"00000000\"}";
    REQUIRE(!parsed(bad, uint32_t(strlen(bad)), slot));
}
