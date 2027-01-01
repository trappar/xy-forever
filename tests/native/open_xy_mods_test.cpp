// target/content/open_xy_mods.cpp: Open-XY's mods as its files say, and settings.json edited in place.
#include "content/open_xy_mods.hpp"
#include "doctest.h"
#include <cstring>
#include <memory>
#include <string>
#include <vector>
using namespace xyf::open_xy;
namespace {
struct Mods {
    std::unique_ptr<Table> t{new Table};
    Mods() { clear(*t); }
    Table* operator->() { return t.get(); }
    Table& operator*() { return *t; }
    Row& operator[](const char* id) {
        const uint32_t i = row_of(*t, id, uint32_t(std::strlen(id)), false);
        REQUIRE(i != no_row);
        return t->rows[i];
    }
    void settings(const std::string& s) { read_settings(*t, s.data(), uint32_t(s.size())); }
    std::string edit(const std::string& s, uint32_t want = e_none, uint32_t room = 40960) {
        std::string out(room, '?');
        uint32_t why = 99;
        const uint32_t n = edit_settings(*t, s.data(), uint32_t(s.size()), &out[0], room, why);
        CHECK(why == want);
        CHECK((n != 0) == (want == e_none));
        return out.substr(0, n);
    }
    std::string told(const char* id) {
        char out[problem_bytes];
        const char* p = problem(*t, uint32_t(&(*this)[id] - t->rows), unchanged(*t), out);
        return p ? p : "";
    }
};
void put32(std::string& s, uint32_t at, uint32_t v) {
    for (int i = 0; i != 4; ++i) s[at + uint32_t(i)] = char(v >> 8 * i);
}
std::string package(const std::string& manifest, uint32_t crc = 0x11223344, uint32_t version = 4) {
    std::string p(32, '\0');
    p.replace(0, 4, "XYMD");
    p += manifest + "code";
    put32(p, 4, version);
    put32(p, 8, uint32_t(p.size()));
    put32(p, 12, crc);
    put32(p, 20, 32);
    put32(p, 24, uint32_t(manifest.size()));
    return p;
}
std::string manifest(const std::string& id, const std::string& more = "", const std::string& kind = "synth") {
    return "{\"schema\":\"open-xy.module\",\"schema_version\":1,\"id\":\"" + id + "\",\"kind\":\"" + kind +
           "\",\"imports\":{\"open-xy\":\"0.5\"}" + more + "}";
}
void file(Mods& m, const std::string& id, const std::string& bytes, uint32_t size = 0) {
    const std::string name = id + ".xymod";
    REQUIRE(list_file(*m, name.c_str(), uint32_t(name.size()), size ? size : uint32_t(bytes.size())));
    uint32_t at = 0, n = 0;
    CHECK(head(m[id.c_str()], reinterpret_cast<const uint8_t*>(bytes.data()), uint32_t(bytes.size()), at, n));
}
std::string wrap(const std::string& modules, const std::string& more = "") {
    return "{\"schema\":\"open-xy.settings\",\"schema_version\":1,\"modules\":" + modules + more + "}";
}
std::string status(const std::string& rows, const char* offers = "0.6") {
    return std::string("{\"schema\":\"open-xy.status\",\"schema_version\":1,\"imports\":{\"open-xy\":\"") + offers +
           "\"},\"modules\":{" + rows + "}}";
}
const std::string first_unlimited =
    std::to_string(unlimited_from >> 16) + "." + std::to_string(unlimited_from & 0xffffu);
const char* const no_limit = first_unlimited.c_str(); // the interface
void statuses(Mods& m, const std::string& audio, const std::string& gui = "") {
    read_status(*m, 0, audio.data(), uint32_t(audio.size()));
    read_status(*m, 1, gui.data(), uint32_t(gui.size()));
    status_end(*m);
}
const char* const refused = "\"state\":\"refused\",\"reason\":";
}

