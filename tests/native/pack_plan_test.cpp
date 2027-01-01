// target/content/pack_plan.hpp: the pack steps a boot plans, then every input over a small device run through a
// model of the steps and planned again (nothing left).
#include "doctest.h"
#include "platform/decimal.hpp"
#include "content/pack_plan.hpp"
#include <stdio.h>
#include <string.h>
#include <string>
namespace xp = xyf::packs;
namespace {
void put(xp::Actual& a, uint8_t kind, const char* id, const char* source = "", uint8_t runs = 1) {
    xp::Pack& p = a.packs[a.count++];
    p.kind = kind;
    p.runs_official = runs;
    snprintf(p.id, sizeof(p.id), "%s", id);
    snprintf(p.source, sizeof(p.source), "%s", source);
}
std::string text(const xp::Plan& p, const xp::Actual& a) {
    std::string out;
    for (uint32_t i = 0; i != p.count; ++i) {
        char label[xp::label_bytes];
        xp::label(p.steps[i], a, label);
        out += (out.empty() ? "" : "; ") + std::string(label) + (p.steps[i].link ? " (link)" : "");
    }
    return out;
}
// The saved lists as text, a choice of packs saved.
xp::Choice choice;
xp::Index by_name;
const xp::Choice& saved(const std::string& on, const std::string& deleted, const std::string& off = "") {
    const std::string t = "packs=" + on + "\ndeleted=" + deleted + "\noff=" + off + "\n";
    REQUIRE(xp::inputs_ok(t.c_str(), uint32_t(t.size())));
    REQUIRE(xp::take_inputs(choice, t.c_str(), uint32_t(t.size()), false));
    return choice;
}
void plan(const xp::Choice& c, const xp::Actual& a, xp::Plan& p, uint32_t firmware = 0) {
    xp::index_packs(by_name, a);
    xp::plan(c, by_name, a, p, firmware);
}
std::string planned(const char* on, const char* deleted, const xp::Actual& a, const char* off = "") {
    xp::Plan p;
    plan(saved(on, deleted, off), a, p);
    return text(p, a);
}
std::string lists(const xp::Choice& c) {
    char out[4096];
    return std::string(out, xp::inputs_text(c, out, sizeof(out)));
}
// The device as the steps change it.
void run(const xp::Plan& p, xp::Actual& a) {
    xp::Actual next = {};
    bool gone[xp::max_packs] = {};
    for (uint32_t i = 0; i != p.count; ++i) {
        const xp::Step& s = p.steps[i];
        xp::Pack& k = a.packs[s.pack];
        if (s.op == xp::op_delete) gone[s.pack] = true;
        if (s.op == xp::op_link) k.kind = xp::k_enabled;
        if (s.op == xp::op_unlink) k.kind = xp::k_retained;
        if (s.op == xp::op_take) k.kind = xp::k_enabled; // our records now
        if (s.op == xp::op_import) { // the archive becomes its folder, its .tfw deleted
            gone[s.pack] = true;
            put(next, s.link ? xp::k_enabled : xp::k_retained, "imported", k.id);
        }
    }
    for (uint32_t i = 0; i != a.count; ++i)
        if (!gone[i]) put(next, a.packs[i].kind, a.packs[i].id, a.packs[i].source, a.packs[i].runs_official);
    a = next;
}
} // namespace

TEST_CASE("a saved pack name fits a row and keeps spaces and dots only before its end") {
    const std::string longest(64, 'x');
    CHECK(xp::name_ok(longest.data(), 63));
    CHECK_FALSE(xp::name_ok(longest.c_str(), 64));
    CHECK_FALSE(xp::name_ok("", 0));
    CHECK(xp::name_ok("a b.tfw", 7));
    for (char c : {' ', '.', '/', '\\', ':', ',', '"', char(0x7f), char(0x80)}) {
        const char name[] = {'a', c, 'b'};
        CHECK_FALSE(xp::name_ok(name, 2));
        CHECK(xp::name_ok(name, 3) == (c == ' ' || c == '.'));
    }
}

TEST_CASE("pack plan: each input's steps, in order") {
    xp::Actual a = {};
    put(a, xp::k_archive, "snaps.tfw");
    put(a, xp::k_retained, "dc", "dc.tfw");
    put(a, xp::k_enabled, "kick", "kick.tfw");
    put(a, xp::k_firmware, "opxy_firmware_1_2_5.tfw");
    CHECK(planned("", "", a) == "Turning off kick");
    CHECK(planned("kick", "", a) == "");
    CHECK(planned("kick,snaps.tfw", "", a) == "Importing a sound pack (link)");
    CHECK(planned("kick,dc.tfw", "", a) == "Turning on dc");                    // named by its .tfw
    CHECK(planned("kick,dc", "dc", a) == "Deleting dc; Freeing space");
    CHECK(planned("", "snaps.tfw,kick.tfw", a) == "Removing a sound pack; Deleting kick; Freeing space");
    CHECK(planned("opxy_firmware_1_2_5.tfw", "opxy_firmware_1_2_5.tfw", a) == "Turning off kick"); // never a pack
}

