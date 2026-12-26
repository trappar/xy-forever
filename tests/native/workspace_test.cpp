// target/content/workspace.hpp: workspace-state.json parser/writer, bounds, narrow allowlist, and a_converge
// doubt.
#include "doctest.h"
#include "content/workspace.hpp"
#include <cstring>
#include <string>
using namespace xyf::workspace;

namespace {
Record parsed(const std::string& raw) {
    std::string copy = raw + '\0';
    Record r;
    parse(&copy[0], uint32_t(raw.size()), r);
    return r;
}
} // namespace

TEST_CASE("workspace-state: parse, format, bounds and schema version") {
    char out[max_text];
    uint32_t n = format_active(out, sizeof(out), "opxy-121");
    const char want_active[] =
        "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"active\",\"entry\":\"opxy-121\"}\n";
    CHECK((n == sizeof(want_active) - 1 && std::memcmp(out, want_active, n) == 0));
    Record r = parsed(std::string(out, n));
    CHECK((r.state == st_active && std::strcmp(r.entry, "opxy-121") == 0));

    n = format_phase(out, sizeof(out), false, "opxy-121", "mods-a");
    const char want_park[] = "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"parking\","
                             "\"from\":\"opxy-121\",\"to\":\"mods-a\"}\n";
    CHECK((n == sizeof(want_park) - 1 && std::memcmp(out, want_park, n) == 0));
    r = parsed(std::string(out, n));
    CHECK((r.state == st_parking && std::strcmp(r.from, "opxy-121") == 0 && std::strcmp(r.to, "mods-a") == 0));

    n = format_phase(out, sizeof(out), true, "opxy-121", "mods-a");
    const char want_restore[] =
        "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"restoring\","
        "\"from\":\"opxy-121\",\"to\":\"mods-a\"}\n";
    CHECK((n == sizeof(want_restore) - 1 && std::memcmp(out, want_restore, n) == 0));
    r = parsed(std::string(out, n));
    CHECK((r.state == st_restoring && std::strcmp(r.from, "opxy-121") == 0 && std::strcmp(r.to, "mods-a") == 0));

    // Newer schema_version -> st_newer (never overwritten, never blocks booting).
    r = parsed(
        "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":2,\"state\":\"active\",\"entry\":\"x\"}\n");
    CHECK(r.state == st_newer);
    CHECK(!needs_converge(true, true, r, "opxy-121"));
    CHECK(!needs_converge(true, false, r, "opxy-121"));

    // Invalid / malformed / wrong schema / bad ids -> st_invalid.
    CHECK(parsed("").state == st_invalid);
    CHECK(parsed(
              "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":0,\"state\":\"active\",\"entry\":\"a\"}\n")
              .state == st_invalid);
    CHECK(parsed("{\"schema\":\"xy-forever.settings\",\"schema_version\":1,\"state\":\"active\",\"entry\":\"a\"}\n")
              .state == st_invalid);
    CHECK(parsed("{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"active\"}\n").state ==
          st_invalid);
    CHECK(
        parsed(
            "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"active\",\"entry\":\"../x\"}\n")
            .state == st_invalid);
    CHECK(parsed(
              "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"parking\",\"from\":\"a\"}\n")
              .state == st_invalid);
    CHECK(
        parsed(
            "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"unknown\",\"entry\":\"a\"}\n")
            .state == st_invalid);

    // Format refuses invalid ids or small buffers.
    CHECK(format_active(out, sizeof(out), "") == 0);
    CHECK(format_active(out, sizeof(out), "..") == 0);
    CHECK(format_active(out, sizeof(out), "a/b") == 0);
    CHECK(format_active(out, sizeof(out), "bootloader") == 0);
    CHECK(format_active(out, 16, "opxy-121") == 0);
    CHECK(format_phase(out, sizeof(out), false, "opxy-121", "../bad") == 0);
    CHECK(format_phase(out, 16, true, "opxy-121", "mods-a") == 0);

    // Longest valid id (31 chars) fits in max_text.
    std::string max_id(31, 'a');
    CHECK(valid_id(max_id.c_str()));
    CHECK(!valid_id((max_id + "a").c_str()));
    CHECK(format_phase(out, sizeof(out), true, max_id.c_str(), max_id.c_str()) > 0);
}

