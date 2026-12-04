// target/xyf_settings.hpp: the settings record (settings.txt) and the confirm gate.
#include "doctest.h"
#include "xyf_settings.hpp"
#include <cstring>
using namespace xyf::settings;
static Record parsed(const char* t) {
    Record r;
    parse(t, uint32_t(std::strlen(t)), r);
    return r;
}
TEST_CASE("record, page and gate") {
    Record r = parsed("");                                         // no record: the product defaults
    CHECK((r.confirm == 1 && r.power_on == power_play && r.usb == usb_mtp_serial && !r.newer));
    r = parsed("format=1\nconfirm=0\n");                           // #21: a record before power_on / usb: defaults
    CHECK((r.confirm == 0 && r.power_on == power_play && r.usb == usb_mtp_serial && !r.newer));
    r = parsed("format=1\npower_on=always\nusb=serial\n");
    CHECK((r.confirm == 1 && r.power_on == power_always && r.usb == usb_serial));
    r = parsed("power_on=wait\nusb=serial2\n");                    // only exact values count (no "wait": #21)
    CHECK((r.power_on == power_play && r.usb == usb_mtp_serial));
    CHECK((parsed("usb=mtp_only\n").usb == usb_mtp_only && parsed("usb=mtp_serial\n").usb == usb_mtp_serial));
    CHECK(parsed("format=1\nusb=mtp\n").usb == usb_mtp_serial);     // written before MTP alone: the composite
    CHECK((parsed("usb=MTP\n").usb == usb_mtp_serial && parsed("usb=mtp_only2\n").usb == usb_mtp_serial));
    r = parsed("format=2\nconfirm=0\npower_on=always\n");          // a newer record: the defaults, newer set
    CHECK((r.newer && r.confirm == 1 && r.power_on == power_play));
    r = parsed("format=12\n");
    CHECK(r.newer);
    r = parsed("format=0\npower_on=always\n");                     // not a version this reads: the defaults
    CHECK((!r.newer && r.power_on == power_play));
    r = parsed("format=x\npower_on=always\n");
    CHECK((!r.newer && r.power_on == power_play));
    r = parsed("format=9999999999\n");
    CHECK(!r.newer);             // too long for a version: broken
    r = parsed("format=1\npower_on=always\n\xff\xfe=\x01garbage");
    CHECK(r.power_on == power_always);
    r = parsed("format=1\nconfirm=0\nknob=reversed\n");             // a record with the old knob= loads
    CHECK(r.confirm == 0);
    r = parsed("confirm=00\n");                                     // only exact values count
    CHECK(r.confirm == 1);
    r = parsed("other=1\nconfirm=0");                              // unknown keys, no final LF
    CHECK(r.confirm == 0);
    char out[96];
    Record w;
    defaults(w);
    w.confirm = 0;
    uint32_t n = format(out, sizeof(out), w);
    CHECK((n == 56 && std::memcmp(out, "format=1\nconfirm=0\npower_on=play\nusb=mtp_serial\nsaver=1\n", n) == 0));
    Record back;
    parse(out, n, back);
    CHECK((back.confirm == 0 && back.power_on == power_play && back.usb == usb_mtp_serial));   // round trip
    for (uint32_t p = 0; p != 2; ++p)
        for (uint32_t u = 0; u != usb_modes; ++u) {
            w.power_on = p;
            w.usb = u;
            n = format(out, sizeof(out), w);
            parse(out, n, back);
            CHECK((n && n <= max_text && back.power_on == p && back.usb == u && !back.newer));
        }
    CHECK(format(out, 10, w) == 0);                                  // does not fit
    // #187: the option lists, in value order (an option's index is the value it sets), each with its line.
    CHECK((std::strcmp(option_text(row_power_on, power_play), "play held") == 0 &&
           std::strcmp(power_on_text(power_always), "always") == 0));
    CHECK((option_counts[row_usb] == 3 && std::strcmp(option_text(row_usb, usb_mtp_serial), "mtp + serial") == 0 &&
           std::strcmp(option_text(row_usb, usb_mtp_only), "mtp") == 0 &&
           std::strcmp(option_text(row_usb, usb_serial), "serial") == 0));
    CHECK((std::strcmp(option_text(row_memory, memory_expanded - memory_standard), "4 MiB") == 0 &&
           std::strcmp(option_text(row_confirm, 1), "on") == 0 && *option_text(row_confirm, 2) == 0));
    CHECK((std::strcmp(effect(row_usb, usb_mtp_only), "files only: no web app or host tools.") == 0 &&
           !*effect(rows, 0)));
    for (uint32_t r = 0; r != rows; ++r)
        for (uint32_t v = 0; v != option_counts[r]; ++v) CHECK((*option_text(r, v) && *effect(r, v)));
    // The sections: every setting once, then About's facts.
    uint32_t seen = 0, all = 0;
    for (uint32_t s = 0; s != sections; ++s) {
        CHECK(section_rows(s) != 0);
        for (uint32_t i = 0; i != section_rows(s); ++i) {
            seen |= 1u << section_row(s, i);
            all += 1;
        }
    }
    CHECK((all == infos && seen == (1u << infos) - 1 && section_row(section_about, 0) == info_version &&
           std::strcmp(row_names[row_confirm], "ask before control") == 0));
    CHECK(std::strcmp(memory_text(memory_standard, false), "2 MiB") == 0);
    CHECK(std::strcmp(memory_text(memory_expanded, false), "4 MiB (experimental)") == 0);
    CHECK(std::strcmp(memory_text(memory_expanded, true), "4 MiB (experimental): applied when you boot") == 0);
    CHECK(std::strcmp(memory_text(memory_standard, true), "2 MiB: applied when you boot") == 0);
    CHECK(std::strcmp(memory_text(memory_unavailable, false), "Not available") == 0);   // short: the page's 2x text
    CHECK(std::strcmp(memory_text(memory_reading, false), "Checking...") == 0);
    Gate g;
    gate_clear(g);
    CHECK(g.state == idle);
    gate_open(g);
    gate_key(g, key_play, 1, true);                                  // injected: ignored
    CHECK(g.state == pending);
    gate_key(g, key_play, 0, false);                                 // a release: ignored
    CHECK(g.state == pending);
    gate_key(g, key_play, 1, false);
    CHECK(g.state == yes);
    gate_key(g, key_stop, 1, false);
    CHECK(g.state == yes);          // answered: kept
    gate_open(g);
    gate_key(g, key_stop, 1, true);
    gate_key(g, key_stop, 1, false);
    CHECK(g.state == no);
    gate_clear(g);
    gate_key(g, key_play, 1, false);
    CHECK(g.state == idle);       // nothing asked
}
