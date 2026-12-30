// native/fat_region.hpp and native/fat_volume.cpp: the /fat32 region's mapping and bounds, and FatFs over it,
// on an emulated eMMC (only the sectors ever written are kept). The volume is made with fat::format (f_mkfs),
// compiled into this build only (XYF_FAT_MKFS); the device build has no format.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "doctest.h"
#include "fat_region.hpp"
#define XYF_FAT_MKFS 1
#include "fat_volume.hpp"
#include "../../third_party/fatfs/ff.h"
#include "../../third_party/fatfs/diskio.h"

namespace fr = xyf_core::fat_region;
namespace fat = xyf_core::fat;

namespace {
struct Emmc {
    std::map<uint32_t, std::array<uint8_t, 512>> sectors;   // absent: zero
    std::vector<std::pair<uint32_t, uint32_t>> reads, writes;  // (physical, count) of each call
    bool fail = false;
    size_t cut_after = SIZE_MAX;   // writes until the power goes: none lands after
};
Emmc emmc;
bool emmc_read(void*, uint32_t physical, uint8_t* out, uint32_t count) {
    REQUIRE(fr::inside(physical, count));
    REQUIRE(count <= fat::max_run);
    REQUIRE(reinterpret_cast<uintptr_t>(out) % 32 == 0);
    emmc.reads.push_back({physical, count});
    if (emmc.fail) return false;
    for (uint32_t i = 0; i != count; ++i) {
        const auto s = emmc.sectors.find(physical + i);
        if (s == emmc.sectors.end()) std::memset(out + 512 * i, 0, 512);
        else std::memcpy(out + 512 * i, s->second.data(), 512);
    }
    return true;
}
bool emmc_write(void*, uint32_t physical, const uint8_t* data, uint32_t count) {
    REQUIRE(fr::inside(physical, count));
    REQUIRE(count <= fat::max_run);
    REQUIRE(reinterpret_cast<uintptr_t>(data) % 32 == 0);
    emmc.writes.push_back({physical, count});
    if (emmc.fail || emmc.writes.size() > emmc.cut_after) return false;
    for (uint32_t i = 0; i != count; ++i) {
        std::array<uint8_t, 512> s;
        std::memcpy(s.data(), data + 512 * i, 512);
        bool zero = true;
        for (uint8_t b : s) zero = zero && !b;
        if (zero) emmc.sectors.erase(physical + i);
        else emmc.sectors[physical + i] = s;
    }
    return true;
}
const fat::SectorIo io = {nullptr, emmc_read, emmc_write};

// A fresh emulated eMMC holding an empty FAT32 volume, attached and not yet mounted.
void format() {
    emmc = Emmc();
    fat::attach(io);
    REQUIRE(fat::format() == 0);   // as the device: an MBR with one FAT32 partition
    fat::attach(io);
    emmc.reads.clear();
    emmc.writes.clear();
}
void put(const char* path, const std::string& text) {
    const int f = fat::open(path, fat::o_write | fat::o_create | fat::o_truncate);
    REQUIRE(f >= 0);
    REQUIRE(fat::write(f, text.data(), uint32_t(text.size())) == int(text.size()));
    REQUIRE(fat::close(f) == 0);
}
std::string get(const char* path) {
    const int f = fat::open(path, 0);
    REQUIRE(f >= 0);
    std::string out;
    char buffer[100];
    for (int n; (n = fat::read(f, buffer, sizeof buffer)) > 0;) out.append(buffer, size_t(n));
    REQUIRE(fat::close(f) == 0);
    return out;
}
}

