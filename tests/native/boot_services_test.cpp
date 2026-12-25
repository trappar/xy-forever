// target/platform/boot_services.hpp: the loader path rules.
#include "doctest.h"
#include "platform/boot_services.hpp"
#include <string.h>
using namespace xy_forever::services;

namespace {
static void path_tests() {
    const char* bad[] = {0,
                         "",
                         "a.ldr",
                         "/os.ldr",
                         "/yaffs2/xy-forever/",
                         "/yaffs2/xy-forever/../os.ldr",
                         "/yaffs2/xy-forever/./os.ldr",
                         "/yaffs2/xy-forever//a.ldr",
                         "/yaffs2/xy-foreverx/a.ldr",
                         "/yaffs2/chained-loader/a.ldr",
                         "/yaffs2/xy-forever/a\\b.ldr",
                         "/yaffs2/xy-forever/a:b.ldr",
                         "/yaffs2/xy-forever/a\nb.ldr"};
    for (unsigned i = 0; i != sizeof(bad) / sizeof(bad[0]); ++i) REQUIRE(!loader_path(bad[i]));
    REQUIRE(loader_path("/yaffs2/xy-forever/generations/001/payload/os.ldr"));
    const char* xyf_bad[] = {"/yaffs2/xy-forever/",   "/yaffs2/xy-forever/../os.ldr", "/yaffs2/xy-foreverx/a",
                             "/yaffs2/xy-forever//a", "/yaffs2/xy-forever/a:b",       "/yaffs2/xy/a",
                             "/xy-forever/state.txt"};
    for (unsigned i = 0; i != sizeof(xyf_bad) / sizeof(xyf_bad[0]); ++i) REQUIRE(!loader_path(xyf_bad[i]));
    REQUIRE(loader_path("/yaffs2/xy-forever/state.txt"));
    REQUIRE(loader_path("/yaffs2/xy-forever/firmware/opxy-121/os.ldr"));
    char long_path[300];
    memset(long_path, 'a', sizeof(long_path));
    long_path[299] = 0;
    REQUIRE(!loader_path(long_path));
    // A's direct reads: the loader's folder the OS's catalog and Open-XY's core, nothing else beside them
    REQUIRE((read_path("/yaffs2/xy-forever/state.txt") && read_path("/yaffs2/content/op1_factory.json") &&
             read_path("/yaffs2/open-xy/core.xymod")));
    const char* other[] = {"/yaffs2/content/op1_factory.json.part", "/yaffs2/content/op1_factory.jso",
                           "/yaffs2/content/presets/x.json",        "/yaffs2/os.ldr",
                           "/yaffs2/open-xy/settings.json",         0};
    for (const char* path : other) REQUIRE(!read_path(path));
}
}  // namespace

TEST_CASE("loader namespace paths") { path_tests(); }
