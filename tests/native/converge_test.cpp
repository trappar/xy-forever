// target/xyf_converge.hpp (#197): the plan table, then every combination of inputs and actual state run through a
// model of the operations and planned again (nothing left).
#include "doctest.h"
#include "xyf_converge.hpp"
#include <stdio.h>
#include <string.h>
#include <string>
#include <utility>
namespace xc = xyf::converge;
namespace xg = xyf::config;
namespace {
const char base[] = "op-1.2.1", other_base[] = "op-1.2.2";
// The device as the operations change it: the record, each slot's stamp, the default, the content installed.
struct World {
    xg::Record rec;
    char stamp[2][65];                  // mods-a, mods-b
    char def[32], installed[32];
    uint32_t builds;
};
const char* slot_name(uint32_t i) { return i ? "mods-b" : "mods-a"; }
uint32_t slot_index(const char* id) { return strcmp(id, "mods-b") == 0 ? 1u : strcmp(id, "mods-a") == 0 ? 0u : 2u; }
void set(char* out, uint32_t room, const char* s) { snprintf(out, room, "%s", s); }
xc::Actual actual(const World& w) {
    const uint32_t s = slot_index(w.rec.slot);
    return xc::Actual{&w.rec,
                      s < 2 ? w.stamp[s] : "",
                      w.def,
                      0,
                      w.rec.slot[0] && strcmp(w.installed, w.rec.slot) == 0,
                      w.def[0] && strcmp(w.installed, w.def) == 0,
                      0};
}
// The actual state for the inputs: their base's content installed or not.
xc::Actual actual_for(const World& w, const xc::Inputs& in) {
    xc::Actual a = actual(w);
    a.base_installed = strcmp(w.installed, in.base) == 0;
    return a;
}
// Runs plan p's operations on w as the converge sequence does (xyf_mods_save.ipp).
void run(const xc::Plan& p, const xc::Inputs& in, World& w) {
    char slot[8], stamp[65];
    set(slot, sizeof(slot), w.rec.slot);
    set(stamp, sizeof(stamp), w.rec.stamp);
    if (p.ops & xc::op_build) {                         // the spare slot: never the record's
        const uint32_t spare = slot_index(w.rec.slot) == 0 ? 1u : 0u;
        set(slot, sizeof(slot), slot_name(spare));
        snprintf(w.stamp[spare], sizeof(w.stamp[spare]), "%064u", ++w.builds);
        set(stamp, sizeof(stamp), w.stamp[spare]);
    }
    const char* target = p.target ? p.target : slot;
    char kept[32];
    set(kept, sizeof(kept), target);
    if (p.ops & xc::op_switch) set(w.installed, sizeof(w.installed), kept); // no record: the default's own content
    if (p.ops & xc::op_record) {
        xg::Record& r = w.rec;
        const bool built = (p.ops & xc::op_build) != 0;
        if (built) set(r.built, sizeof(r.built), in.built);
        set(r.slot, sizeof(r.slot), slot);
        set(r.stamp, sizeof(r.stamp), stamp);
        r.state = xg::present;
        set(r.base, sizeof(r.base), in.base);
        r.count = in.count;
        r.expanded = in.expanded;
        r.safe = xc::safe_kept(in, r);
    }
    if (p.ops & xc::op_default) set(w.def, sizeof(w.def), kept);
}
World world(uint32_t state, uint32_t count, uint32_t slot, const char* built, uint32_t stamp_ok, uint32_t safe,
            uint32_t expanded, const char* rec_base, const char* def, const char* installed) {
    World w;
    memset(&w, 0, sizeof(w));
    snprintf(w.stamp[0], 65, "%064u", 7u);
    snprintf(w.stamp[1], 65, "%064u", 8u);
    xg::clear(w.rec, state ? xg::present : xg::none);
    if (state) {
        set(w.rec.base, sizeof(w.rec.base), rec_base);
        w.rec.count = count;
        w.rec.expanded = expanded;
        if (slot < 2) {
            set(w.rec.slot, sizeof(w.rec.slot), slot_name(slot));
            set(w.rec.built, sizeof(w.rec.built), built);
            set(w.rec.stamp, sizeof(w.rec.stamp), stamp_ok ? w.stamp[slot] : "0000");
        }
        w.rec.safe = safe && slot < 2;                    // as config::parse reads it (#293: all off keeps it)
    }
    set(w.def, sizeof(w.def), def);
    set(w.installed, sizeof(w.installed), installed);
    w.builds = 100;
    return w;
}
uint32_t ops(const World& w, const xc::Inputs& in) { return xc::plan(in, actual_for(w, in)).ops; }
const uint32_t B = xc::op_build, S = xc::op_switch, R = xc::op_record, D = xc::op_default;
void table() {
    const xc::Inputs none = {base, "", 0, 0, 0, 0}, two = {base, "A", 2, 0, 0, 0}, safe = {base, "A", 2, 0, 1, 0};
    // No setup saved, nothing selected: the default boots as it is (whatever it is), once its own content is back
    // (#204: another entry was booted once with its content): the switch alone, to the default.
    CHECK(ops(world(0, 0, 2, "", 0, 0, 0, base, "mods-a", "mods-a"), none) == 0);
    CHECK(ops(world(0, 0, 2, "", 0, 0, 0, base, "mods-a", "mods-b"), none) == S);
    CHECK(xc::plan(none, actual_for(world(0, 0, 2, "", 0, 0, 0, base, base, "mods-b"), none)).target ==
          std::string(base));
    // A setup saved, another entry's content installed (a boot once): the switch back, the record, the default.
    CHECK(ops(world(1, 2, 0, "A", 1, 0, 0, base, "mods-a", "mods-b"), two) == (S | R | D));
    CHECK(ops(world(1, 0, 0, "A", 1, 0, 0, base, base, "mods-b"), none) == (S | R | D));
    // The first Save: build, switch, record, default.
    CHECK(ops(world(0, 0, 2, "", 0, 0, 0, base, base, base), two) == (B | S | R | D));
    // Saved and applied: nothing; again with Mod memory changed alone (no mods): the record only.
    const World applied = world(1, 2, 0, "A", 1, 0, 0, base, "mods-a", "mods-a");
    CHECK(ops(applied, two) == 0);
    CHECK(ops(world(1, 0, 0, "A", 1, 0, 0, base, base, base), xc::Inputs{base, "", 0, 1, 0, 0}) == R);
    // Boot without mods: the base's content, the record (safe=1), the default. Then in safe mode: nothing.
    CHECK(ops(applied, safe) == (S | R | D));
    const World in_safe = world(1, 2, 0, "A", 1, 1, 0, base, base, base);
    CHECK(ops(in_safe, safe) == 0);
    // #293: every mod turned off in safe mode keeps it (nothing to do); its restore writes the record (safe=0).
    const World safe_off = world(1, 0, 0, "A", 1, 1, 0, base, base, base);
    CHECK(safe_off.rec.safe == 1);
    CHECK(ops(safe_off, xc::Inputs{base, "", 0, 0, 1, 0}) == 0);
    CHECK(ops(safe_off, none) == R);
    // Restore: the slot's content back, the record (safe=0), the default; a stale slot builds first.
    CHECK(ops(in_safe, two) == (S | R | D));
    CHECK(ops(world(1, 2, 0, "A", 0, 1, 0, base, base, base), two) == (B | S | R | D));
    // The slot gone from the library ("(rebuild)"), another selection, another base: a build.
    World gone = applied;
    gone.stamp[0][0] = 0;
    CHECK(xc::plan(two, xc::Actual{&gone.rec, "", "mods-a", 0, 0, 1, 0}).ops == (B | S | R | D));
    CHECK(ops(applied, xc::Inputs{base, "C", 2, 0, 0, 0}) == (B | S | R | D));
    CHECK(ops(applied, xc::Inputs{other_base, "", 2, 0, 0, 0}) == (B | S | R | D));
    // Only the default differs (set over USB): the default; its content gone too: the switch, record, default.
    CHECK(ops(world(1, 2, 0, "A", 1, 0, 0, base, "", "mods-a"), two) == D);
    CHECK(ops(world(1, 2, 0, "A", 1, 0, 0, base, "mods-a", base), two) == (S | R | D));
    // All off saved (the slot kept as the spare): nothing; the same mods on again: no build.
    const World off = world(1, 0, 0, "A", 1, 0, 0, base, base, base);
    CHECK(ops(off, none) == 0);
    CHECK(ops(off, two) == (S | R | D));
    // Safe mode asked with no slot (never built): the base as it is.
    CHECK(ops(world(1, 2, 2, "", 0, 0, 0, base, base, base), safe) == 0);
    // #393: mods off, a setup with mods saved and applied: the base's content back, the default (the record written
    // as it is: its mods, slot and stamp kept), never a build; then nothing. Mods on again: the slot back, no build.
    const xc::Inputs two_off = {base, "A", 2, 0, 0, 1};
    CHECK(ops(applied, two_off) == (S | R | D));
    CHECK(xc::plan(two_off, actual_for(applied, two_off)).target == std::string(base));
    World off_run = applied;
    run(xc::plan(two_off, actual_for(off_run, two_off)), two_off, off_run);
    CHECK((off_run.rec.count == 2 && off_run.rec.safe == 0 && std::string(off_run.rec.slot) == "mods-a" &&
           std::string(off_run.rec.built) == "A" && std::string(off_run.def) == base));
    CHECK(ops(off_run, two_off) == 0);
    CHECK(ops(off_run, two) == (S | R | D));
    // A stale slot, or no slot at all: still no build while mods are off; safe mode saved: as it was.
    CHECK(ops(world(1, 2, 0, "A", 0, 0, 0, base, "mods-a", "mods-a"), two_off) == (S | R | D));
    CHECK(ops(world(1, 2, 2, "", 0, 0, 0, base, base, base), two_off) == 0);
    CHECK(ops(in_safe, xc::Inputs{base, "A", 2, 0, 1, 1}) == 0);
    // No setup saved: as with mods on.
    CHECK(ops(world(0, 0, 2, "", 0, 0, 0, base, "mods-a", "mods-b"), xc::Inputs{base, "", 0, 0, 0, 1}) == S);
    // #507: another tool changed the catalog (A's doubt_catalog): the switch to the same target again, then nothing.
    const World nothing_saved = world(0, 0, 2, "", 0, 0, 0, base, "mods-a", "mods-a");
    const std::pair<World, xc::Inputs> drifted[] = {{applied, two}, {nothing_saved, none}, {in_safe, safe}};
    for (const auto& c : drifted) {
        const World& w = c.first;
        const xc::Inputs& in = c.second;
        xc::Actual a = actual_for(w, in);
        a.catalog_changed = 1;
        const xc::Plan p = xc::plan(in, a);
        CHECK(p.ops == (w.rec.state == xg::present ? (S | R | D) : S));
        CHECK(std::string(p.target) == w.def);
        World after = w;
        run(p, in, after);
        CHECK(std::string(after.installed) == w.installed);
        CHECK(ops(after, in) == 0);
    }
}
// Every combination: the plan's rules hold, and after running it nothing is left to do.
void every() {
    const char* const builts[] = {"", "A", "C"};
    const char* const entries[] = {base, "mods-a", "mods-b", other_base, ""};
    uint32_t cases = 0;
    for (uint32_t state = 0; state != 2; ++state)
        for (uint32_t rc = 0; rc != 2; ++rc)
            for (uint32_t slot = 0; slot != 3; ++slot)
                for (uint32_t rb = 1; rb != 3; ++rb)
                    for (uint32_t ok = 0; ok != 2; ++ok)
                        for (uint32_t rs = 0; rs != 2; ++rs)
                            for (uint32_t re = 0; re != 2; ++re)
                                for (uint32_t rbase = 0; rbase != 2; ++rbase)
                                    for (uint32_t d = 0; d != 5; ++d)
                                        for (uint32_t i = 0; i != 4; ++i)
                                            for (uint32_t ic = 0; ic != 2; ++ic)
                                                for (uint32_t ib = 0; ib != 3; ++ib)
                                                    for (uint32_t ie = 0; ie != 2; ++ie)
                                                        for (uint32_t is = 0; is != 2; ++is)
                                                            for (uint32_t ibase = 0; ibase != 4; ++ibase) {
                                                                if (!state && (rc || slot != 2 || rb != 1 || ok || rs ||
                                                                               re || rbase))
                                                                    continue;   // no record: one row
                                                                if (ic && !ib)
                                                                    continue; // "" (unknown) is the menu's: a sequence computes it
                                                                World w = world(state, rc * 2, slot, builts[rb], ok, rs,
                                                                                re, rbase ? other_base : base,
                                                                                entries[d], entries[i]);
                                                                const xc::Inputs in = {(ibase & 1) ? other_base : base,
                                                                                       ic ? builts[ib] : "",
                                                                                       ic * 2u,
                                                                                       ie,
                                                                                       is,
                                                                                       ibase >> 1};
                                                                xc::Actual now = actual_for(w, in);
                                                                now.catalog_changed =
                                                                    (d + i + ib + is) &
                                                                    1; // #507: half the cases, both ways
                                                                const xc::Plan p = xc::plan(in, now);
                                                                CHECK((!now.catalog_changed || (p.ops & S) ||
                                                                       (!state && !ic && !ie && !w.def[0])));
                                                                CHECK((!(p.ops & B) ||
                                                                       (p.ops & S))); // a build is switched to
                                                                // a switch: the record and default after it, or
                                                                // (no setup saved) the default's own content back
                                                                CHECK((!(p.ops & S) || ((p.ops & R) && (p.ops & D)) ||
                                                                       (p.ops == S && !state && !ic && !ie &&
                                                                        strcmp(p.target, w.def) == 0)));
                                                                CHECK((p.target == 0) == ((p.ops & B) != 0));
                                                                CHECK((!in.off || !(p.ops & B))); // #393: no build
                                                                run(p, in, w);
                                                                const xc::Plan again = xc::plan(in, actual_for(w, in));
                                                                CHECK_MESSAGE(again.ops == 0,
                                                                              "case " << cases << ": ops " << p.ops
                                                                                      << " then " << again.ops);
                                                                ++cases;
                                                            }
    CHECK(cases > 10000);
}
// The fingerprint (step B, converged.json): its exact text; the stored text matches only byte for byte (another default, digest,
// format, a longer or shorter file: no match); a text that does not fit is none.
void mark() {
    uint8_t digest[32];
    for (uint32_t i = 0; i != 32; ++i) digest[i] = uint8_t(i * 9 + 1);
    char text[xc::mark_max];
    const uint32_t n = xc::mark_text(text, sizeof(text), digest, "mods-a", false);
    char want[xc::mark_max];
    int w = snprintf(want, sizeof(want), "{\"schema\":\"xy-forever.converged\",\"schema_version\":1,\"inputs\":\"");
    for (uint32_t i = 0; i != 32; ++i) w += snprintf(want + w, sizeof(want) - uint32_t(w), "%02x", digest[i]);
    w += snprintf(want + w, sizeof(want) - uint32_t(w), "\",\"default\":\"mods-a\"}\n");
    CHECK((n == uint32_t(w) && memcmp(text, want, n) == 0));
    const uint8_t* same = reinterpret_cast<const uint8_t*>(want);
    CHECK(xc::mark_same(text, n, same, n));
    CHECK((!xc::mark_same(text, n, same, n - 1) && !xc::mark_same(text, 0, same, 0)));
    char other[xc::mark_max];
    CHECK(!xc::mark_same(other, xc::mark_text(other, sizeof(other), digest, "mods-b", false), same, n));
    digest[31] ^= 1;
    CHECK(!xc::mark_same(other, xc::mark_text(other, sizeof(other), digest, "mods-a", false), same, n));
    char changed[sizeof(want)];
    memcpy(changed, want, n);
    changed[0] = 'F';
    CHECK(!xc::mark_same(text, n, reinterpret_cast<const uint8_t*>(changed), n));
    CHECK(xc::mark_text(other, 40, digest, "mods-a", false) == 0);
    CHECK(xc::mark_text(other, sizeof(other), digest, "", false) == n - 6); // no default: "default":"" alone
    // #393: mods off adds its field: a mark stored with mods off is no match once they are on (and the other way)
    const uint32_t off = xc::mark_text(other, sizeof(other), digest, "mods-a", true);
    CHECK((off == n + 13 && memcmp(other + n - 2, ",\"mods\":\"off\"}\n", 15) == 0));
    CHECK(!xc::mark_same(text, n, reinterpret_cast<const uint8_t*>(other), off));
    char longest[32];
    memset(longest, 'x', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = 0;
    CHECK(xc::mark_text(other, sizeof(other), digest, longest, true) != 0); // the longest id still fits
}
} // namespace

TEST_CASE("converge: the plan table") { table(); }

TEST_CASE("converge: persistent development image, interrupted save, trial and rollback") {
    const xc::Inputs old = {"xyf-keep-a", "", 0, 0, 0, 0}, next = {"xyf-keep-b", "", 0, 0, 0, 0};
    // After the content journal has settled, these are the possible boundaries of a base save.
    // The selected record determines which image and content the next ordinary start reconciles.
    const uint32_t committed[] = {0, S, S | R, S | R | D};
    for (uint32_t done : committed) {
        World w = world(1, 0, 2, "", 0, 0, 0, old.base, old.base, old.base);
        run(xc::Plan{done, next.base}, next, w);
        const xc::Inputs& saved = (done & R) ? next : old;
        CHECK(std::string(w.rec.base) == saved.base);
        run(xc::plan(saved, actual_for(w, saved)), saved, w);
        CHECK(std::string(w.def) == saved.base);
        CHECK(std::string(w.installed) == saved.base);
        CHECK(ops(w, saved) == 0);

        // A trial installs its own assets without changing the saved setup.
        set(w.installed, sizeof(w.installed), "xyf-dev");
        CHECK(ops(w, saved) == (S | R | D));
        run(xc::plan(saved, actual_for(w, saved)), saved, w);
        CHECK(std::string(w.def) == saved.base);
        CHECK(std::string(w.installed) == saved.base);
        CHECK(ops(w, saved) == 0);

        run(xc::plan(old, actual_for(w, old)), old, w);
        CHECK(std::string(w.def) == old.base);
        CHECK(std::string(w.installed) == old.base);
        CHECK(ops(w, old) == 0);
        CHECK(w.builds == 100);
    }
}

TEST_CASE("converge: every combination, planned again, gives nothing") { every(); }
TEST_CASE("converge: the fingerprint") { mark(); }