TEST_CASE("the list: names, kinds, order, damaged and misnamed files") {
    Mods m;
    list_begin(*m);
    file(m, "zed", package(manifest("zed", ",\"name\":\"apple pie\",\"version\":\"1.2.0\"")));
    file(m, "bee",
         package(manifest("bee", ",\"name\":\"bee\",\"title\":\"Bumble \\\"B\\\" \xc3\xa9\",\"version\":\"0.0.0\"",
                          "sample")));
    file(m, "cat", package(manifest("dog")));
    file(m, "short", "XYMD", 4);
    file(m, "size", package(manifest("size")), 9999);
    file(m, "later", package("not json", 7, 5)); // a newer package: only the loader can say
    file(m, "text", package("{\"schema\":\"open-xy.module\""));
    CHECK(!list_file(*m, "._zed.xymod", 11, 100));
    CHECK(!list_file(*m, "notes.txt", 9, 100));
    CHECK(!list_file(*m, ".xymod", 6, 100));
    list_end(*m);
    sort(*m);
    REQUIRE(m->files == 7);
    std::string names;
    for (uint32_t i = 0; i != m->files; ++i) names += std::string(m->rows[m->order[i]].name) + "|";
    CHECK(names == "apple pie|Bumble \"B\" ?|dog|later|short|size|text|"); // no kind known: last
    CHECK(
        (std::string(m["zed"].version) == "1.2.0" && !m["bee"].version[0] && std::string(m["bee"].kind) == "sampler"));
    CHECK((m["zed"].crc == 0x11223344 && m["zed"].needs == 5));
    CHECK(m.told("cat") == "Its file has to be named dog.xymod.");
    CHECK((m.told("short") == "The file is damaged." && m.told("size") == m.told("text") &&
           m.told("text") == m.told("short")));
    CHECK((m.told("later").empty() && m["later"].crc == 7));
    list_begin(*m); // read again: a file gone leaves the list
    REQUIRE(list_file(*m, "zed.xymod", 9, 100));
    list_end(*m);
    sort(*m);
    CHECK((m->files == 1 && !m->more));
}
TEST_CASE("the list: by name whatever the kind, of one name by ID") {
    Mods m;
    const char* const mods[][3] = {{"e", "echo", "synth"},     {"d", "Delta", "extension"}, {"c", "charlie", "newer"},
                                   {"b2", "BRAVO", "synth"},   {"b1", "bravo", "player"},   {"a", "Alpha", "drum"},
                                   {"f", "foxtrot", "effect"}, {"g", "Golf", "sample"}};
    list_begin(*m);
    for (const auto& mod : mods)
        file(m, mod[0], package(manifest(mod[0], std::string(",\"name\":\"") + mod[1] + "\"", mod[2])));
    file(m, "aaa", "XYMD", 4); // damaged
    list_end(*m);
    for (const char* id : {"a", "b2", "d", "e"}) turn(m[id], true);
    sort(*m);
    const auto listed = [&](uint32_t filter) {
        show(*m, filter, true);
        std::string ids;
        for (uint32_t i = 0; i != m->shown; ++i) ids += std::string(m->rows[m->list[i]].id) + " ";
        return ids;
    };
    CHECK(listed(filter_all) == "a b1 b2 c d e f g aaa ");
    CHECK(listed(filter_on) == "a b2 d e ");
    CHECK(listed(filter_off) == "b1 c f g aaa ");
    CHECK(listed(filter_kinds) == "b2 e ");
}
TEST_CASE("the list: more files than it shows") {
    Mods m;
    list_begin(*m);
    for (uint32_t i = 0; i != max_files + 3; ++i) {
        const std::string name = "m" + std::to_string(i) + ".xymod";
        list_file(*m, name.c_str(), uint32_t(name.size()), 100);
    }
    list_end(*m);
    sort(*m);
    CHECK((m->files == max_files && m->more));
    uint32_t in_order = 1;
    for (uint32_t i = 1; i != m->files; ++i)
        in_order += std::strcmp(m->rows[m->order[i - 1]].name, m->rows[m->order[i]].name) < 0;
    CHECK(in_order == max_files);
}
TEST_CASE("2,000 mods: listed in order, switched and saved") {
    Mods m;
    list_begin(*m);
    for (uint32_t i = 0; i != 2000; ++i) { // by name the other way round, the kinds in turn
        const std::string id = "mod" + std::to_string(i), name = std::to_string(9999 - i);
        file(m, id, package(manifest(id, ",\"name\":\"" + name + "\"", i % 2 ? "effect" : "synth")));
    }
    list_end(*m);
    sort(*m);
    REQUIRE((m->files == 2000 && !m->more));
    for (uint32_t i = 0; i != 2000; ++i)
        CHECK(std::string(m->rows[m->order[i]].id) == "mod" + std::to_string(1999 - i)); // whatever the kind
    for (uint32_t i = 0; i != 2000; ++i) turn(m->rows[m->order[i]], true);
    static char out[switches_bytes];
    CHECK(switches(*m, out) == sw_many);
    const auto marks = [&](uint32_t n) {
        for (uint32_t i = 0; i != n; ++i) m->rows[i].marked = 7;
    };
    marks(70);
    CHECK(switches(*m, out) == sw_many); // the files to delete alone fit
    marks(200);
    CHECK(switches(*m, out) == sw_bad); // not even those
    for (uint32_t i = 0; i != 200; ++i) unmark(m->rows[i]);
    statuses(m, status("", no_limit), status("", no_limit));
    const std::string text = m.edit("", e_none, 200000);
    saved(*m);
    Mods again;
    again.settings(text);
    CHECK((count_on(*m) == 2000 && again->count == 2000 && on(again["mod0"]) && on(again["mod1999"])));
}
TEST_CASE("the manifest past the first piece") {
    Mods m;
    std::string p = package(manifest("far"));
    list_file(*m, "far.xymod", 9, uint32_t(p.size()));
    uint32_t at = 0, n = 0;
    CHECK(!head(m["far"], reinterpret_cast<const uint8_t*>(p.data()), 40, at, n));
    CHECK((at == 32 && n == p.size() - 36));
    manifest(m["far"], p.data() + at, n);
    CHECK((m["far"].problem == p_none && std::string(m["far"].kind) == "synth"));
}

