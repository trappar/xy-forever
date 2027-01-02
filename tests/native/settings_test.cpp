// target/records/settings.hpp: the settings record (settings.json) and the confirm gate.
#include "doctest.h"
#include "records/settings.hpp"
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
    Record r = parsed("-"); // an empty file: unreadable (a missing one: defaults(), below)
    CHECK((r.confirm == 1 && r.power_on == power_play && r.usb == usb_mtp_serial && r.workspaces == 1 && !r.newer));
    r = parsed(",\"confirm\":false");                              // a missing field: its default
    CHECK((r.confirm == 0 && r.power_on == power_play && r.usb == usb_mtp_serial && r.workspaces == 1 && !r.newer));
    r = parsed(",\"workspaces\":false");
    CHECK((r.workspaces == 0 && r.confirm == 0)); // no confirm: off
    CHECK(parsed(",\"confirm\":true").confirm == 1);
    r = parsed(",\"workspaces\":\"off\"");                          // only a boolean counts
    CHECK(r.workspaces == 1);
    r = parsed(",\"power_on\":\"always\",\"usb\":\"serial\"");
    CHECK((r.confirm == 0 && r.power_on == power_always && r.usb == usb_serial));
    r = parsed(",\"power_on\":\"wait\",\"usb\":\"serial2\"");     // only exact values count (no "wait")
    CHECK((r.power_on == power_play && r.usb == usb_mtp_serial));
    CHECK((parsed(",\"usb\":\"mtp_only\"").usb == usb_mtp_only &&
           parsed(",\"usb\":\"mtp_serial\"").usb == usb_mtp_serial));
    CHECK(parsed(",\"usb\":\"MTP\"").usb == usb_mtp_serial);
    r = parsed(",\"confirm\":false,\"power_on\":\"always\"",
               "{\"schema\":\"xy-forever.settings\",\"schema_version\":2");
    CHECK(
        (r.newer && r.confirm == 1 && r.power_on == power_play)); // a newer record: the defaults but asking, newer set
    r = parsed(",\"power_on\":\"always\"", "{\"schema\":\"xy-forever.settings\",\"schema_version\":0");
    CHECK((!r.newer && r.power_on == power_play)); // not a version this reads: the defaults
    r = parsed(",\"power_on\":\"always\"", "{\"schema\":\"xy-forever.config\",\"schema_version\":1");
    CHECK((!r.newer && r.power_on == power_play)); // another record
    r = parsed(",\"power_on\":\"always"); // broken JSON: the defaults
    CHECK((r.power_on == power_play && r.confirm == 1)); // and asking
    r = parsed(",\"confirm\":false,\"knob\":\"reversed\""); // unknown fields: ignored
    CHECK(r.confirm == 0);
    r = parsed(",\"confirm\":0"); // only a boolean counts
    CHECK(r.confirm == 0);
    char out[256];
    Record w;
    defaults(w); // no settings.json
    CHECK(w.confirm == 0);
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
    CHECK(format(out, 10, w) == 0); // does not fit
    // the option lists, in value order (an option's index is the value it sets), each with its help text.
    CHECK((std::strcmp(option_text(row_power_on, power_play), "play held") == 0 &&
           std::strcmp(power_on_text(power_always), "always") == 0));
    CHECK((option_counts[row_usb] == 3 && std::strcmp(option_text(row_usb, usb_mtp_serial), "MTP + serial") == 0 &&
           std::strcmp(option_text(row_usb, usb_mtp_only), "MTP") == 0 &&
           std::strcmp(option_text(row_usb, usb_serial), "serial") == 0));
    CHECK((std::strcmp(option_text(row_confirm, 1), "on") == 0 && *option_text(row_confirm, 2) == 0));
    CHECK((std::strcmp(effect(row_usb, usb_mtp_only), "A computer can only copy files.") == 0 &&
           !*effect(row_usb, usb_modes) && !*effect(page_rows, 0)));
    for (uint32_t r = 0; r != rows; ++r)
        for (uint32_t v = 0; v != option_counts[r]; ++v) CHECK((*option_text(r, v) && *effect(r, v)));
    for (uint32_t r = rows; r != page_rows; ++r) CHECK(*effect(r, ~0u)); // Device's rows
    // settings.set's setting and value: power_on, usb, confirm, saver, each only with a value it has.
    CHECK((usb_settings == 5 && usb_row(0, power_always) == row_power_on && usb_row(1, usb_serial) == row_usb &&
           usb_row(2, 0) == row_confirm && usb_row(3, saver_off) == row_saver && usb_row(4, 0) == row_workspaces));
    CHECK((usb_row(0, 2) == rows && usb_row(1, usb_modes) == rows && usb_row(2, 2) == rows &&
           usb_row(3, saver_modes) == rows && usb_row(4, 2) == rows && usb_row(5, 0) == rows &&
           usb_row(0xffffffffu, 0) == rows));
    CHECK((page_rows == 9 && row_bluetooth == rows && std::strcmp(row_names[row_confirm], "ask before control") == 0 &&
           std::strcmp(row_names[row_uninstall], "uninstall") == 0));
}