TEST_CASE("pack plan: teenage engineering's packs in content/dlc: on until turned off, then taken over") {
    xp::Actual a = {};
    put(a, xp::k_foreign, "dc");
    put(a, xp::k_enabled, "kick", "kick.tfw");
    CHECK(planned("kick", "", a) == "");                                        // not in packs=: still on
    CHECK(planned("", "", a) == "Turning off kick");                            // saved lists never name it
    CHECK(planned("kick", "", a, "dc") == "Taking over dc; Turning off dc");    // turned off: ours first
    CHECK(planned("kick,dc", "", a, "dc") == "Taking over dc; Turning off dc"); // off= decides for such a pack
    CHECK(planned("kick", "dc", a, "dc") == "Deleting dc; Freeing space");      // deleted as it is, no take-over
    CHECK(planned("kick", "dc", a) == "Deleting dc; Freeing space");
    CHECK(planned("kick", "", a, "kick") == "");                                // off= is for such packs alone
}

TEST_CASE("pack plan: unknown compatibility is unavailable, plain packs are not ours") {
    xp::Actual a = {};
    put(a, xp::k_retained, "old", "", 0);
    CHECK(planned("old", "", a) == "");
    CHECK(planned("", "old", a) == "Deleting old; Freeing space");
}

TEST_CASE("pack plan: a .tfw left after its import is no step (the menu removes it), nothing imported twice") {
    xp::Actual a = {};
    put(a, xp::k_archive, "snaps.tfw");
    put(a, xp::k_enabled, "snaps", "snaps.tfw");
    CHECK(planned("snaps.tfw", "", a) == "");
    CHECK(planned("", "", a) == "Turning off snaps");
    CHECK(planned("", "snaps.tfw", a) == "Removing a sound pack; Deleting snaps; Freeing space"); // a delete asked for
    // the pack marked for deletion, then its .tfw put in the inbox again and turned on: the new copy replaces it
    CHECK(planned("snaps,snaps.tfw", "snaps", a) == "Deleting snaps; Freeing space; Importing a sound pack (link)");
}

TEST_CASE("pack plan: one pack, one row: a .tfw of a pack on the device is a duplicate") {
    xp::Actual a = {};
    put(a, xp::k_archive, "dc.tfw"); // dc, read
    put(a, xp::k_archive, "snaps copy.tfw"); // snaps, read
    put(a, xp::k_archive, "fresh.tfw"); // fresh, read
    put(a, xp::k_archive, "again.tfw"); // fresh, read
    put(a, xp::k_archive, "unread.tfw"); // not read yet
    put(a, xp::k_archive, "kick.tfw"); // not read yet, imported
    put(a, xp::k_retained, "snaps", "snaps.tfw");
    put(a, xp::k_foreign, "dc");
    put(a, xp::k_enabled, "kick", "kick.tfw");
    const char* folders[] = {"dc", "snaps", "fresh", "fresh", "", "", "snaps", "dc", "kick"};
    const bool expected[] = {true, true, false, true, false, true, false, false, false};
    uint16_t same[9];
    xp::duplicates(a, folders, 0, by_name, same);
    for (uint32_t i = 0; i != a.count; ++i) CHECK_MESSAGE((same[i] != a.count) == expected[i], a.packs[i].id);
    // a pack marked for deletion does not count: a new copy of it stays (and the pack's own .tfw too)
    bool gone[9] = {false, false, false, false, false, false, true, false, true};
    xp::duplicates(a, folders, gone, by_name, same);
    CHECK(same[1] == a.count);
    CHECK(same[5] == a.count);
    CHECK(same[0] == 7); // content/dlc's dc
}