TEST_CASE("settings: a change keeps everything else byte for byte") {
    const std::string text =
        "{\n  \"note\": [1, {\"x\": null}],\n  \"schema\": \"open-xy.settings\", \"schema_version\": 1,\n"
        "  \"modules\": {\n    \"ape\": { \"enabled\" : true , \"gain\": 1.50e1 },\n    \"bat\": {\"later\": \"\\u00e9\"}\n  },\n"
        "  \"options\": {\"heap\": 4}\n}\n";
    Mods m;
    m.settings(text);
    CHECK((m->settings == s_ok && on(m["ape"]) && row_of(*m, "bat", 3, false) == no_row));
    for (const char* id : {"bat", "cow", "dog"}) row_of(*m, id, 3, true);
    CHECK(!unsaved(*m));
    CHECK(m.edit(text) == text); // nothing changed
    turn(m["ape"], false);
    turn(m["bat"], true);
    turn(m["cow"], true);
    turn(m["dog"], true);
    CHECK(unsaved(*m));
    std::string want = text;
    want.replace(want.find("true"), 4, "false");
    want.replace(want.find("{\"later\""), 1, "{\"enabled\": true, ");
    want.insert(want.find("\n  },\n  \"options\""),
                ",\n  \"cow\": {\"enabled\": true},\n  \"dog\": {\"enabled\": true}");
    const std::string out = m.edit(text);
    CHECK(out == want);
    turn(m["dog"], false); // turned while it was written: still to save
    saved(*m);
    CHECK((edited(m["dog"]) && !edited(m["cow"]) && !edited(m["ape"])));
    m.settings(out);       // read again: the unsaved change stays
    CHECK((edited(m["dog"]) && !on(m["dog"]) && on(m["cow"]) && on(m["bat"]) && !on(m["ape"])));
    put_back(*m, true);
    CHECK(!on(m["dog"]));
    put_back(*m, false);
    CHECK(on(m["dog"]));
}
TEST_CASE("settings: missing, damaged, newer, unreadable") {
    const std::string one =
        "{\n \"schema\": \"open-xy.settings\",\n \"schema_version\": 1,\n \"modules\": {\n  \"ape\": {\"enabled\": true}},\n \"options\": {}\n}\n";
    for (const std::string& text :
         {std::string(), std::string("{"), std::string("[]"), wrap("[]"), wrap("{}", ",\"options\":3"), wrap("{},"),
          wrap("{\"a\":{\"enabled\":true}}") + "x",
          std::string("{\"schema\":\"open-xy.settings\",\"modules\":{\"a\":{\"enabled\":true}}}"),
          std::string("{\"schema\":\"other\",\"schema_version\":1,\"modules\":{\"a\":{\"enabled\":true}}}")}) {
        CAPTURE(text);
        Mods m;
        row_of(*m, "ape", 3, true);
        m.settings(text);
        CHECK(m->settings == (text.empty() ? s_ok : s_damaged));
        CHECK(!unsaved(*m));
        turn(m["ape"], true);
        CHECK(m.edit(text) == one); // starts afresh
        saved(*m);
        CHECK(m->settings == s_ok);
    }
    Mods m;
    const std::string newer =
        "{\"schema\":\"open-xy.settings\",\"schema_version\":2,\"modules\":{\"ape\":{\"enabled\":true}}}";
    m.settings(newer);
    CHECK((m->settings == s_newer && fixed(*m) && on(m["ape"])));
    turn(m["ape"], false);
    m.edit(newer, e_newer);
    m.settings(newer);
    CHECK((on(m["ape"]) && !unsaved(*m)));
    settings_unread(*m);
    CHECK((fixed(*m) && !unsaved(*m)));
    Mods bare; // no modules, no options
    row_of(*bare, "ape", 3, true);
    turn(bare["ape"], true);
    CHECK(
        bare.edit("{\"schema\":\"open-xy.settings\",\"schema_version\":1 }") ==
        "{\"schema\":\"open-xy.settings\",\"schema_version\":1,\n \"modules\": {\n  \"ape\": {\"enabled\": true}},\n \"options\": {} }");
}
TEST_CASE("settings: Open-XY's limits stop only turning on") {
    std::string many;
    for (int i = 0; i != 256; ++i) many += (i ? ",\"m" : "\"m") + std::to_string(i) + "\":{\"enabled\":true}";
    Mods m;
    m.settings(wrap("{" + many + "}"));
    row_of(*m, "one", 3, true);
    turn(m["one"], true);
    m.edit(wrap("{" + many + "}"), e_too_many);
    turn(m["m7"], false); // one off, one on: 256 again
    m.edit(wrap("{" + many + "}"));
    std::string values = "[0";
    for (int i = 0; i != 2100; ++i) values += ",0";
    const std::string big[] = {
        wrap("{\"ape\":{\"enabled\":true}}", ",\"options\":{\"v\":" + values + "]}"),
        wrap("{\"ape\":{\"enabled\":true}}", ",\"options\":{\"v\":\"" + std::string(33000, 'x') + "\"}"),
        wrap("{\"ape\":{\"enabled\":true}}",
             ",\"options\":{\"v\":" + std::string(16, '[') + std::string(16, ']') + "}")};
    for (const std::string& text : big) {
        Mods n;
        n.settings(text);
        REQUIRE((n->settings == s_ok && on(n["ape"])));
        row_of(*n, "one", 3, true);
        turn(n["one"], true);
        n.edit(text, e_too_many);
        put_back(*n, true);
        turn(n["ape"], false);
        n.edit(text);
    }
    // An Open-XY that offers unlimited_from on both processors has no limit but the nesting
    for (const char* offers : {no_limit, "1.99", "2.0", "1.8", "1.7", "1.6", "0.9", "1", ""}) {
        CAPTURE(offers);
        const std::string last = offers;
        const uint32_t want = last == no_limit || last == "1.99" || last == "2.0" ? e_none : e_too_many;
        for (const std::string& text : {wrap("{" + many + "}"), big[0], big[1], big[2]}) {
            Mods n;
            n.settings(text);
            row_of(*n, "one", 3, true);
            turn(n["one"], true);
            statuses(n, status("", no_limit));
            n.edit(text, e_too_many); // the other processor hasn't said
            statuses(n, status("", no_limit), status("", offers));
            n.edit(text, &text == &big[2] || text == big[2] ? uint32_t(e_too_many) : want, 80000);
        }
    }
    // Whether the one that started last loads none, by settings.json as it is
    for (const std::string& text : {wrap("{" + many + ",\"one\":{\"enabled\":true}}"), big[0], big[1]}) {
        Mods n;
        n.settings(text);
        CHECK(!too_many(*n)); // none has started
        statuses(n, status("", no_limit), status("", no_limit));
        CHECK(!too_many(*n));
        statuses(n, status("", no_limit), status("", "1.8"));
        CHECK(too_many(*n));
        n.settings(wrap("{" + many + "}"));
        CHECK(!too_many(*n));
    }
    Mods less; // and as it is once a mod is turned off
    const std::string past = wrap("{" + many + ",\"one\":{\"enabled\":true}}");
    less.settings(past);
    statuses(less, status("", "1.6"));
    turn(less["one"], false);
    less.edit(past);
    CHECK(too_many(*less));
    saved(*less);
    CHECK(!too_many(*less));
    // Entries that only say off count against the limits too: they go when there is no room for them, and only then
    const std::string kept = "\"dust\":{\"enabled\":false,\"level\":3}";
    std::string offs, few = "\"m0\":{\"enabled\":false}, " + kept + ",\n\"m1\":{\"enabled\":false}";
    for (int i = 0; i != 1000; ++i) offs += "\"m" + std::to_string(i) + "\": {\"enabled\": false},\n ";
    for (const char* offers : {"1.0", no_limit}) {
        CAPTURE(offers);
        const bool any = !std::strcmp(offers, no_limit);
        for (const std::string& text :
             {wrap("{" + offs + kept + "}"), wrap("{" + kept + ", " + offs + kept + "}"),
              wrap("{" + offs + "\"ape\":{\"enabled\":true}}"), wrap("{" + offs + "\"m1000\":{\"enabled\":false}}")}) {
            Mods n;
            n.settings(text);
            statuses(n, status("", offers), status("", offers));
            CHECK(too_many(*n) == !any);
            row_of(*n, "one", 3, true);
            turn(n["one"], true);
            const std::string out = n.edit(text, e_none, 80000);
            CHECK((out.find("\"m7\"") != std::string::npos) == any);
            CHECK((out.find(kept) != std::string::npos) == (text.find(kept) != std::string::npos));
            saved(*n);
            CHECK(!too_many(*n));
            Mods again;
            again.settings(out);
            CHECK((again->settings == s_ok && on(again["one"])));
            CHECK((row_of(*again, "ape", 3, false) != no_row) == (text.find("ape") != std::string::npos));
            turn(n["one"], false); // the last one on, off again: no entry left for it either
            const std::string none = n.edit(out, e_none, 80000);
            again.settings(none);
            CHECK((again->settings == s_ok && !on(again["one"])));
        }
        Mods n;
        n.settings(wrap("{" + few + "}"));
        statuses(n, status("", offers), status("", offers));
        row_of(*n, "one", 3, true);
        turn(n["one"], true);
        CHECK(n.edit(wrap("{" + few + "}")).find(few) != std::string::npos);
        // a mod turned off now goes the same way, but for what else its entry holds
        const std::string text =
            wrap("{\"cat\":{\"enabled\":true},\"eel\":{\"enabled\":true,\"level\":3}," + offs + kept + "}");
        n.settings(text);
        turn(n["cat"], false);
        turn(n["eel"], false);
        const std::string out = n.edit(text, e_none, 80000);
        CHECK((out.find("\"cat\"") != std::string::npos) == any);
        CHECK(out.find("\"eel\":{\"enabled\":false,\"level\":3}") != std::string::npos);
        CHECK(settings_whole(out.data(), uint32_t(out.size())));
    }
    Mods full; // no room for the text
    row_of(*full, "one", 3, true);
    turn(full["one"], true);
    full.edit("", e_room, 60);
}
TEST_CASE("JSON: what is not JSON is damaged") {
    for (const char* bad : {"{\"a\":01}", "{\"a\":1.}", "{\"a\":+1}", "{\"a\":tru}", "{\"a\":\"\\x\"}",
                            "{\"a\":\"\\u12g4\"}", "{\"a\":1,}", "{\"a\" 1}", "{\"a\":[1 2]}", "{\"a\":[1,]}",
                            "{\"a\":\"\n\"}", "{\"a\":}", "{,}", "{\"a\":[}", "{\"a\":"}) {
        CAPTURE(bad);
        Mods m;
        m.settings(wrap("{}", std::string(",\"options\":") + bad));
        CHECK(m->settings == s_damaged);
    }
    Mods m;
    m.settings(wrap("{}", ",\"options\":{\"a\":[-0.5E+3,[],{},true,false,null,\"\\\\\\\"\\/\\b\\u00Ff\"]}"));
    CHECK(m->settings == s_ok);
    m.settings(wrap("{}", ",\"options\":" + std::string(5000, '[')));
    CHECK(m->settings == s_damaged);
}

