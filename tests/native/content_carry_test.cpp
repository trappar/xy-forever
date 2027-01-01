// the Content page's rows across a rescan (target/menu/usb_menu_pack_list.cpp content_carry, cut from the
// source
// at build time): a pack still listed keeps the name and facts it showed, at its new place, while they are read again;
// a new one shows its file's name until read.
#include "doctest.h"
#include "content/pack_plan.hpp"
#include <stdio.h>
#include <string.h>
namespace {
namespace xpk = xyf::packs;
namespace xt = xyf_core::text;
typedef uint32_t U32;
#include "content_row.inc"
ContentRow old[xpk::max_packs], rows[xpk::max_packs];
xpk::Index by_name;
#include "content_carry.inc"
void put(xpk::Actual& a, uint8_t kind, const char* id) {
    xpk::Pack& p = a.packs[a.count++];
    memset(&p, 0, sizeof(p));
    p.kind = kind;
    snprintf(p.id, sizeof(p.id), "%s", id);
}
void named(U32 i, const char* name, U32 bytes) {
    ContentRow& r = old[i];
    snprintf(r.name, sizeof(r.name), "%s", name);
    r.bytes = bytes;
    r.read = 1;
    r.keyed = 1;
}
} // namespace

TEST_CASE("A rescan keeps each listed pack's name at its new place") {
    memset(old, 0, sizeof(old));
    static xpk::Actual was, now;
    was.count = now.count = 0;
    put(was, xpk::k_retained, "dc");
    put(was, xpk::k_archive, "opxy_content_snaps_1_0_0.tfw");
    put(was, xpk::k_archive, "opxy_content_odd_1_0_0.tfw");
    named(0, "Douglas Carr", 900);
    named(1, "Snaps", 500);
    old[2].read = 2; // could not be read: read again, by its file's name
    snprintf(old[2].name, sizeof(old[2].name), "opxy_content_odd_1_0_0.tfw");
    // A .tfw arrived over MTP and lists first; the rest moved down one.
    put(now, xpk::k_archive, "opxy_content_mk_1_0_0.tfw");
    put(now, xpk::k_retained, "dc");
    put(now, xpk::k_archive, "opxy_content_snaps_1_0_0.tfw");
    put(now, xpk::k_archive, "opxy_content_odd_1_0_0.tfw");
    content_carry(was, old, now, rows, by_name);
    const ContentRow* r = rows;
    CHECK(!strcmp(r[0].name, "opxy_content_mk_1_0_0.tfw"));
    CHECK((r[0].read == 0 && r[0].bytes == 0));
    CHECK(!strcmp(r[1].name, "Douglas Carr"));
    CHECK(r[1].bytes == 900);
    CHECK(!strcmp(r[2].name, "Snaps"));
    CHECK(r[2].bytes == 500);
    CHECK(!strcmp(r[3].name, "opxy_content_odd_1_0_0.tfw"));
    for (U32 i = 0; i != now.count; ++i) CHECK((r[i].read == 0 && r[i].keyed == 0)); // every one read again
}

TEST_CASE("A pack turned on keeps its name; a .tfw never takes a folder's") {
    memset(old, 0, sizeof(old));
    static xpk::Actual was, now;
    was.count = now.count = 0;
    put(was, xpk::k_retained, "snaps");
    put(was, xpk::k_archive, "dc");
    named(0, "Snaps", 500);
    named(1, "Douglas Carr", 900);
    put(now, xpk::k_enabled, "snaps"); // the plan moved it into content/dlc: the same pack
    put(now, xpk::k_retained, "dc");   // a folder named as the .tfw was: its own facts
    content_carry(was, old, now, rows, by_name);
    CHECK((!strcmp(rows[0].name, "Snaps") && rows[0].bytes == 500));
    CHECK((!strcmp(rows[1].name, "dc") && rows[1].bytes == 0));
}
