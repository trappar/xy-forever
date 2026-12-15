// target/xyf_changes.hpp (#293): the changes list's rows, their values and the pack rows of a boot plan.
#include "doctest.h"
#include "xyf_changes.hpp"
#include <stdio.h>
#include <string.h>
#include <string>
namespace xch = xyf::changes;
namespace xp = xyf::packs;
namespace {
void put(xp::Actual& a, uint8_t kind, const char* id, const char* source = "") {
    xp::Pack& p = a.packs[a.count++];
    p.kind = kind;
    p.runs_official = 1;
    snprintf(p.id, sizeof(p.id), "%s", id);
    snprintf(p.source, sizeof(p.source), "%s", source);
}
std::string text(const xch::List& l) {
    std::string out;
    for (uint32_t i = 0; i != l.count; ++i)
        out += (out.empty() ? "" : "; ") + std::string(xch::title(l.rows[i])) + "=" + xch::value(l.rows[i]);
    return out;
}
}  // namespace

TEST_CASE("changes: every kind's row and value, in the list's order") {
    xch::List l;
    xch::clear(l);
    xch::add(l, xch::k_base, true, 0, "OP-XY 1.2.5");
    xch::add(l, xch::k_delete, false, 3, "Snaps");
    xch::add(l, xch::k_mod, true, 7, "alpha");
    xch::add(l, xch::k_mod, false, 8, "beta");
    xch::add(l, xch::k_pack, true, 2, "DC");
    xch::add(l, xch::k_memory, true, 0, "");
    xch::add(l, xch::k_safe, false, 0, "");
    xch::add(l, xch::k_setup, true, 0, "");
    CHECK(text(l) == "firmware=OP-XY 1.2.5; Snaps=delete; alpha=on; beta=off; DC=on; mod memory=4 MiB; safe mode=off; "
                     "other changes=apply");
    // #187: what stays when a row is undone (#413: m4's press on Changes; the firmware goes back too); the other
    // changes: not on the device
    static const char* const keeps[] = {" goes back.", " is kept.",     " stays off.", " stays on.",
                                        " stays off.", " stays 2 MiB.", " stays on.",  0};
    for (uint32_t i = 0; i != l.count; ++i) {
        const char* k = xch::keep(l.rows[i]);
        CHECK(((!k && !keeps[i]) || (k && keeps[i] && std::string(k) == keeps[i])));
    }
    CHECK(xch::total(l) == 8);
    CHECK(xch::find(l, xch::k_mod, 8)->on == 0);
    CHECK(!xch::find(l, xch::k_mod, 9));
    CHECK(xch::find(l, xch::k_memory, 0));
    // Past max_rows: counted, not listed. Names are cut to fit.
    xch::clear(l);
    for (uint32_t i = 0; i != xch::max_rows + 3; ++i)
        xch::add(l, xch::k_mod, true, i, "a very long mod name that is cut");
    CHECK((l.count == xch::max_rows && xch::total(l) == xch::max_rows + 3));
    CHECK(strlen(l.rows[0].name) == xch::name_bytes - 1);
}

TEST_CASE("changes: the pack rows are the boot plan's pack steps (a step done is no longer a change)") {
    xp::Actual a = {};
    put(a, xp::k_enabled, "dc");                   // on, saved off: off
    put(a, xp::k_retained, "snaps");               // off, saved on: on (a link)
    put(a, xp::k_archive, "new.tfw");              // saved on: on (an import)
    put(a, xp::k_retained, "old");                 // marked: delete
    put(a, xp::k_archive, "dup.tfw");              // imported already (as "kept"): tidied, not a change
    put(a, xp::k_enabled, "kept", "dup.tfw");      // on and saved on by its .tfw: nothing
    const char* on = "snaps,new.tfw,dup.tfw";
    const char* marks = "old";
    xp::Plan p;
    xp::plan(on, uint32_t(strlen(on)), marks, uint32_t(strlen(marks)), a, p);
    const char* names[xp::max_packs] = {"DC", "", 0, "Old pack"};
    xch::List l;
    xch::clear(l);
    xch::add_packs(l, p, a, marks, uint32_t(strlen(marks)), names, true);
    xch::add_packs(l, p, a, marks, uint32_t(strlen(marks)), names, false);
    CHECK(text(l) == "Old pack=delete; DC=off; snaps=on; new.tfw=on");
    CHECK(xch::find(l, xch::k_pack, 0));
    CHECK(!xch::find(l, xch::k_pack, 5));
    // The steps done (the device as the plan leaves it): nothing left.
    xp::Actual done = {};
    put(done, xp::k_retained, "dc");
    put(done, xp::k_enabled, "snaps");
    put(done, xp::k_enabled, "new", "new.tfw");
    put(done, xp::k_enabled, "kept", "dup.tfw");
    xp::plan(on, uint32_t(strlen(on)), "", 0, done, p);
    xch::clear(l);
    xch::add_packs(l, p, done, "", 0, 0, true);
    xch::add_packs(l, p, done, "", 0, 0, false);
    CHECK(xch::total(l) == 0);
}