TEST_CASE("the last start: what was on, why a mod did not load") {
    Mods m;
    for (const char* id : {"ape", "bat", "cow"})
        file(m, id, package(manifest(id, std::string(",\"name\":\"") + char(id[0] - 32) + (id + 1) + "\"")));
    list_end(*m);
    const std::string all = wrap("{\"ape\":{\"enabled\":true},\"bat\":{\"enabled\":true}}");
    m.settings(all);
    statuses(m, "");
    CHECK((!m->has_status && !unchanged(*m) && !was(m["ape"]) && m.told("ape").empty()));
    const std::string crc = ",\"crc32\":\"11223344\"", none = ",\"crc32\":\"00000000\"",
                      other = ",\"crc32\":\"99999999\"";
    const auto row = [](const char* id, const std::string& rest) {
        return "\"" + std::string(id) + "\":{" + rest + "}";
    };
    const std::string fine = row("bat", "\"state\":\"active\",\"reason\":0" + crc) + "," +
                             row("cow", "\"state\":\"off\",\"reason\":22" + none);
    const auto last = [&](const std::string& rest, const char* offers = "0.6") {
        statuses(m, status(row("ape", rest) + "," + fine, offers));
        return m.told("ape");
    };
    CHECK(last("\"state\":\"active\",\"reason\":0" + crc).empty());
    CHECK((was(m["ape"]) && was(m["bat"]) && !was(m["cow"]) && unchanged(*m)));
    CHECK(last(refused + std::string("17") + crc) == "There was no memory left for it.");
    CHECK(last(refused + std::string("17") + other).empty()); // another file then
    CHECK(last(refused + std::string("3") + none).empty());   // damaged then, a good file now
    CHECK(last(refused + std::string("1") + none).empty());   // no file then, one now
    CHECK(last(refused + std::string("3") + crc) == "The file is damaged.");
    CHECK(last(refused + std::string("7") + crc) == "It was made for an older Open-XY.");
    CHECK(last(refused + std::string("7") + crc, "0.4") == "It needs a newer Open-XY.");
    CHECK(last(refused + std::string("7") + crc, "x") == "It was made for another version of Open-XY.");
    CHECK(last("\"state\":\"off\",\"reason\":25" + none) == "Open-XY started without mods.");
    CHECK(last("\"state\":\"off\",\"reason\":26" + none) == "Open-XY had no number for it.");
    CHECK(last(refused + std::string("99") + crc) == "It didn't load.");
    CHECK(last(refused + std::string("29,\"why\":\"conflict:bat\"") + crc) == "It can't run together with Bat.");
    CHECK(last(refused + std::string("29,\"why\":\"conflict:gone\"") + crc) == "It can't run together with gone.");
    turn(m["cow"], true); // the other mods changed since: no word on what depends on them
    CHECK(last(refused + std::string("29,\"why\":\"conflict:bat\"") + crc).empty());
    CHECK(last(refused + std::string("10") + crc) == "Open-XY can't load this kind of mod.");
    turn(m["cow"], false);
    turn(m["ape"], false);
    CHECK(last(refused + std::string("10") + crc).empty()); // off: nothing to say
    turn(m["ape"], true);
    // the other processor's own reason says more than "the other refused it"
    statuses(m, status(row("ape", refused + std::string("23") + crc) + "," + fine),
             status(row("ape", refused + std::string("30") + crc) + "," + fine));
    CHECK(m.told("ape") == "It doesn't fit this Open-XY build.");
    // skipped after a crash: state.json says which file
    CHECK(last("\"state\":\"skipped\",\"reason\":24" + none) == "It was skipped after a crash.");
    REQUIRE(wants_state(*m));
    const std::string state =
        "{\"schema\":\"open-xy.state\",\"schema_version\":1,\"skipped\":{\"ape\":{\"crc32\":\"99999999\"}}}";
    read_state(*m, state.data(), uint32_t(state.size()));
    CHECK((m.told("ape").empty() && !wants_state(*m)));
    statuses(m, "", status(row("cow", "\"state\":\"active\",\"reason\":0" + crc))); // the GUI's alone
    CHECK((was(m["cow"]) && !was(m["ape"])));
}