namespace {
// The menu's key poll (key_ui_keys.ipp read_keys) over a queue of presses: each comes with the first poll after it was made.
struct Asked {
    Gate g;
    uint32_t now;
    bool sending;
    void poll(uint32_t ms, uint32_t key = 0) { // at ms, bringing a press made since the last poll
        now = ms;
        const bool settled = gate_settled(g, sending, now);
        if (key) gate_key(g, key, 1, false);
        if (settled) gate_ask(g);
    }
    void open(uint32_t ms) { // the question comes, its picture is sent at once and takes 15 ms
        gate_open(g);
        gate_sent(g, ms);
        sending = true;
        poll(ms + 5);
        sending = false;
        poll(ms + 15); // its end
    }
};
} // namespace

TEST_CASE("settings: the question's answer is a real press of m4 or m1") {
    Gate g = {idle, 0};
    gate_sent(g, 0);
    CHECK((g.state == idle && !gate_settled(g, false, 1000))); // nothing asked
    gate_open(g);
    gate_ask(g);
    CHECK(g.state == unseen);
    g.state = pending;
    gate_key(g, key_m4, 1, true); // injected: ignored
    gate_key(g, key_m4, 0, false); // a release: ignored
    gate_key(g, 7, 1, false); // another key
    CHECK(g.state == pending);
    gate_key(g, key_m4, 1, false);
    CHECK(g.state == yes);
    gate_key(g, key_m1, 1, false);
    CHECK(g.state == yes); // answered: kept
    gate_clear(g);
    gate_key(g, key_m4, 1, false);
    CHECK(g.state == idle);
}

TEST_CASE("settings: a press made before the question was on the display for 400 ms never answers it") {
    for (uint32_t key : {key_m4, key_m1})
        for (uint32_t from : {1000u, 0xffffff00u}) { // (also as the clock wraps)
            const Answer answer = key == key_m4 ? yes : no;
            Asked a = {{idle, 0}, 0, false};
            a.open(from);
            const uint32_t end = from + 15;
            a.poll(end + 1, key); // made before the picture, delivered after it
            a.poll(end + 399, key); // at 399 ms
            CHECK(a.g.state == settling);
            a.poll(end + 402, key); // since the poll at 399: it may be from before
            CHECK(a.g.state == pending);
            a.poll(end + 410); // and none of them was kept
            CHECK(a.g.state == pending);
            a.poll(end + 420, key); // after it
            CHECK(a.g.state == answer);
            // B away in its work from right after the end: what waited in the queue is old
            a.open(from + 5000);
            a.poll(from + 9000, key);
            CHECK(a.g.state == pending);
            a.poll(from + 9005, key);
            CHECK(a.g.state == answer);
            a.open(from + 10000); // the next question starts over
            a.poll(from + 10020, key);
            CHECK(a.g.state == settling);
        }
}

TEST_CASE("settings: a question can be answered however late its picture gets out") {
    Asked a = {{idle, 0}, 0, false};
    gate_open(a.g);
    for (uint32_t ms = 0; ms != 5000; ms += 5) a.poll(ms, key_m4); // refused transfers: not sent
    CHECK(a.g.state == unseen);
    gate_sent(a.g, 5000);
    a.sending = true;
    for (uint32_t ms = 5000; ms != 8000; ms += 5) a.poll(ms, key_m4); // a slow one
    CHECK(a.g.state == sending);
    gate_sent(a.g,
              8000); // its picture moves: the next one starts as the first has ended, and one always runs at a poll
    for (uint32_t ms = 8000; ms != 8400; ms += 5) {
        gate_sent(a.g, ms);
        a.poll(ms, key_m4);
        REQUIRE(a.g.state == settling);
    }
    a.poll(8400);
    a.poll(8405, key_m4);
    CHECK(a.g.state == yes);
}