TEST_CASE("fat_region maps the volume onto eMMC sectors 0xcf8000..0x1cf7fff, rotated, and nothing else") {
    uint32_t p = 0;
    REQUIRE(fr::map(0, 1, p));
    CHECK(p == 0x1000000u);   // the MBR (the device's: one FAT32 partition from 63)
    REQUIRE(fr::map(fr::split - 1, 1, p));
    CHECK(p == 0x1cf7fffu);
    REQUIRE(fr::map(fr::split, 1, p));
    CHECK(p == 0xcf8000u);
    REQUIRE(fr::map(fr::volume_sectors - 1, 1, p));
    CHECK(p == 0xffffffu);
    p = 7;
    CHECK_FALSE(fr::map(fr::split - 1, 2, p));           // crosses split: the caller splits it
    CHECK_FALSE(fr::map(fr::volume_sectors - 1, 2, p));  // leaves the volume
    CHECK_FALSE(fr::map(fr::volume_sectors, 1, p));
    CHECK_FALSE(fr::map(0xffffffffu, 2, p));
    CHECK_FALSE(fr::map(0, 0, p));
    CHECK(p == 7);
    CHECK(fr::run(fr::split - 3, 8) == 3);
    CHECK(fr::run(fr::split, 8) == 8);
    CHECK(fr::run(fr::volume_sectors - 2, 8) == 2);
    CHECK(fr::run(fr::volume_sectors, 8) == 0);
    CHECK_FALSE(fr::inside(fr::first - 1, 1));
    CHECK_FALSE(fr::inside(fr::yaffs_end - 1, 1));
    CHECK_FALSE(fr::inside(fr::end, 1));
    CHECK_FALSE(fr::inside(fr::end - 1, 2));
    CHECK_FALSE(fr::inside(fr::first, 0));
    CHECK(fr::inside(fr::end - 1, 1));
    CHECK(fr::inside(fr::first, fr::volume_sectors));
}

TEST_CASE("a run across split becomes two eMMC calls, each inside the region") {
    emmc = Emmc();
    fat::attach(io);
    std::vector<uint8_t> out(4 * 512);
    REQUIRE(disk_read(0, out.data() + 0, fr::split - 2, 4) == RES_OK);
    REQUIRE(emmc.reads.size() == 2);
    CHECK(emmc.reads[0] == std::make_pair(fr::split - 2 + fr::offset, 2u));
    CHECK(emmc.reads[1] == std::make_pair(fr::split, 2u));
    CHECK(disk_read(0, out.data(), fr::volume_sectors - 1, 2) == RES_PARERR);
    CHECK(disk_write(0, out.data(), fr::volume_sectors, 1) == RES_PARERR);
    CHECK(emmc.writes.empty());
    fat::detach();
}

TEST_CASE("no volume: mount fails and nothing is written (never a format)") {
    emmc = Emmc();
    fat::attach(io);
    CHECK(fat::mount() == -fat::e_io);
    fat::Info info;
    CHECK(fat::stat("/fat32/projects", info) == -fat::e_io);
    CHECK(emmc.writes.empty());
    CHECK_FALSE(emmc.reads.empty());
    fat::detach();
}

TEST_CASE("mounting, listing and reading write nothing") {
    format();
    REQUIRE(fat::make_folder("/fat32/projects") == 0);
    put("/fat32/projects/workspace.xy", "song");
    fat::detach();
    fat::attach(io);
    emmc.writes.clear();
    REQUIRE(fat::mount() == 0);
    fat::Info info;
    REQUIRE(fat::stat("/fat32/projects/workspace.xy", info) == 0);
    CHECK(info.folder == 0);
    CHECK(info.size == 4);
    CHECK(get("/fat32/projects/workspace.xy") == "song");
    const int d = fat::open_folder("/fat32/projects");
    REQUIRE(d >= 0);
    REQUIRE(fat::next(d, info) == 1);
    CHECK(std::string(info.name) == "workspace.xy");
    CHECK(fat::next(d, info) == 0);
    CHECK(fat::close_folder(d) == 0);
    uint32_t bytes = 0, sectors = 0, free_sectors = 0;
    REQUIRE(fat::space(bytes, sectors, free_sectors) == 0);
    CHECK(bytes == 512);
    CHECK(free_sectors < sectors);
    fat::detach();
    CHECK(emmc.writes.empty());
}