TEST_CASE("the records that keep every mod off") {
    const auto starts = [](const std::string& s) { return starts_held(s.data(), uint32_t(s.size())); };
    const auto crashes = [](const std::string& s) { return crashes_held(s.data(), uint32_t(s.size())); };
    const auto starting = [](const char* rest) { return std::string("{\"schema\":\"open-xy.starting\"") + rest + "}"; };
    CHECK(starts(starting(",\"schema_version\":1,\"attempts\":2")) == held_starts);
    CHECK(!starts(starting(",\"schema_version\":1,\"attempts\":1")));
    CHECK(!starts(starting(",\"schema_version\":2")));
    for (const char* rest :
         {"", ",\"schema_version\":1", ",\"schema_version\":1,\"attempts\":3", ",\"schema_version\":0"})
        CHECK(starts(starting(rest)) == held_marker); // a record it can't use
    CHECK((starts("") == held_marker && starts("{") && starts("{\"schema\":\"other\",\"schema_version\":2}")));
    const auto crash = [](const char* rest) {
        return std::string("{\"schema\":\"open-xy.crash\",\"schema_version\":") + rest + "}";
    };
    CHECK((crashes(crash("1,\"unattributed_in_a_row\":2")) == held_crashes &&
           crashes(crash("1,\"unattributed_in_a_row\":3"))));
    for (const char* rest :
         {"1,\"unattributed_in_a_row\":1", "1", "1,\"unattributed_in_a_row\":\"2\"", "2,\"unattributed_in_a_row\":2"})
        CHECK(!crashes(crash(rest)));
    CHECK((!crashes("") && !crashes("{")));
    Mods m;
    file(m, "ape", package(manifest("ape")));
    CHECK(!m->held);
    m->held = held_crashes;
    CHECK(m.told("ape").empty());
    turn(m["ape"], true);
    CHECK(m.told("ape") == "Open-XY crashed twice, so your mods are paused.");
    for (Held why : {held_marker, held_starts}) { // not known to be crashes
        m->held = why;
        CHECK((m.told("ape") == held_line(*m) && !std::strstr(held_line(*m), "crash")));
    }
}