TEST_CASE("pack plan: a .tfw's identity is the ciphertext SHA-256 its header declares") {
    uint8_t head[xp::identity_head] = {};
    const uint8_t outer[] = {0xba, 0xbe, 0xca, 0xfe}, inner[] = {0xbe, 0xef, 0xca, 0xfe};
    memcpy(head, outer, 4);
    memcpy(head + 0x40, inner, 4);
    for (uint32_t i = 0; i != 32; ++i) head[0x80 + 0x9c + i] = uint8_t(i + 1);
    const uint8_t* digest = xp::tfw_identity(head, sizeof(head));
    REQUIRE(digest == head + 0x80 + 0x9c);
    CHECK(digest[0] == 1);
    CHECK(digest[31] == 32);
    for (uint32_t n = 0; n < sizeof(head); ++n) CHECK(!xp::tfw_identity(head, n));
    memcpy(head, inner, 4); // a bare beefcafe: the header at 0x40
    for (uint32_t i = 0; i != 32; ++i) head[0x40 + 0x9c + i] = uint8_t(100 + i);
    const uint32_t bare = 0x40 + 0x9c + 32;
    digest = xp::tfw_identity(head, bare);
    REQUIRE(digest == head + 0x40 + 0x9c);
    CHECK(!xp::tfw_identity(head, bare - 1));
    CHECK(digest[0] == 100);
    head[0] = 0;
    CHECK(!xp::tfw_identity(head, sizeof(head)));
}

TEST_CASE("pack plan: a label fits the progress screen") {
    // a .tfw's file name is never its label; a pack's name is, when it fits the heading whole
    xp::Actual a = {};
    put(a, xp::k_archive, "opxy_content_snaps_1_0_0_with_a_long_name.tfw");
    xp::Plan p;
    plan(saved("opxy_content_snaps_1_0_0_with_a_long_name.tfw", ""), a, p);
    REQUIRE(p.count == 1);
    char label[xp::label_bytes];
    xp::label(p.steps[0], a, label);
    CHECK(std::string(label) == "Importing a sound pack");
    xp::label(p.steps[0], a, label, "Douglas Carr");
    CHECK(std::string(label) == "Importing Douglas Carr");
    xp::label(p.steps[0], a, label, "A pack whose name is far too long");
    CHECK(std::string(label) == "Importing a sound pack");
    xp::label(p.steps[0], a, label, "");
    CHECK(std::string(label) == "Importing a sound pack");
}

TEST_CASE("pack plan: running the plan leaves nothing to do") {
    const char* names[] = {"a.tfw", "b", "c"};
    for (uint32_t layout = 0; layout != 27; ++layout)
        for (uint32_t on = 0; on != 8; ++on)
            for (uint32_t del = 0; del != 8; ++del)
                for (uint32_t off = 0; off != 8; ++off) {
                    if (on & off) continue; // a save never names a pack in both (pack_edit: on drops it from off=)
                    xp::Actual a = {};
                    for (uint32_t i = 0, l = layout; i != 3; ++i, l /= 3) {
                        const uint8_t kind = uint8_t(l % 3 == 0 ? xp::k_none :
                                                     l % 3 == 1 ? xp::k_retained :
                                                                  xp::k_enabled);
                        if (i == 0 && kind) put(a, xp::k_archive, names[0]);
                        else if (kind) put(a, i == 2 && kind == xp::k_enabled ? xp::k_foreign : kind, names[i], "");
                    }
                    std::string on_list, del_list, off_list;
                    for (uint32_t i = 0; i != 3; ++i) {
                        if (on >> i & 1) on_list += (on_list.empty() ? "" : ",") + std::string(names[i]);
                        if (del >> i & 1) del_list += (del_list.empty() ? "" : ",") + std::string(names[i]);
                        if (off >> i & 1) off_list += (off_list.empty() ? "" : ",") + std::string(names[i]);
                    }
                    xp::Plan p;
                    plan(saved(on_list, del_list, off_list), a, p);
                    run(p, a);
                    plan(saved(on_list, del_list, off_list), a, p);
                    CHECK_MESSAGE(p.count == 0, "layout ", layout, " on ", on, " deleted ", del, " off ", off, ": ",
                                  text(p, a));
                }
}

TEST_CASE("pack plan: official firmware .tfw by its header") {
    uint8_t head[0x48] = {0xba, 0xbe, 0xca, 0xfe};
    head[0x40] = 0xbe;
    head[0x41] = 0xef;
    head[0x42] = 0xca;
    head[0x43] = 0xfe;
    head[0x44] = 1;
    CHECK(xp::tfw_kind(head, sizeof(head)) == xp::k_firmware);
    head[0x44] = 6;
    CHECK(xp::tfw_kind(head, sizeof(head)) == xp::k_archive);
    head[0x44] = 1;
    CHECK(xp::tfw_kind(head, 0x44) == xp::k_archive); // too short to tell: the import decides
}

