// target/boot/catalog.hpp: the catalog round trip and corruption rejection.
#include "doctest.h"
#include "boot/catalog.hpp"
#include <initializer_list>
#include <string.h>
#include <utility>
using namespace xyf;

namespace {
static library::Library lib;
static uint8_t buffer[catalog::max_bytes];
static catalog::Catalog cat;
}  // namespace

TEST_CASE("catalog round trip and corruption") {
    lib.count = 3;
    strcpy(lib.entries[0].id, "granular");
    strcpy(lib.entries[0].info.name, "open-xy: granular");
    lib.entries[0].info.kind = store::kind_open_xy;
    lib.entries[0].usable = true;
    lib.entries[0].has_info = lib.entries[0].image_present = true;
    lib.entries[0].info.bytes = 2373336;
    strcpy(lib.entries[1].id, "noimage");
    strcpy(lib.entries[1].info.name, "noimage");
    strcpy(lib.entries[2].id, "opxy-121");
    strcpy(lib.entries[2].info.name, "OP-XY 1.2.1");
    strcpy(lib.entries[2].info.version, "1.2.1+0");
    lib.entries[2].info.kind = store::kind_official;
    lib.entries[2].usable = true;
    strcpy(lib.state.default_id, "opxy-121");

    REQUIRE(catalog::encode(lib, buffer, 10) == 0);
    const uint32_t n = catalog::encode(lib, buffer, sizeof(buffer));
    REQUIRE(n == catalog::header_bytes + 3 * sizeof(catalog::Item) + 4);
    REQUIRE((catalog::decode(buffer, n, cat) && cat.count == 3 && cat.default_index == 2));
    REQUIRE(
        (!strcmp(cat.items[0].name, "open-xy: granular") && cat.items[0].image_kib == 2318 && cat.items[0].flags == 1));
    REQUIRE((!strcmp(cat.items[2].version, "1.2.1+0") && cat.items[2].kind == store::kind_official));
    // The image's size: rounded up, 0 when it is not known or does not fit (never wrapped).
    REQUIRE((cat.items[1].image_kib == 0 && cat.items[2].image_kib == 0));
    for (const auto& [bytes, kib] :
         {std::pair(0u, 0u), std::pair(1u, 1u), std::pair(65535u << 10, 65535u), std::pair((65535u << 10) + 1, 0u),
          std::pair(65537u << 10, 0u), std::pair(0xffffffffu, 0u)}) {
        lib.entries[0].info.bytes = bytes;
        REQUIRE((catalog::decode(buffer, catalog::encode(lib, buffer, sizeof(buffer)), cat) &&
                 cat.items[0].image_kib == kib));
    }
    lib.entries[0].info.bytes = 2373336;
    lib.entries[0].image_present = false; // no os.ldr: its manifest's size is no file's
    REQUIRE(
        (catalog::decode(buffer, catalog::encode(lib, buffer, sizeof(buffer)), cat) && cat.items[0].image_kib == 0));
    lib.entries[0].image_present = true;
    // Whether an Open-XY loads mods from files: yes, no or not known.
    for (const auto& [loader, flag] :
         {std::pair(store::loader_yes, catalog::flag_loader), std::pair(store::loader_no, catalog::flag_no_loader),
          std::pair(store::loader_unknown, uint8_t(0))}) {
        lib.entries[0].info.loader = loader;
        REQUIRE((catalog::decode(buffer, catalog::encode(lib, buffer, sizeof(buffer)), cat) &&
                 cat.items[0].flags == (catalog::flag_usable | flag)));
    }
    // An entry whose content is not installed (os.ldr there): flag 8, not usable, its own row text;
    // without an os.ldr it stays "missing os.ldr".
    lib.entries[0].usable = false;
    lib.entries[0].content_missing = lib.entries[0].image_present = true;
    lib.entries[1].content_missing = true;
    const uint32_t m = catalog::encode(lib, buffer, sizeof(buffer));
    REQUIRE((catalog::decode(buffer, m, cat) && cat.items[0].flags == catalog::flag_content_missing &&
             cat.items[1].flags == 0));
    lib.entries[0].usable = true;
    lib.entries[0].content_missing = false;
    lib.entries[1].content_missing = false;
    REQUIRE(catalog::encode(lib, buffer, sizeof(buffer)) == n);
    lib.entries[0].invalid_record = true;
    lib.entries[0].usable = false;
    REQUIRE(catalog::decode(buffer, catalog::encode(lib, buffer, sizeof(buffer)), cat));
    REQUIRE(cat.items[0].flags == catalog::flag_invalid_record);
    lib.entries[0].invalid_record = false;
    lib.entries[0].usable = true;
    REQUIRE(catalog::encode(lib, buffer, sizeof(buffer)) == n);

    // Every single-byte corruption is rejected (CRC or structure).
    for (uint32_t i = 0; i != n; ++i) {
        buffer[i] ^= 0x41;
        REQUIRE((!catalog::decode(buffer, n, cat) && cat.count == 0));
        buffer[i] ^= 0x41;
    }
    REQUIRE(
        (!catalog::decode(buffer, n - 1, cat) && !catalog::decode(buffer, n + 1, cat) && !catalog::decode(0, n, cat)));
    // No default, empty library.
    lib.state.default_id[0] = 0;
    lib.count = 0;
    const uint32_t empty = catalog::encode(lib, buffer, sizeof(buffer));
    REQUIRE((empty == catalog::header_bytes + 4 && catalog::decode(buffer, empty, cat) && cat.count == 0 &&
             cat.default_index == 0xffffffffu));
}