TEST_CASE("the switches not made yet, as text and back") {
    Mods m;
    for (const char* id : {"ape", "bat", "cow"}) file(m, id, package(manifest(id)));
    list_end(*m);
    const std::string now = wrap("{\"ape\":{\"enabled\":true},\"bat\":{\"enabled\":true},\"gone\":{\"enabled\":true}}");
    m.settings(now);
    static char out[switches_bytes];
    const auto text = [&] { return switches(*m, out) == sw_fit ? std::string(out) : std::string("none fits"); };
    CHECK(text() == "");
    switch_mods(*m, "-ape,+cow,+bat,-gone,+never,,x,+", true); // bat is on; gone and never have no file
    CHECK((!on(m["ape"]) && on(m["cow"]) && on(m["bat"])));
    CHECK(text() == "-ape,+cow");
    m.settings(now); // read again: they stay
    CHECK(text() == "-ape,+cow");
    m.settings(wrap("{\"bat\":{\"enabled\":true}}")); // a computer turned ape off: no switch any more
    CHECK(text() == "+cow");
    turn(m["cow"], false);
    CHECK((text() == "" && !unsaved(*m)));
    switch_mods(*m, "+ape", true);
    m.settings(wrap("{}", ",\"schema_version\":2")); // damaged: starts afresh, the switch stays
    file(m, "a,b", package(manifest("a,b")));
    list_end(*m);
    if (row_of(*m, "a,b", 3, false) != no_row) {
        turn(m["a,b"], true);
        CHECK(text() == "none fits");
        turn(m["a,b"], false);
    }
    put_back(*m, false);
    CHECK(text() == "");
}

TEST_CASE("the first part of a status file too long to be read whole") {
    const std::string row = "\"reason\":5,\"state\":\"refused\"", ape = "\"ape\":{" + row + "}",
                      bat = "\"bat\":{" + row + "}";
    const std::string whole = status(ape + "," + bat, no_limit);
    for (uint32_t n = 0; n <= whole.size(); ++n) {
        Mods m;
        read_status(*m, 0, whole.data(), n, true);
        const size_t mods = whole.find("\"modules\":{") + 11;
        CHECK((m->offers[0] == unlimited_from) == (n >= mods));
        CHECK(m->count == (n >= mods) * ((n >= whole.find(ape) + ape.size()) + (n >= whole.find(bat) + bat.size())));
    }
}

