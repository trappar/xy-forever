#ifndef XYF_FAT_VOLUME_HPP
#define XYF_FAT_VOLUME_HPP
#include <stdint.h>
// The stock OS's user volume, /fat32 (docs/hardware/fat32.md), through ChaN's FatFs (third_party/fatfs) over
// the eMMC sectors of native/fat_region.hpp. One volume, one caller at a time: on the device only processor A
// calls it, from its own loop, which also makes every yaffs access, so the two never interleave on the
// controller (the 1.2.1 bootloader installs no RSI locks). Host-tested (tests/native/fat_volume_test.cpp).
//
// Paths are "/fat32" or "/fat32/<names>" (UTF-8). Results: >= 0 done, else minus one of Error (the device's
// errno numbers, as A's stock posix layer and B's file client use them).
//
// Writes: never at mount (it reads the boot sector and FSINFO only), never a format (f_mkfs is compiled only in
// the host tests' build), only by a write, close of a written file, make_folder, remove_* and rename. FatFs keeps
// no other state to flush: after close of every written file (detach does it) the volume is consistent.
// XYF_FAT_READ_ONLY compiles FatFs without its writing functions; every change then answers e_rofs.
namespace xyf_core { namespace fat {
enum Error : int {
    e_noent = 2,
    e_io = 5,
    e_badf = 9,
    e_access = 13,
    e_exist = 17,
    e_xdev = 18,
    e_notdir = 20,
    e_isdir = 21,
    e_inval = 22,
    e_mfile = 24,
    e_nospc = 28,
    e_rofs = 30,
    e_notempty = 93   // the device's yaffs number (B's file_client::enotempty)
};
// The eMMC sector calls. physical: an eMMC sector inside fat_region (checked before each call); buffer: 32-byte
// aligned, count <= max_run sectors. write 0: read-only. true: done.
struct SectorIo {
    void* context;
    bool (*read)(void* context, uint32_t physical, uint8_t* buffer, uint32_t count);
    bool (*write)(void* context, uint32_t physical, const uint8_t* buffer, uint32_t count);
};
static const uint32_t max_run = 8;                 // sectors per SectorIo call (the bounce buffer)
static const uint32_t max_files = 4, max_folders = 4;
static const uint32_t max_name = 255;              // UTF-8 bytes
struct Info {
    uint32_t folder, size, attributes;             // attributes: FatFs AM_* (1 read-only, 0x10 folder)
    uint16_t date, time;                           // FAT date and time
    char name[max_name + 1];                       // next(): the entry's name; stat(): empty
};
// "/fat32" is the volume's root: true when path is it or below it (rest: FatFs's path, from its first '/';
// "" for the root itself).
bool local_path(const char* path, const char*& rest);
// #508: the only /fat32 paths A's own code (boot-time workspace convergence) may use, matched without ASCII case
// (FAT's names are not cased): /fat32/projects/workspace.xy and .oxy (the OS's open workspace) and anything below
// /fat32/xy-forever/workspaces/ (the parked ones). MTP is not bound by it: the user storage is the whole volume.
bool convergence_path(const char* path);
// The volume's sector calls; unmounts first. No call reaches storage before attach.
void attach(const SectorIo& io);
// Closes every file and folder (flushing written files), then unmounts. Nothing is written after it.
void detach();
// Mounts on first use (each call below does it): 0, or e_io when the region holds no FAT volume (never formats).
int mount();
bool mounted();
int stat(const char* path, Info& out);
// flags as the stock posix open (the stock FAT provider 889f0ca4): flags & 3 is 0 read, 1 write, 2 both;
// 0x100 create (with 0x200: truncate, else open or create), 0x8 append. A handle 0..max_files - 1.
static const uint32_t o_write = 1, o_both = 2, o_append = 0x8, o_create = 0x100, o_truncate = 0x200;
int open(const char* path, uint32_t flags);
int read(int file, void* out, uint32_t count);           // bytes read (0: the end)
int write(int file, const void* data, uint32_t count);   // bytes written (fewer: the volume is full)
int seek(int file, int32_t offset, int whence);          // whence 0 set, 1 current, 2 end: the new position
int close(int file);
int open_folder(const char* path);                       // a handle 0..max_folders - 1
int next(int folder, Info& out);                         // 1 an entry (name set), 0 the end
int close_folder(int folder);
int make_folder(const char* path);
int remove_file(const char* path);                       // a file only (e_isdir)
int remove_folder(const char* path);                     // an empty folder only (e_notdir, e_notempty)
// Never replaces: e_exist when to exists. A folder can't move into itself (e_inval). One FatFs f_rename: the
// new entry is written before the old one is removed, so a power cut between them leaves both names on the
// same clusters (docs/hardware/fat32.md); never neither.
int rename(const char* from, const char* to);
// sector_bytes, the volume's data sectors, the free ones (FSINFO's count, else one scan of the whole FAT, 8 MiB
// at most; 0 in the read-only build).
int space(uint32_t& sector_bytes, uint32_t& sectors, uint32_t& free_sectors);
uint32_t open_count();                                   // files and folders open
#if defined(XYF_FAT_MKFS)
// Host tests and the simulator only (the device never formats): a new volume over the attached sectors, laid out
// as the device's (an MBR, one FAT32 partition from sector 63, 32 KiB clusters). Detached after.
int format();
#endif

// The stock posix layer's records (pure), as the stock 1.2.1 FAT provider writes them (stat 889f00c0, readdir
// 889f11e6) and B's file client reads them (file_client.hpp): the stat record (record_bytes: mode +8 = 0x4000
// folder or 0x8000 file | 0x1b6, 0x124 read-only; size +0x1c, mtime +0x2c, ctime +0x30, the rest 0) and the
// readdir entry (entry_bytes: d_reclen +8, d_type +10 = 4 folder, 8 file, the NUL-ended name +11, the rest 0).
static const uint32_t record_bytes = 0x34, entry_bytes = 0x10c;
void stat_record(const Info& info, uint8_t* out);
void entry_record(const Info& info, uint8_t* out);
// A FAT date and time (local, 2 s steps) as seconds since 1970 (no time zone: the OS keeps none). 0 for no date.
uint32_t unix_time(uint16_t date, uint16_t time);
}}
#endif