TEST_CASE("the saved pack inputs config.set version 2 takes") {
    auto ok = [](const char* t) { return xp::inputs_ok(t, uint32_t(strlen(t))); };
    CHECK(ok(""));
    CHECK(ok("packs=snaps,opxy_content_dc_1_0_0.tfw\n"));
    CHECK(ok("packs=\ndeleted=old,older.tfw\n"));
    CHECK(ok("deleted=\n"));
    CHECK(!ok("packs=snaps")); // no LF
    CHECK(ok("packs=a\noff=b,c\n")); // the packs without our records turned off
    CHECK(ok("packs=a\noff=b\ndeleted=c\n")); // after packs=, in either order
    CHECK(ok("deleted=c\noff=b\n"));
    CHECK(!ok("off=a\noff=b\n"));
    CHECK(!ok("off=a\npacks=b\n")); // packs= comes first
    CHECK(!ok("deleted=a\npacks=b\n"));
    CHECK(!ok("packs=a\npacks=b\n")); // twice
    CHECK(!ok("deleted=a\ndeleted=b\n"));
    CHECK(!ok("packs:opxy-121=a\n")); // one list for every base, no base's own
    CHECK(!ok("packs=a,a\n")); // a name twice
    CHECK(!ok("packs=a,\n"));
    CHECK(!ok("packs=a/b\n"));
    CHECK(!ok("packs=trailing.\n"));
    CHECK(!ok("mods=a\n"));
}

TEST_CASE("the Content page's figures: a manifest's text, the disk after the next boot, a size") {
    const char json[] = "{\"folder\":\"dc\", \"name\" : \"Douglas \\\"DC\\\" Carr\",\"version\":\"1.0.0\",\"n\":1}";
    const uint32_t n = sizeof(json) - 1;
    char out[12];
    CHECK(xp::manifest_text(json, n, "name", out, sizeof(out)));
    CHECK(std::string(out) == "Douglas \"DC"); // escapes kept as the character, cut to the room
    CHECK(xp::manifest_text(json, n, "version", out, sizeof(out)));
    CHECK(std::string(out) == "1.0.0");
    CHECK(!xp::manifest_text(json, n, "n", out, sizeof(out))); // not a string
    CHECK(!xp::manifest_text(json, n, "author", out, sizeof(out)));
    CHECK(out[0] == 0);

    CHECK(xp::kib(0) == 0);
    CHECK(xp::kib(1) == 1);
    CHECK(xp::kib(2048) == 2);
    const xp::Cost costs[] = {
        {xp::k_archive, true, false, 35814138, 28424544}, // Snaps turned on: unpacked less its .tfw
        {xp::k_archive, false, false, 1 << 20, 1 << 19}, // off: nothing
        {xp::k_archive, true, false, 0, 1 << 19}, // not read yet: nothing
        {xp::k_retained, true, false, 1 << 20, 0}, // imported: links only
        {xp::k_enabled, false, true, 3 << 20, 0}, // marked: its unpacked size freed
        {xp::k_archive, false, true, 1 << 20, 1 << 19}, // a marked .tfw: its own size
    };
    CHECK(xp::disk_after(1000000, costs, 6) == 1000000 - xp::kib(35814138) + xp::kib(28424544) + 3072 + 512);
    CHECK(xp::disk_after(10, costs, 1) == 0); // never below nothing
    CHECK(xp::disk_after(0xfffffff0u, costs + 4, 1) == 0xffffffffu);
    // what the imports do not fit by: Snaps unpacks next to its .tfw, after the deletes freed theirs
    const uint32_t need = xp::kib(35814138), freed = 3072 + 512;
    CHECK(xp::disk_short(need - freed, costs, 6) == 0);
    CHECK(xp::disk_short(need - freed - 1, costs, 6) == 1);
    CHECK(xp::disk_short(0, costs + 1, 3) == 0); // nothing to unpack (off, not read yet, imported)

    char text[16];
    xyf::size_text(text, 812);
    CHECK(std::string(text) == "812 KiB");
    xyf::size_text(text, 0);
    CHECK(std::string(text) == "0 KiB");
    xyf::size_text(text, xp::kib(35814138));
    CHECK(std::string(text) == "34.1 MiB");
    xyf::size_text(text, 1024);
    CHECK(std::string(text) == "1.0 MiB");
    xyf::size_text(text, (1u << 20) - 1);
    CHECK(std::string(text) == "1,023 MiB");
    xyf::size_text(text, 1u << 20);
    CHECK(std::string(text) == "1.0 GiB");
    xyf::size_text(text, 2194921);
    CHECK(std::string(text) == "2.0 GiB");
    xyf::size_text(text, (100u << 10) - 1);
    CHECK(std::string(text) == "99.9 MiB");
    xyf::size_text(text, 0xffffffffu);
    CHECK(std::string(text) == "4,095 GiB");
    xyf::size_text_up(text, 1023); // what is missing: never less than it is
    CHECK(std::string(text) == "1,023 KiB");
    xyf::size_text_up(text, xp::kib(35814138));
    CHECK(std::string(text) == "34.2 MiB");
    xyf::size_text_up(text, (100u << 10) - 1);
    CHECK(std::string(text) == "100 MiB");
    xyf::size_text_up(text, (100u << 10) + 1);
    CHECK(std::string(text) == "101 MiB");
}