TEST_CASE("the files to delete, as text and back, and what the settings then hold") {
    Mods m;
    for (const char* id : {"ape", "bat", "cow"}) file(m, id, package(manifest(id)));
    list_end(*m);
    const std::string now = wrap("{\"ape\": {\"enabled\" : true, \"x\":[1.50]}, \"bat\":{\"enabled\":true}}",
                                 ",\"options\":{\"ape\": {\"a\":1.0}}");
    m.settings(now);
    static char out[switches_bytes];
    const auto text = [&] { return switches(*m, out) == sw_fit ? std::string(out) : std::string("none fits"); };
    const auto sent = [&] {
        static char as[switches_bytes];
        const std::string have = text();
        return std::string(as, wire(have.data(), uint32_t(have.size()), as));
    };
    m["ape"].print = 0x0badcafe;
    m["cow"].print = 0xffffffff;
    turn(m["cow"], true); // a switch that waits
    mark(m["ape"]);
    mark(m["cow"]);
    CHECK(text() == "!50badcafeape,!4ffffffffcow");
    CHECK(sent() == "-ape,!+ape,-cow,!+cow");
    m.settings(now); // read again: they stay
    CHECK(text() == "!50badcafeape,!4ffffffffcow");
    // settings.json: ape off, its options and everything else byte for byte; cow never turned on
    std::string want = now;
    want.replace(want.find(" : true"), 7, " : false");
    CHECK(m.edit(now) == want);
    saved(*m);
    CHECK(!unsaved(*m));
    m["ape"].mark |= m_failed;
    CHECK(text() == "!70badcafeape,!4ffffffffcow"); // ape was on, and is again when it is kept
    Mods n; // as the next start reads it, ape off by now
    for (const char* id : {"ape", "bat", "cow"}) file(n, id, package(manifest(id)));
    n.settings(want);
    switch_mods(*n, "!70badcafeape,!4ffffffffcow,!4123bat,!40badcafgbat,!80badcafebat,!40badcafe,!40badcafenever",
                true);
    CHECK((n["ape"].marked == 0x0badcafe && n["cow"].marked == 0xffffffff && on(n["cow"]) && !gone(n["bat"])));
    CHECK((on(n["ape"]) && !stays(n["ape"]) && n["ape"].mark == (m_was | m_failed) && !n["cow"].mark));
    unmark(n["ape"]);
    CHECK(edited(n["ape"]));
    file_gone(m["ape"]);
    CHECK(text() == "!4ffffffffcow");
    // a computer turned it off meanwhile: off when it is kept
    m["bat"].print = 1;
    mark(m["bat"]);
    m.settings(wrap("{\"bat\":{\"enabled\":false}}"));
    CHECK(text() == "!000000001bat,!4ffffffffcow");
    // a computer can mark none, and its switch keeps the file
    switch_mods(*n, "!00badcafebat,-ape", false);
    CHECK((!gone(n["ape"]) && !gone(n["bat"]) && gone(n["cow"])));
    // a newer Open-XY's settings: nothing waits
    n.settings("{\"schema\":\"open-xy.settings\",\"schema_version\":2,\"modules\":{}}");
    CHECK(!gone(n["cow"]));
}

TEST_CASE("another file in a mod's place loses the mark") {
    const uint8_t data[] = "XYMD some bytes";
    const uint32_t print = print_of(7, 900, data, 15);
    for (const uint32_t other : {print_of(8, 900, data, 15), print_of(7, 901, data, 15), print_of(7, 900, data, 14),
                                 print_of(7, 900, data + 1, 14), print_of(900, 7, data, 15)})
        CHECK(other != print);
    CHECK((print && print_of(7, 900, data, 15) == print));
    Mods m;
    for (const char* id : {"ape", "bat", "cow"}) file(m, id, package(manifest(id)));
    list_end(*m);
    m["ape"].print = print;
    mark(m["ape"]);
    m["bat"].marked = print; // its file not looked at yet
    CHECK(!drop_marks(*m));
    m["ape"].print = print + 1;
    CHECK(drop_marks(*m));
    CHECK((!gone(m["ape"]) && gone(m["bat"])));
    list_begin(*m); // cow is left
    REQUIRE(list_file(*m, "cow.xymod", 9, 100));
    list_end(*m);
    CHECK(!gone(m["bat"]));
}