TEST_CASE("files and folders: long names, no replacing rename, folder rules") {
    format();
    fat::Info info;
    CHECK(fat::stat("/fat32", info) == 0);   // the root
    CHECK(info.folder == 1);
    REQUIRE(fat::make_folder("/fat32/samples") == 0);
    CHECK(fat::make_folder("/fat32/samples") == -fat::e_exist);
    put("/fat32/samples/a long name, with spaces.wav", std::string(5000, 'x'));
    REQUIRE(fat::stat("/fat32/samples/a long name, with spaces.wav", info) == 0);
    CHECK(info.size == 5000);
    put("/fat32/samples/b.wav", "b");
    // rename never replaces
    CHECK(fat::rename("/fat32/samples/b.wav", "/fat32/samples/a long name, with spaces.wav") == -fat::e_exist);
    CHECK(get("/fat32/samples/b.wav") == "b");
    REQUIRE(fat::rename("/fat32/samples/b.wav", "/fat32/c.wav") == 0);
    CHECK(fat::stat("/fat32/samples/b.wav", info) == -fat::e_noent);
    CHECK(get("/fat32/c.wav") == "b");
    // folders
    REQUIRE(fat::make_folder("/fat32/samples/sub") == 0);
    CHECK(fat::rename("/fat32/samples", "/fat32/samples/sub/x") == -fat::e_inval);
    CHECK(fat::rename("/fat32/c.wav", "/yaffs2/c.wav") == -fat::e_xdev);
    CHECK(fat::remove_folder("/fat32/samples") == -fat::e_notempty);
    CHECK(fat::remove_file("/fat32/samples/sub") == -fat::e_isdir);
    CHECK(fat::remove_folder("/fat32/c.wav") == -fat::e_notdir);
    CHECK(fat::remove_folder("/fat32") == -fat::e_access);
    REQUIRE(fat::remove_folder("/fat32/samples/sub") == 0);
    CHECK(fat::open("/fat32/samples", 0) == -fat::e_isdir);
    CHECK(fat::open_folder("/fat32/c.wav") == -fat::e_notdir);
    CHECK(fat::open("/fat32/none", 0) == -fat::e_noent);
    // paths outside the volume, and dot names
    CHECK(fat::stat("/fat320/x", info) == -fat::e_noent);
    CHECK(fat::stat("/fat32/../yaffs2", info) == -fat::e_noent);
    CHECK(fat::stat("/yaffs2/x", info) == -fat::e_noent);
    // seek
    const int f = fat::open("/fat32/samples/a long name, with spaces.wav", 0);
    REQUIRE(f >= 0);
    CHECK(fat::seek(f, 4990, 0) == 4990);
    CHECK(fat::seek(f, -5, 1) == 4985);
    CHECK(fat::seek(f, -1, 2) == 4999);
    CHECK(fat::seek(f, -6000, 2) == -fat::e_inval);
    char c = 0;
    CHECK(fat::read(f, &c, 1) == 1);
    CHECK(c == 'x');
    CHECK(fat::close(f) == 0);
    CHECK(fat::close(f) == -fat::e_badf);
    CHECK(fat::open_count() == 0);
    fat::detach();
    // every eMMC access stayed in the region (the I/O callbacks require it); an MBR, its partition FAT32
    const auto mbr = emmc.sectors.find(fr::offset);
    REQUIRE(mbr != emmc.sectors.end());
    CHECK(mbr->second[0x1c2] == 0x0c);
    const uint32_t start = mbr->second[0x1c6] | mbr->second[0x1c7] << 8 | mbr->second[0x1c8] << 16;
    uint32_t at = 0;
    REQUIRE(fr::map(start, 1, at));
    const auto boot = emmc.sectors.find(at);
    REQUIRE(boot != emmc.sectors.end());
    CHECK(boot->second[510] == 0x55);
    CHECK(boot->second[511] == 0xaa);
    CHECK(std::memcmp(boot->second.data() + 82, "FAT32   ", 8) == 0);
    for (const auto& s : emmc.sectors) CHECK(fr::inside(s.first, 1));
}

