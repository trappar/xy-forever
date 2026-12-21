// target/xyf_settings.hpp: the settings record (settings.json) and the confirm gate.
#include "doctest.h"
#include "xyf_settings.hpp"
#include <cstring>
#include <string>
using namespace xyf::settings;
static Record parsed(const std::string& fields,
                     const char* head = "{\"schema\":\"xy-forever.settings\",\"schema_version\":1") {
    std::string t = std::string(head) + fields + "}\n";
    if (fields == "-") t = "";
    std::string copy = t + '\0';
    Record r;
    parse(&copy[0], uint32_t(t.size()), r);
    return r;
}
TEST_CASE("record, page and gate") {
    Record r = parsed("-");                                        // no record: the product defaults
    CHECK((r.confirm == 1 && r.power_on == power_play && r.usb == usb_mtp_serial && r.workspaces == 1 && !r.newer));
    r = parsed(",\"confirm\":false");                              // a missing field: its default
    CHECK((r.confirm == 0 && r.power_on == power_play && r.usb == usb_mtp_serial && r.workspaces == 1 && !r.newer));
    r = parsed(",\"workspaces\":false");
    CHECK((r.workspaces == 0 && r.confirm == 1));
    r = parsed(",\"workspaces\":\"off\"");                          // only a boolean counts
    CHECK(r.workspaces == 1);
    r = parsed(",\"power_on\":\"always\",\"usb\":\"serial\"");
    CHECK((r.confirm == 1 && r.power_on == power_always && r.usb == usb_serial));
    r = parsed(",\"power_on\":\"wait\",\"usb\":\"serial2\"");     // only exact values count (no "wait": #21)
    CHECK((r.power_on == power_play && r.usb == usb_mtp_serial));
    CHECK((parsed(",\"usb\":\"mtp_only\"").usb == usb_mtp_only &&
           parsed(",\"usb\":\"mtp_serial\"").usb == usb_mtp_serial));
    CHECK(parsed(",\"usb\":\"MTP\"").usb == usb_mtp_serial);
    r = parsed(",\"confirm\":false,\"power_on\":\"always\"",
               "{\"schema\":\"xy-forever.settings\",\"schema_version\":2");
    CHECK((r.newer && r.confirm == 1 && r.power_on == power_play)); // a newer record: the defaults, newer set
    r = parsed(",\"power_on\":\"always\"", "{\"schema\":\"xy-forever.settings\",\"schema_version\":0");
    CHECK((!r.newer && r.power_on == power_play));                  // not a version this reads: the defaults
    r = parsed(",\"power_on\":\"always\"", "{\"schema\":\"xy-forever.config\",\"schema_version\":1");
    CHECK((!r.newer && r.power_on == power_play));                  // another record
    r = parsed(",\"power_on\":\"always");                        // broken JSON: the defaults
    CHECK(r.power_on == power_play);
    r = parsed(",\"confirm\":false,\"knob\":\"reversed\"");         // unknown fields: ignored
    CHECK(r.confirm == 0);
    r = parsed(",\"confirm\":0");                                   // only a boolean counts
    CHECK(r.confirm == 1);
    char out[256];
    Record w;
    defaults(w);
    w.confirm = 0;
    uint32_t n = format(out, sizeof(out), w);
    const char want[] =
        "{\"schema\":\"xy-forever.settings\",\"schema_version\":1,\"confirm\":false,\"power_on\":\"play\","
        "\"usb\":\"mtp_serial\",\"saver\":\"1\",\"workspaces\":true}\n";
    CHECK((n == sizeof(want) - 1 && std::memcmp(out, want, n) == 0));
    Record back;
    parse(out, n, back);
    CHECK((back.confirm == 0 && back.power_on == power_play && back.usb == usb_mtp_serial && back.workspaces == 1));
    w.workspaces = 0;
    n = format(out, sizeof(out), w);
    parse(out, n, back);
    CHECK((n && n <= max_text && back.workspaces == 0 && !back.newer));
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
    CHECK((option_counts[row_usb] == 3 && std::strcmp(option_text(row_usb, usb_mtp_serial), "MTP + serial") == 0 &&
           std::strcmp(option_text(row_usb, usb_mtp_only), "MTP") == 0 &&
           std::strcmp(option_text(row_usb, usb_serial), "serial") == 0));
    CHECK((std::strcmp(option_text(row_memory, memory_expanded - memory_standard), "4 MiB") == 0 &&
           std::strcmp(option_text(row_confirm, 1), "on") == 0 && *option_text(row_confirm, 2) == 0));
    CHECK((std::strcmp(effect(row_usb, usb_mtp_only), "files only: no web app or host tools.") == 0 &&
           !*effect(rows, 0)));
    for (uint32_t r = 0; r != rows; ++r)
        for (uint32_t v = 0; v != option_counts[r]; ++v) CHECK((*option_text(r, v) && *effect(r, v)));
    // #516: settings.set's setting and value: power_on, usb, confirm, saver, each only with a value it has.
    CHECK((usb_settings == 5 && usb_row(0, power_always) == row_power_on && usb_row(1, usb_serial) == row_usb &&
           usb_row(2, 0) == row_confirm && usb_row(3, saver_off) == row_saver && usb_row(4, 0) == row_workspaces));
    CHECK((usb_row(0, 2) == rows && usb_row(1, usb_modes) == rows && usb_row(2, 2) == rows &&
           usb_row(3, saver_modes) == rows && usb_row(4, 2) == rows && usb_row(5, 0) == rows &&
           usb_row(0xffffffffu, 0) == rows));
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
    gate_key(g, key_m4, 1, true);                                  // injected: ignored
    CHECK(g.state == pending);
    gate_key(g, key_m4, 0, false);                                 // a release: ignored
    CHECK(g.state == pending);
    gate_key(g, key_m4, 1, false);
    CHECK(g.state == yes);
    gate_key(g, key_m1, 1, false);
    CHECK(g.state == yes);          // answered: kept
    gate_open(g);
    gate_key(g, key_m1, 1, true);
    gate_key(g, key_m1, 1, false);
    CHECK(g.state == no);
    gate_clear(g);
    gate_key(g, key_m4, 1, false);
    CHECK(g.state == idle);       // nothing asked
}