TEST_CASE("state.json after a test build: as it was, with the numbers of the mods it did not have") {
    const auto back = [](const std::string& test, const std::string& own, uint32_t room = 40960) {
        std::string out(room, '?');
        return out.substr(
            0, own_state(test.data(), uint32_t(test.size()), own.data(), uint32_t(own.size()), &out[0], room));
    };
    const auto state = [](const std::string& rest, const char* version = "1") {
        return std::string("{\"schema\": \"open-xy.state\", \"schema_version\": ") + version + rest + "}\n";
    };
    const auto numbers = [&](const std::string& entries) { return state(", \"numbers\": {" + entries + "}"); };
    // what a later loader may add stays as it is: in the file, in an entry, and an entry of another form
    const std::string held = "\n  \"ape\": {\"engine\": 20, \"page\": 40, \"x\": [1.50]},\n  \"cat\": {\"bank\": [90]}";
    const std::string rest =
        "\n},\n\"skipped\": {\"ape\": {\"crc32\": \"00000001\", \"reason\": \"crashed\"}}, \"new\": {\"a\": 1.50}";
    const std::string own = state(",\n\"numbers\": {" + held + rest);
    const auto with = [&](const std::string& added) { return state(",\n\"numbers\": {" + held + added + rest); };
    const std::string bat = "\"bat\": {\"engine\": 22, \"page\": 41, \"y\": {\"z\": \"}\"}}";
    // the test moved ape and cat, dropped nothing, skipped one: only bat is new
    const std::string moved = "\"ape\": {\"engine\": 21, \"page\": 42}, \"cat\": {\"bank\": [91]}";
    const std::string test =
        state(", \"numbers\": {" + moved + ", " + bat + "}, \"skipped\": {\"bat\": 1}, \"other\": 2");
    CHECK(back(test, own) == with(", " + bat));
    CHECK(back(test, with(", " + bat)) == ""); // again, after a cut: nothing to add
    CHECK(back(numbers(bat), own) == with(", " + bat)); // the test lacks what was there: it stays
    CHECK(back(numbers(moved), own) == "");
    // a number that one of the owner's holds: the mod is left for the loader to number anew
    for (const char* taken :
         {"{\"engine\": 20, \"page\": 41}", "{\"effect\": 20, \"page\": 41}", "{\"engine\": 22, \"page\": 40}",
          "{\"player\": 7, \"page\": 40}", "{\"engine\": 90, \"page\": 41}", "{\"player\": 90, \"page\": 41}",
          "{\"engine\": 22, \"page\": 90}", "{\"bank\": [20]}", "[40]"})
        CHECK(back(numbers("\"bat\": " + std::string(taken)), own) == "");
    const std::string player = "\"eel\": {\"player\": 20, \"page\": 43}"; // players are numbered apart
    CHECK(back(numbers("\"bat\": {\"engine\": 20, \"page\": 41}, " + player), own) == with(", " + player));
    CHECK(back(numbers(player), numbers("\"fox\": {\"player\": 20, \"page\": 50}")) == "");
    const std::string shape = "\"gnu\": \"later\""; // of another form, no number in it
    CHECK(back(numbers(shape), own) == with(", " + shape));
    // none there before it: only the numbers
    const std::string fresh =
        "{\"schema\": \"open-xy.state\", \"schema_version\": 1, \"numbers\": {" + bat + "}, \"skipped\": {}}\n";
    CHECK(back(state(", \"numbers\": {" + bat + "}, \"skipped\": {\"bat\": 1}, \"other\": 2"), "") == fresh);
    CHECK(back(numbers(bat), numbers("")) == numbers(bat));
    CHECK(back(numbers(bat), state("")) == numbers(bat));
    // the file from before stays: either is no record this version reads, or the two are too much for Open-XY
    for (const std::string& bad : {std::string(), std::string("{"), state(", \"numbers\": {" + bat + "}", "2"),
                                   state(""), state(", \"numbers\": [1]")})
        CHECK(back(bad, own) == "");
    for (const std::string& kept : {std::string("{"), state("", "2"), state(", \"numbers\": [1]")})
        CHECK(back(test, kept) == "");
    CHECK(back(test, own, uint32_t(own.size())) == "");
    std::string many;
    for (int k = 0; k != 255; ++k) many += (k ? ", \"m" : "\"m") + std::to_string(k) + "\": \"\"";
    CHECK(back(numbers("\"n\": \"\""), numbers(many)) == numbers(many + ", \"n\": \"\""));
    CHECK(back(numbers("\"n\": \"\", \"o\": \"\""), numbers(many)) == ""); // more mods than Open-XY reads
    CHECK(back(numbers(bat), numbers("\"m\": \"" + std::string(max_settings - 100, 'x') + "\"")) == "");
}

namespace {
std::string about_of(const std::string& text, uint32_t room = about_bytes) {
    std::string out(room + 1, '?');
    about(text.data(), uint32_t(text.size()), &out[0], room);
    CHECK(out[room] == '?');
    return out.c_str();
}
}
TEST_CASE("a description: what the font has, one space between words, never past its room") {
    const auto of = [](const std::string& v) { return about_of(manifest("halo", ",\"description\":" + v)); };
    CHECK(of("\"A warm pad.\"") == "A warm pad.");
    CHECK(about_of(manifest("halo")) == "");
    for (const char* none : {"\"\"", "\" \\n \"", "null", "7", "{\"a\":\"b\"}", "[\"b\"]"}) CHECK(of(none) == "");
    CHECK(of("\"  Two\\n\\tlines \\u0041\\/\\\"b\\\"\\\\ \"") == "Two lines A/\"b\"\\");
    CHECK(of("\"m\\u00b2 \xe2\x80\x93 caf\xc3\xa9 \\ud83d\\ude00 \x7f\xfe\xff\\u007f\\u0000end\"") == "m caf end");
    CHECK(of("\"" + std::string(9000, 'x') + "\"") == std::string(about_bytes - 1, 'x'));
    CHECK(about_of(manifest("halo", ",\"description\":\"abcdef\""), 4) == "abc");
    // cut anywhere, or not a manifest: nothing
    const std::string whole = manifest("halo", ",\"description\":\"a\\u0041b\"");
    for (size_t n = 0; n != whole.size(); ++n) CHECK(about_of(whole.substr(0, n)) == "");
    CHECK(about_of("{\"description\":\"x\"}") == "");
}