TEST_CASE("pack plan: a firmware marked for deletion is deleted, then its space freed, and nothing else") {
    xp::Actual a = {};
    put(a, xp::k_enabled, "kick", "kick.tfw");
    xp::Plan p;
    plan(saved("kick", ""), a, p, 1u << 3); // library row 3: no pack, no step of the pack list's
    REQUIRE(p.count == 2);
    CHECK(xp::is_firmware(p.steps[0]));
    CHECK(p.steps[0].pack == xp::max_packs + 3);
    CHECK(p.steps[1].op == xp::op_collect);
    char label[xp::label_bytes];
    xp::label(p.steps[0], a, label, "Development A");
    CHECK(std::string(label) == "Deleting Development A");
    xp::label(p.steps[0], a, label, "A firmware with a name far too long");
    CHECK(std::string(label) == "Deleting a firmware");
    xp::label(p.steps[0], a, label);
    CHECK(std::string(label) == "Deleting a firmware");
}

TEST_CASE("pack plan: nothing saved yet: the packs stay as they are, and a full device plans every one") {
    static xp::Actual a = {};
    for (uint32_t i = 0; i != xp::max_packs; ++i)
        put(a, i % 2 ? xp::k_enabled : xp::k_retained, ("pack " + std::to_string(i)).c_str());
    xp::Plan p;
    xp::clear(choice);
    plan(choice, a, p);
    CHECK(p.count == 0);
    choice.list.saved = true; // those turned off on, those on off: a step each
    for (uint32_t i = 0; i < xp::max_packs; i += 2) REQUIRE(xp::edit(choice, a.packs[i].id, xp::in_packs, 0));
    plan(choice, a, p);
    CHECK(p.count == xp::max_packs);
    CHECK(p.steps[xp::max_packs - 1].pack == xp::max_packs - 2);
    for (uint32_t i = 0; i != xp::max_packs; ++i) REQUIRE(xp::edit(choice, a.packs[i].id, xp::in_deleted, 0));
    plan(choice, a, p);
    CHECK(p.count == xp::max_packs + 1); // and freeing their space
}

TEST_CASE("the saved pack lists: changes, the whole text in pieces, and no room for a name") {
    const auto take = [](const char* t) { return xp::take_inputs(choice, t, uint32_t(strlen(t)), true); };
    const auto ok = [](const char* t) { return xp::inputs_ok(t, uint32_t(strlen(t)), true); };
    CHECK(ok("packs=+a,-b\ndeleted=-c\noff=+d\n"));
    CHECK(!ok("packs=a\n")); // no sign
    CHECK(!ok("packs=+\n"));
    saved("a,b", "c", "d");
    REQUIRE(take("packs=+e,-a\ndeleted=+b\noff=-d\n"));
    CHECK(lists(choice) == "packs=b,e\ndeleted=b,c\n");
    char piece[5];
    CHECK(xp::inputs_text(choice, piece, 5, 6) == 22);
    CHECK(std::string(piece, 5) == "b,e\nd");
    xp::clear(choice);
    CHECK(lists(choice) == ""); // none saved
    REQUIRE(take("packs=-x\n"));
    CHECK(lists(choice) == "packs=\n"); // a choice: none
    char name[16];
    for (uint32_t i = 0; i != xp::max_names; ++i) {
        snprintf(name, sizeof(name), "%u", i);
        REQUIRE(xp::edit(choice, name, xp::in_deleted, 0));
    }
    CHECK(!take("packs=+one more\n"));
    CHECK(xp::row_of(choice, "one more") == xp::no_tag);
    REQUIRE(xp::edit(choice, "7", 0, xp::in_deleted)); // a free row again
    CHECK(take("packs=+one more,+8\n"));
    CHECK(xp::lists_of(choice, "one more") == xp::in_packs);
    CHECK(xp::lists_of(choice, "8") == (xp::in_packs | xp::in_deleted));
    CHECK(!xp::lists_of(choice, "7"));
}