TEST_CASE("workspace: narrow path allowlist and path builders") {
    char p[128];
    CHECK((parked_dir(p, sizeof(p), "opxy-121") && std::strcmp(p, "/fat32/xy-forever/workspaces/opxy-121") == 0));
    CHECK((parked_file(p, sizeof(p), "opxy-121", 0) &&
           std::strcmp(p, "/fat32/xy-forever/workspaces/opxy-121/workspace.xy") == 0));
    CHECK((parked_file(p, sizeof(p), "opxy-121", 1) &&
           std::strcmp(p, "/fat32/xy-forever/workspaces/opxy-121/workspace.oxy") == 0));
    CHECK((parked_file(p, sizeof(p), "opxy-121", 2) &&
           std::strcmp(p, "/fat32/xy-forever/workspaces/opxy-121/workspace@players.oxy") == 0));
    CHECK(!parked_file(p, sizeof(p), "opxy-121", 3));
    CHECK(!parked_dir(p, sizeof(p), "../bad"));

    // mkdir allowlist
    CHECK(mkdir_allowed("/fat32/projects"));
    CHECK(mkdir_allowed("/fat32/xy-forever"));
    CHECK(mkdir_allowed("/fat32/xy-forever/workspaces"));
    CHECK(mkdir_allowed("/fat32/xy-forever/workspaces/opxy-121"));
    CHECK(!mkdir_allowed("/fat32/projects/sub"));
    CHECK(!mkdir_allowed("/fat32/projects/workspace.xy"));
    CHECK(!mkdir_allowed("/fat32/xy-forever/workspaces/opxy-121/sub"));
    CHECK(!mkdir_allowed("/fat32/xy-forever/workspaces/.."));
    CHECK(!mkdir_allowed("/fat32/xy-forever/workspaces/BootLoader"));
    CHECK(!mkdir_allowed("/fat32/samples"));
    CHECK(!mkdir_allowed("/yaffs2/projects"));
    CHECK(!mkdir_allowed("/yaffs2/xy-forever/workspaces"));
    CHECK(!mkdir_allowed("/yaffs2/upgrade"));

    // rmdir allowlist (never /fat32/projects)
    CHECK(!rmdir_allowed("/fat32/projects"));
    CHECK(rmdir_allowed("/fat32/xy-forever"));
    CHECK(rmdir_allowed("/fat32/xy-forever/workspaces"));
    CHECK(rmdir_allowed("/fat32/xy-forever/workspaces/opxy-121"));
    CHECK(!rmdir_allowed("/fat32/xy-forever/workspaces/opxy-121/sub"));
    CHECK(!rmdir_allowed("/fat32/xy-forever/other"));
    CHECK(!rmdir_allowed("/fat32"));

    // file allowlist (unlink / rename endpoints)
    CHECK(file_allowed("/fat32/projects/workspace.xy"));
    CHECK(file_allowed("/fat32/projects/workspace.oxy"));
    CHECK(file_allowed("/fat32/xy-forever/workspaces/opxy-121/workspace.xy"));
    CHECK(file_allowed("/fat32/xy-forever/workspaces/opxy-121/workspace.oxy"));
    CHECK(file_allowed("/fat32/projects/workspace@players.oxy"));
    CHECK(file_allowed("/fat32/xy-forever/workspaces/opxy-121/workspace@players.oxy"));
    CHECK(!file_allowed("/fat32/projects/workspace@players.xy"));
    CHECK(!file_allowed("/fat32/projects/song@players.oxy"));
    CHECK(!file_allowed("/fat32/projects"));
    CHECK(!file_allowed("/fat32/projects/other.xy"));
    CHECK(!file_allowed("/fat32/projects/song/workspace.xy"));
    CHECK(!file_allowed("/fat32/xy-forever/workspaces/opxy-121"));
    CHECK(!file_allowed("/fat32/xy-forever/workspaces/opxy-121/other.xy"));
    CHECK(!file_allowed("/fat32/xy-forever/workspaces/opxy-121/sub/workspace.xy"));
    CHECK(!file_allowed("/yaffs2/projects/workspace.xy"));
    CHECK(!file_allowed("/yaffs2/xy-forever/workspaces/opxy-121/workspace.xy"));
    CHECK(!file_allowed("/yaffs2/bootloader.dev"));
}

TEST_CASE("workspace: a_converge doubt_workspace decision") {
    Record active = parsed(
        "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"active\",\"entry\":\"opxy-121\"}\n");
    Record park = parsed(
        "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"parking\",\"from\":\"opxy-121\",\"to\":\"mods-a\"}\n");
    Record rest = parsed(
        "{\"schema\":\"xy-forever.workspace-state\",\"schema_version\":1,\"state\":\"restoring\",\"from\":\"opxy-121\",\"to\":\"mods-a\"}\n");
    Record invalid;
    clear(invalid);

    // Enabled + live + active matching default -> zero doubt (fast path).
    CHECK(!needs_converge(true, true, active, "opxy-121"));
    // Enabled + active for another entry -> doubt.
    CHECK(needs_converge(true, true, active, "mods-a"));
    // Enabled + .old-only (live_present == false) even if active matches -> doubt (publish live file).
    CHECK(needs_converge(true, false, active, "opxy-121"));
    // Enabled + parking/restoring/invalid -> doubt.
    CHECK(needs_converge(true, true, park, "opxy-121"));
    CHECK(needs_converge(true, true, rest, "mods-a"));
    CHECK(needs_converge(true, false, invalid, "opxy-121"));
    // Disabled -> never doubt.
    CHECK(!needs_converge(false, false, invalid, "opxy-121"));
    CHECK(!needs_converge(false, true, active, "mods-a"));
    CHECK(!needs_converge(false, true, park, "opxy-121"));
}