TEST_CASE("end_rename ends a rename cut after any of its writes: one name, the whole file") {
    const char *from = "/fat32/parked/workspace.xy", *to = "/fat32/user/OP-XY 1.2.1 workspace.xy";
    const std::string song(100000, 's');
    format();
    REQUIRE((fat::make_folder("/fat32/parked") == 0 && fat::make_folder("/fat32/user") == 0));
    put(from, song);
    fat::detach();
    const auto sectors = emmc.sectors;
    fat::Info info;
    size_t both_after = 0, writes = 0;
    for (size_t cut = 0; cut <= writes; ++cut) {
        CAPTURE(cut);
        emmc = Emmc();
        emmc.sectors = sectors;
        emmc.cut_after = cut;
        fat::attach(io);
        const int cut_rename = fat::rename(from, to);
        writes = emmc.writes.size();
        fat::detach();
        CHECK((cut_rename == 0) == (writes <= cut));
        emmc.cut_after = SIZE_MAX;
        fat::attach(io);
        const bool old_name = fat::stat(from, info) == 0, new_name = fat::stat(to, info) == 0;
        CHECK((old_name || new_name));
        if (old_name && new_name) {
            both_after = cut;
            CHECK((fat::rename(from, to) == -fat::e_exist && fat::end_rename(from, to) == 0));
        } else CHECK(fat::rename(from, to) == (old_name ? 0 : -fat::e_noent));
        CHECK(fat::stat(from, info) == -fat::e_noent);
        put("/fat32/next", std::string(100000, 'n'));   // takes free clusters: none of the file's
        CHECK(get(to) == song);
        fat::detach();
    }
    REQUIRE(both_after != 0);
    // written again under the old name since: two files, both kept
    emmc = Emmc();
    emmc.sectors = sectors;
    emmc.cut_after = both_after;
    fat::attach(io);
    fat::rename(from, to);
    fat::detach();
    emmc.cut_after = SIZE_MAX;
    fat::attach(io);
    const std::string longer(200000, 'l');
    const int f = fat::open(from, fat::o_write);
    REQUIRE((f >= 0 && fat::write(f, longer.data(), uint32_t(longer.size())) == int(longer.size()) && !fat::close(f)));
    CHECK(fat::end_rename(from, to) == -fat::e_exist);
    CHECK(get(from) == longer);
    fat::detach();
    // two empty files share no cluster: two files
    format();
    put("/fat32/a", "");
    put("/fat32/b", "");
    CHECK(fat::end_rename("/fat32/a", "/fat32/b") == -fat::e_exist);
    fat::detach();
}

TEST_CASE("an open file can't be removed or renamed, and a failed eMMC call is an error") {
    format();
    put("/fat32/a", "a");
    const int f = fat::open("/fat32/a", 0);
    REQUIRE(f >= 0);
    CHECK(fat::remove_file("/fat32/a") == -fat::e_access);
    CHECK(fat::rename("/fat32/a", "/fat32/b") == -fat::e_access);
    CHECK(fat::close(f) == 0);
    fat::detach();
    fat::attach(io);
    emmc.fail = true;
    fat::Info info;
    CHECK(fat::stat("/fat32/a", info) == -fat::e_io);
    fat::detach();
}

TEST_CASE("the stock posix records: stat, readdir entry, FAT times") {
    CHECK(fat::unix_time(0, 0) == 0);
    CHECK(fat::unix_time(0x21, 0) == 315532800u);                             // 1980-01-01
    CHECK(fat::unix_time(uint16_t((46 << 9) | (12 << 5) | 20), uint16_t((13 << 11) | (45 << 5) | 15)) ==
          1797774330u);                                                       // 2026-12-20 13:45:30
    CHECK(fat::unix_time(uint16_t((20 << 9) | (3 << 5) | 1), 0) == 951868800u);   // 2000-03-01 (a leap year)
    fat::Info info = {};
    info.size = 1234;
    info.date = 0x21;
    std::strcpy(info.name, "kick.wav");
    uint8_t record[fat::record_bytes], entry[fat::entry_bytes];
    fat::stat_record(info, record);
    CHECK((record[8] | record[9] << 8) == 0x81b6);
    CHECK((record[0x1c] | record[0x1d] << 8) == 1234);
    CHECK((record[0x2c] | record[0x2d] << 8 | record[0x2e] << 16 | uint32_t(record[0x2f]) << 24) == 315532800u);
    info.folder = 1;
    info.attributes = AM_DIR | AM_RDO;
    fat::stat_record(info, record);
    CHECK((record[8] | record[9] << 8) == 0x4124);
    CHECK(record[0x1c] == 0);
    fat::entry_record(info, entry);
    CHECK(entry[10] == 4);
    CHECK((entry[8] | entry[9] << 8) == 0x10c);
    CHECK(std::string(reinterpret_cast<char*>(entry + 11)) == "kick.wav");
}
