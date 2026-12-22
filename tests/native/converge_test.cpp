// target/boot/converge.hpp: the plan table, then every combination of inputs and actual state run through a
// model of the operations and planned again (nothing left).
#include "doctest.h"
#include "boot/converge.hpp"
#include <stdio.h>
#include <string.h>
#include <string>
#include <utility>
namespace xc = xyf::converge;
namespace xg = xyf::config;
namespace {
const char base[] = "op-1.2.1", other_base[] = "op-1.2.2", open_xy[] = "open-xy";
// The device as the operations change it: the record, the default, the content installed.
struct World {
    xg::Record rec;
    char def[32], installed[32];
};
void set(char* out, uint32_t room, const char* s) { snprintf(out, room, "%s", s); }
// The actual state for the inputs: their base's content installed or not.
xc::Actual actual_for(const World& w, const xc::Inputs& in) {
    return xc::Actual{&w.rec, w.def, strcmp(w.installed, in.startup) == 0, w.def[0] && strcmp(w.installed, w.def) == 0,
                      0};
}
// Runs plan p's operations on w as the converge sequence does (mods_save.ipp).
void run(const xc::Plan& p, const xc::Inputs& in, World& w) {
    char target[32];
    set(target, sizeof(target), p.target);
    if (p.ops & xc::op_switch) set(w.installed, sizeof(w.installed), target); // no record: the default's own content
    if (p.ops & xc::op_record) {
        w.rec.state = xg::present;
        set(w.rec.base, sizeof(w.rec.base), in.startup);
    }
    if (p.ops & xc::op_default) set(w.def, sizeof(w.def), target);
}
World world(bool saved, const char* rec_base, const char* def, const char* installed) {
    World w;
    memset(&w, 0, sizeof(w));
    xg::clear(w.rec, saved ? xg::present : xg::none);
    if (saved) set(w.rec.base, sizeof(w.rec.base), rec_base);
    set(w.def, sizeof(w.def), def);
    set(w.installed, sizeof(w.installed), installed);
    return w;
}
uint32_t ops(const World& w, const xc::Inputs& in) { return xc::plan(in, actual_for(w, in)).ops; }
const uint32_t S = xc::op_switch, R = xc::op_record, D = xc::op_default;
void table() {
    const xc::Inputs in = {base}, other = {other_base};
    // No setup saved: the default boots as it is (whatever it is), once its own content is back (another entry
    // was booted once with its content): the switch alone, to the default.
    CHECK(ops(world(false, "", open_xy, open_xy), in) == 0);
    CHECK(ops(world(false, "", open_xy, base), in) == S);
    CHECK(xc::plan(in, actual_for(world(false, "", base, open_xy), in)).target == std::string(base));
    // A setup saved, another entry's content installed (a boot once): the switch back, the record, the default.
    CHECK(ops(world(true, base, base, open_xy), in) == (S | R | D));
    // Saved and applied: nothing.
    const World applied = world(true, base, base, base);
    CHECK(ops(applied, in) == 0);
    // Another base picked (startup): its content, the record, the default.
    CHECK(ops(applied, other) == (S | R | D));
    CHECK(xc::plan(other, actual_for(applied, other)).target == std::string(other_base));
    // Only the default differs (set over USB): the default; the record's base differs alone: the record.
    CHECK(ops(world(true, base, "", base), in) == D);
    CHECK(ops(world(true, other_base, base, base), in) == R);
    // another tool changed the catalog (A's doubt_catalog): the switch to the same target again, then nothing.
    const World nothing_saved = world(false, "", base, base);
    const std::pair<World, xc::Inputs> drifted[] = {{applied, in}, {nothing_saved, in}};
    for (const auto& c : drifted) {
        const World& w = c.first;
        xc::Actual a = actual_for(w, c.second);
        a.catalog_changed = 1;
        const xc::Plan p = xc::plan(c.second, a);
        CHECK(p.ops == (w.rec.state == xg::present ? (S | R | D) : S));
        CHECK(std::string(p.target) == w.def);
        World after = w;
        run(p, c.second, after);
        CHECK(std::string(after.installed) == w.installed);
        CHECK(ops(after, c.second) == 0);
    }
}
// Every combination: the plan's rules hold, and after running it nothing is left to do.
void every() {
    const char* const entries[] = {base, open_xy, other_base, ""};
    uint32_t cases = 0;
    for (uint32_t saved = 0; saved != 2; ++saved)
        for (uint32_t rb = 0; rb != 3; ++rb)
            for (uint32_t d = 0; d != 4; ++d)
                for (uint32_t i = 0; i != 4; ++i)
                    for (uint32_t ib = 0; ib != 3; ++ib)
                        for (uint32_t changed = 0; changed != 2; ++changed) {
                            if (!saved && rb) continue; // no record: one row
                            World w = world(saved != 0, entries[rb], entries[d], entries[i]);
                            const xc::Inputs in = {entries[ib]};
                            xc::Actual now = actual_for(w, in);
                            now.catalog_changed = changed; // both ways
                            const xc::Plan p = xc::plan(in, now);
                            CHECK((!changed || (p.ops & S) || (!saved && !w.def[0])));
                            // a switch: the record and default after it, or (no setup saved) the default's own
                            // content back
                            CHECK((!(p.ops & S) || ((p.ops & R) && (p.ops & D)) ||
                                   (p.ops == S && !saved && strcmp(p.target, w.def) == 0)));
                            run(p, in, w);
                            const xc::Plan again = xc::plan(in, actual_for(w, in));
                            CHECK_MESSAGE(again.ops == 0,
                                          "case " << cases << ": ops " << p.ops << " then " << again.ops);
                            ++cases;
                        }
    CHECK(cases > 200);
}
// The fingerprint (step B, converged.json): its exact text; the stored text matches only byte for byte (another default, digest,
// format, a longer or shorter file: no match); a text that does not fit is none.
void mark() {
    uint8_t digest[32];
    for (uint32_t i = 0; i != 32; ++i) digest[i] = uint8_t(i * 9 + 1);
    char text[xc::mark_max];
    const uint32_t n = xc::mark_text(text, sizeof(text), digest, "open-xy", "1.2.1+0");
    char want[xc::mark_max];
    int w = snprintf(want, sizeof(want), "{\"schema\":\"xy-forever.converged\",\"schema_version\":1,\"inputs\":\"");
    for (uint32_t i = 0; i != 32; ++i) w += snprintf(want + w, sizeof(want) - uint32_t(w), "%02x", digest[i]);
    w += snprintf(want + w, sizeof(want) - uint32_t(w), "\",\"default\":\"open-xy\",\"os_version\":\"1.2.1+0\"}\n");
    CHECK((n == uint32_t(w) && memcmp(text, want, n) == 0));
    const uint8_t* same = reinterpret_cast<const uint8_t*>(want);
    CHECK(xc::mark_same(text, n, same, n));
    CHECK((!xc::mark_same(text, n, same, n - 1) && !xc::mark_same(text, 0, same, 0)));
    char other[xc::mark_max];
    CHECK(!xc::mark_same(other, xc::mark_text(other, sizeof(other), digest, "op-1.2.1", "1.2.1+0"), same, n));
    digest[31] ^= 1;
    CHECK(!xc::mark_same(other, xc::mark_text(other, sizeof(other), digest, "open-xy", "1.2.1+0"), same, n));
    char changed[sizeof(want)];
    memcpy(changed, want, n);
    changed[0] = 'F';
    CHECK(!xc::mark_same(text, n, reinterpret_cast<const uint8_t*>(changed), n));
    CHECK(xc::mark_text(other, 40, digest, "open-xy", "1.2.1+0") == 0);
    CHECK(xc::mark_text(other, sizeof(other), digest, "", "1.2.1+0") == n - 7); // no default: "default":"" alone
    char longest[32];
    memset(longest, 'x', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = 0;
    CHECK(xc::mark_text(other, sizeof(other), digest, longest, "1000.0.23+0") !=
          0); // the longest id and version still fit
}
// firmware.version's text for an entry (os_version).
void os_versions() {
    const struct {
        uint32_t kind;
        const char *version, *want;
    } rows[] = {{xyf::store::kind_official, "1.2.5", "1.2.5+0"},
                {xyf::store::kind_official, "1.1.33+1", "1.1.33+1"},
                {xyf::store::kind_unverified, "1.2.6", "1.2.6+0"},
                {xyf::store::kind_open_xy, "0.0.9", "1.2.1+0"},
                {xyf::store::kind_custom, "", "0.0.0+0"},
                {xyf::store::kind_custom, "3f2a9c10", "0.0.0+0"},
                {xyf::store::kind_custom, "1.2", "0.0.0+0"},
                {xyf::store::kind_custom, "1.2.", "0.0.0+0"},
                {xyf::store::kind_custom, "1..2.3", "0.0.0+0"},
                {xyf::store::kind_custom, "1.2.3.4", "0.0.0+0"},
                {xyf::store::kind_custom, "1.2.3+", "0.0.0+0"},
                {xyf::store::kind_custom, "1.2.3+4+5", "0.0.0+0"},
                {xyf::store::kind_custom, "1000.0.23", "1000.0.23+0"},
                {xyf::store::kind_custom, "1000.0.234", "0.0.0+0"},
                {xyf::store::kind_custom, "1000.0.23+01", "0.0.0+0"}};
    for (const auto& row : rows) {
        char out[xc::os_version_max];
        xc::os_version(out, row.kind, row.version);
        CHECK_MESSAGE(strcmp(out, row.want) == 0, row.version << ": " << out);
    }
}
} // namespace

TEST_CASE("converge: the plan table") { table(); }

TEST_CASE("converge: persistent development image, interrupted save, trial and rollback") {
    const xc::Inputs old = {"xyf-keep-a"}, next = {"xyf-keep-b"};
    // After the content journal has settled, these are the possible boundaries of a base save.
    // The selected record determines which image and content the next ordinary start reconciles.
    const uint32_t committed[] = {0, S, S | R, S | R | D};
    for (uint32_t done : committed) {
        World w = world(true, old.startup, old.startup, old.startup);
        run(xc::Plan{done, next.startup}, next, w);
        const xc::Inputs& saved = (done & R) ? next : old;
        CHECK(std::string(w.rec.base) == saved.startup);
        run(xc::plan(saved, actual_for(w, saved)), saved, w);
        CHECK(std::string(w.def) == saved.startup);
        CHECK(std::string(w.installed) == saved.startup);
        CHECK(ops(w, saved) == 0);

        // A trial installs its own assets without changing the saved setup.
        set(w.installed, sizeof(w.installed), "xyf-dev");
        CHECK(ops(w, saved) == (S | R | D));
        run(xc::plan(saved, actual_for(w, saved)), saved, w);
        CHECK(std::string(w.def) == saved.startup);
        CHECK(std::string(w.installed) == saved.startup);
        CHECK(ops(w, saved) == 0);

        run(xc::plan(old, actual_for(w, old)), old, w);
        CHECK(std::string(w.def) == old.startup);
        CHECK(std::string(w.installed) == old.startup);
        CHECK(ops(w, old) == 0);
    }
}

TEST_CASE("converge: every combination, planned again, gives nothing") { every(); }
TEST_CASE("converge: the fingerprint") { mark(); }
TEST_CASE("converge: the version the OS shows") { os_versions(); }
