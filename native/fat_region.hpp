#ifndef XYF_FAT_REGION_HPP
#define XYF_FAT_REGION_HPP
#include <stdint.h>
// Where the stock OS's /fat32 lives on the eMMC user area (docs/hardware/fat32.md; OS 1.2.1 fat_diskio.cpp):
// one disk of volume_sectors 512-byte sectors, its logical sector L at eMMC sector L + offset when
// L < split (8d4f9b40), else at L itself. So it fills eMMC sectors [first, end), its sector 0 at offset,
// its last (volume_sectors - split) sectors just below that. Read on the device (2026-12-20): sector 0 is an MBR
// whose one partition (FAT32, type 0x0c) starts at 63 and runs to the disk's end; FatFs follows it. yaffs (blocks
// 0..0x11ff of 1024 sectors) ends at yaffs_end, far below first. Pure, freestanding, host-tested
// (tests/native/fat_volume_test.cpp).
//
// Every sector XY Forever's FAT layer reads or writes goes through map(): a run that leaves the volume, or
// crosses split, is refused (the caller splits it with run()), and a mapped run is checked against [first, end)
// again (inside()) right before the eMMC call, so no bug above it can reach yaffs or the boot partitions.
namespace xyf_core { namespace fat_region {
// Always inlined: the build's call audit takes a call through an address kept in a register as unresolved.
#define XYF_FAT_REGION_INLINE inline __attribute__((always_inline))
static const uint32_t volume_sectors = 0x1000000u;   // ioctl GET_SECTOR_COUNT (8d4f9c60)
static const uint32_t split = 0xcf8000u;             // logical sectors below it are moved up by offset
static const uint32_t offset = 0x1000000u;           // the eMMC sector of the disk's sector 0 (the MBR)
static const uint32_t first = 0xcf8000u, end = 0x1cf8000u;   // end: the OS's EMMC_SECTOR_COUNT
static const uint32_t yaffs_end = 0x480000u;
static const uint32_t sector_bytes = 512;
static_assert(first == split && end == split + offset && end - first == volume_sectors, "one contiguous region");
static_assert(yaffs_end <= first, "the region lies above yaffs");

// The eMMC run [physical, physical + count) lies inside the region (count >= 1).
XYF_FAT_REGION_INLINE bool inside(uint32_t physical, uint32_t count) {
    return count && physical >= first && physical < end && count <= end - physical;
}
// The sectors from logical sector on that one eMMC run can hold, at most count (0: sector is outside the volume).
XYF_FAT_REGION_INLINE uint32_t run(uint32_t sector, uint32_t count) {
    if (sector >= volume_sectors) return 0;
    const uint32_t edge = sector < split ? split : volume_sectors;
    return count < edge - sector ? count : edge - sector;
}
// Logical run [sector, sector + count) to its eMMC sector; false (physical untouched) when the run is empty,
// leaves the volume or crosses split.
XYF_FAT_REGION_INLINE bool map(uint32_t sector, uint32_t count, uint32_t& physical) {
    if (!count || run(sector, count) != count) return false;
    const uint32_t at = sector < split ? sector + offset : sector;
    if (!inside(at, count)) return false;
    physical = at;
    return true;
}
}}
#endif
