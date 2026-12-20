#include "fat_volume.hpp"
#include "fat_region.hpp"
// ChaN's FatFs R0.16 (third_party/fatfs: version, licence and local changes in its README), configured by its
// ffconf.h, compiled here as part of this file. On the device there is no libc: the copies come from
// native/memory.cpp, strchr and the two division helpers FatFs needs from below.
#if defined(__bfin__)
#include <stddef.h>
#define XYF_FATFS_FREESTANDING 1
extern "C" {
void* memcpy(void* destination, const void* source, size_t count);
void* memset(void* destination, int value, size_t count);
int memcmp(const void* first, const void* second, size_t count);
}
namespace {
const char* fat_strchr(const char* s, int c) {
    for (;; ++s) {
        if (*s == char(c)) return s;
        if (!*s) return 0;
    }
}
}
#define strchr fat_strchr
// The libgcc helpers GCC calls for FatFs's divisions by a variable (cluster size) and by a constant (the
// high half of a 32 x 32-bit product). Restoring division and a product from 16-bit halves: no 64-bit
// arithmetic, which would call libgcc again.
extern "C" unsigned long __udivsi3(unsigned long a, unsigned long b) {
    if (!b) return 0;
    unsigned long q = 0, r = 0;
    for (int i = 31; i >= 0; --i) {
        r = r << 1 | ((a >> i) & 1u);
        if (r >= b) {
            r -= b;
            q |= 1ul << i;
        }
    }
    return q;
}
extern "C" unsigned long __umulsi3_highpart(unsigned long a, unsigned long b) {
    const unsigned long al = a & 0xffffu, ah = a >> 16, bl = b & 0xffffu, bh = b >> 16;
    const unsigned long low = al * bl, mid1 = ah * bl, mid2 = al * bh;
    const unsigned long carry = ((low >> 16) + (mid1 & 0xffffu) + (mid2 & 0xffffu)) >> 16;
    return ah * bh + (mid1 >> 16) + (mid2 >> 16) + carry;
}
#endif
#include "../third_party/fatfs/ff.c"
#include "../third_party/fatfs/ffunicode.c"
#if defined(__bfin__)
#undef strchr
#endif

namespace xyf_core { namespace fat {
namespace {
// Every object below is zero-initialized data (no BSS on the device).
SectorIo io = {0, 0, 0};
bool attached = false, is_mounted = false;
FATFS volume = {};
FIL files[max_files] = {};
bool file_used[max_files] = {};
DIR folders[max_folders] = {};
bool folder_used[max_folders] = {};
// One run of sectors, 32-byte aligned for the eMMC controller's DMA.
uint8_t bounce[max_run * fat_region::sector_bytes] __attribute__((aligned(32))) = {};

int error(FRESULT r) {
    switch (r) {
    case FR_OK: return 0;
    case FR_NO_FILE:
    case FR_NO_PATH:
    case FR_INVALID_DRIVE: return -e_noent;
    case FR_INVALID_NAME:
    case FR_INVALID_PARAMETER: return -e_inval;
    case FR_DENIED:
    case FR_LOCKED: return -e_access;
    case FR_EXIST: return -e_exist;
    case FR_INVALID_OBJECT: return -e_badf;
    case FR_WRITE_PROTECTED: return -e_rofs;
    case FR_TOO_MANY_OPEN_FILES: return -e_mfile;
    default: return -e_io;   // disk error, no file system, not ready, internal
    }
}
void copy(uint8_t* to, const uint8_t* from, uint32_t n) {
    for (uint32_t i = 0; i != n; ++i) to[i] = from[i];
}
// The root: "" or only '/'.
bool is_root(const char* rest) {
    while (*rest == '/') ++rest;
    return !*rest;
}
int file_slot(int file) { return file >= 0 && uint32_t(file) < max_files && file_used[file] ? file : -1; }
int folder_slot(int folder) {
    return folder >= 0 && uint32_t(folder) < max_folders && folder_used[folder] ? folder : -1;
}
// path checked and mounted: 0 and FatFs's path in rest, else the error.
int prepare(const char* path, const char*& rest) {
    if (!local_path(path, rest)) return -e_noent;
    return mount();
}
}

bool local_path(const char* path, const char*& rest) {
    static const char root[] = "/fat32";
    if (!path) return false;
    uint32_t i = 0;
    for (; root[i]; ++i)
        if (path[i] != root[i]) return false;
    if (path[i] && path[i] != '/') return false;   // "/fat320" is another name
    // No "." or ".." name, no control byte (FatFs here has no relative paths).
    for (uint32_t k = i; path[k];) {
        if (path[k] == '/') {
            ++k;
            continue;
        }
        const uint32_t start = k;
        for (; path[k] && path[k] != '/'; ++k)
            if (uint8_t(path[k]) < 0x20 || path[k] == 0x7f) return false;
        if (path[start] == '.' && (k - start == 1 || (k - start == 2 && path[start + 1] == '.'))) return false;
    }
    rest = path + i;
    return true;
}

namespace {
// rest starts with text, ASCII case aside; the length matched, else 0.
uint32_t starts(const char* rest, const char* text) {
    uint32_t i = 0;
    for (; text[i]; ++i) {
        const char c = rest[i] >= 'A' && rest[i] <= 'Z' ? char(rest[i] + 32) : rest[i];
        if (c != text[i]) return 0;
    }
    return i;
}
}
bool convergence_path(const char* path) {
    const char* rest = 0;
    if (!local_path(path, rest)) return false;
    uint32_t n = starts(rest, "/projects/workspace.");
    if (n) {
        const uint32_t x = starts(rest + n, "xy"), o = starts(rest + n, "oxy");
        return (x && !rest[n + x]) || (o && !rest[n + o]);
    }
    n = starts(rest, "/xy-forever/workspaces/");
    return n && rest[n] && rest[n] != '/';
}

void attach(const SectorIo& sectors) {
    detach();
    io = sectors;
    attached = io.read != 0;
}
void detach() {
    for (uint32_t i = 0; i != max_files; ++i)
        if (file_used[i]) {
            f_close(&files[i]);
            file_used[i] = false;
        }
    for (uint32_t i = 0; i != max_folders; ++i)
        if (folder_used[i]) {
            f_closedir(&folders[i]);
            folder_used[i] = false;
        }
    if (is_mounted) f_mount(0, "", 0);
    is_mounted = false;
}
int mount() {
    if (is_mounted) return 0;
    if (!attached) return -e_io;
    // Reads the boot sector (and FSINFO) only. No volume there: an error, never a format.
    if (f_mount(&volume, "", 1) != FR_OK) {
        f_mount(0, "", 0);
        return -e_io;
    }
    is_mounted = true;
    return 0;
}
bool mounted() { return is_mounted; }

int stat(const char* path, Info& out) {
    const char* rest = 0;
    const int ready = prepare(path, rest);
    if (ready) return ready;
    out.name[0] = 0;
    if (is_root(rest)) {
        out.folder = 1;
        out.size = 0;
        out.attributes = AM_DIR;
        out.date = out.time = 0;
        return 0;
    }
    FILINFO info;
    const int r = error(f_stat(rest, &info));
    if (r) return r;
    out.attributes = info.fattrib;
    out.folder = info.fattrib & AM_DIR ? 1u : 0u;
    out.size = out.folder ? 0u : uint32_t(info.fsize);
    out.date = info.fdate;
    out.time = info.ftime;
    return 0;
}

int open(const char* path, uint32_t flags) {
    const char* rest = 0;
    const int ready = prepare(path, rest);
    if (ready) return ready;
    const uint32_t access = flags & 3u;
    const bool writing = access != 0;
#if defined(XYF_FAT_READ_ONLY)
    if (writing || (flags & (o_create | o_truncate | o_append))) return -e_rofs;
#endif
    if (is_root(rest)) return -e_isdir;
    uint32_t slot = 0;
    while (slot != max_files && file_used[slot]) ++slot;
    if (slot == max_files) return -e_mfile;
    BYTE mode = access == 0 ? FA_READ : access == 1 ? FA_WRITE : BYTE(FA_READ | FA_WRITE);
    if (flags & o_create) mode |= flags & o_truncate ? FA_CREATE_ALWAYS : FA_OPEN_ALWAYS;
    if (flags & o_append) mode |= FA_OPEN_APPEND;
    FRESULT r = f_open(&files[slot], rest, mode);
#if !defined(XYF_FAT_READ_ONLY)
    if (r == FR_OK && writing && (flags & o_truncate) && !(flags & o_create)) {
        r = f_truncate(&files[slot]);
        if (r != FR_OK) f_close(&files[slot]);
    }
#endif
    if (r == FR_NO_FILE) {   // FatFs's answer for a folder too
        FILINFO info;
        if (f_stat(rest, &info) == FR_OK && (info.fattrib & AM_DIR)) return -e_isdir;
    }
    if (r != FR_OK) return error(r);
    file_used[slot] = true;
    return int(slot);
}
int read(int file, void* out, uint32_t count) {
    const int i = file_slot(file);
    if (i < 0) return -e_badf;
    UINT got = 0;
    const int r = error(f_read(&files[i], out, count, &got));
    return r ? r : int(got);
}
int write(int file, const void* data, uint32_t count) {
    const int i = file_slot(file);
    if (i < 0) return -e_badf;
#if defined(XYF_FAT_READ_ONLY)
    (void)data;
    (void)count;
    return -e_rofs;
#else
    UINT put = 0;
    const int r = error(f_write(&files[i], data, count, &put));
    if (r) return r;
    return count && !put ? -e_nospc : int(put);
#endif
}
int seek(int file, int32_t offset, int whence) {
    const int i = file_slot(file);
    if (i < 0) return -e_badf;
    if (whence < 0 || whence > 2) return -e_inval;
    const uint32_t base = whence == 0 ? 0u : whence == 1 ? uint32_t(f_tell(&files[i])) : uint32_t(f_size(&files[i]));
    const uint32_t step = offset < 0 ? 0u - uint32_t(offset) : uint32_t(offset);
    if (offset < 0 && step > base) return -e_inval;
    const uint32_t at = offset < 0 ? base - step : base + step;
    if (at < (offset < 0 ? 0u : base) || at > 0x7fffffffu) return -e_inval;
    const int r = error(f_lseek(&files[i], FSIZE_t(at)));
    return r ? r : int(f_tell(&files[i]));
}
int close(int file) {
    const int i = file_slot(file);
    if (i < 0) return -e_badf;
    file_used[i] = false;
    return error(f_close(&files[i]));
}

int open_folder(const char* path) {
    const char* rest = 0;
    const int ready = prepare(path, rest);
    if (ready) return ready;
    uint32_t slot = 0;
    while (slot != max_folders && folder_used[slot]) ++slot;
    if (slot == max_folders) return -e_mfile;
    const FRESULT r = f_opendir(&folders[slot], rest);
    if (r == FR_NO_PATH) {   // FatFs's answer for a file too
        FILINFO info;
        if (f_stat(rest, &info) == FR_OK && !(info.fattrib & AM_DIR)) return -e_notdir;
    }
    if (r != FR_OK) return error(r);
    folder_used[slot] = true;
    return int(slot);
}
int next(int folder, Info& out) {
    const int i = folder_slot(folder);
    if (i < 0) return -e_badf;
    FILINFO info;
    const int r = error(f_readdir(&folders[i], &info));
    if (r) return r;
    if (!info.fname[0]) return 0;
    out.attributes = info.fattrib;
    out.folder = info.fattrib & AM_DIR ? 1u : 0u;
    out.size = out.folder ? 0u : uint32_t(info.fsize);
    out.date = info.fdate;
    out.time = info.ftime;
    uint32_t n = 0;
    for (; n != max_name && info.fname[n]; ++n) out.name[n] = info.fname[n];
    out.name[n] = 0;
    return 1;
}
int close_folder(int folder) {
    const int i = folder_slot(folder);
    if (i < 0) return -e_badf;
    folder_used[i] = false;
    return error(f_closedir(&folders[i]));
}

int make_folder(const char* path) {
    const char* rest = 0;
    const int ready = prepare(path, rest);
    if (ready) return ready;
#if defined(XYF_FAT_READ_ONLY)
    return -e_rofs;
#else
    if (is_root(rest)) return -e_exist;
    return error(f_mkdir(rest));
#endif
}
int remove_file(const char* path) {
    Info info;
    const int r = stat(path, info);
    if (r) return r;
    if (info.folder) return -e_isdir;
#if defined(XYF_FAT_READ_ONLY)
    return -e_rofs;
#else
    const char* rest = 0;
    local_path(path, rest);
    return error(f_unlink(rest));
#endif
}
int remove_folder(const char* path) {
    Info info;
    const int r = stat(path, info);
    if (r) return r;
    if (!info.folder) return -e_notdir;
    const char* rest = 0;
    local_path(path, rest);
    if (is_root(rest)) return -e_access;
    DIR dir;
    FILINFO entry;
    FRESULT f = f_opendir(&dir, rest);
    if (f == FR_OK) {
        f = f_readdir(&dir, &entry);
        f_closedir(&dir);
    }
    if (f != FR_OK) return error(f);
    if (entry.fname[0]) return -e_notempty;
#if defined(XYF_FAT_READ_ONLY)
    return -e_rofs;
#else
    return error(f_unlink(rest));
#endif
}
int rename(const char* from, const char* to) {
    const char *a = 0, *b = 0;
    if (!local_path(from, a) || !local_path(to, b)) return local_path(from, a) ? -e_xdev : -e_noent;
    const int ready = mount();
    if (ready) return ready;
    if (is_root(a) || is_root(b)) return -e_access;
    // No folder into itself (FatFs does not check): to below from.
    uint32_t n = 0;
    while (a[n] && a[n] == b[n]) ++n;
    if (!a[n] && b[n] == '/') return -e_inval;
#if defined(XYF_FAT_READ_ONLY)
    return -e_rofs;
#else
    return error(f_rename(a, b));   // FR_EXIST when to exists: never replaced
#endif
}
#if defined(XYF_FAT_MKFS)
int format() {
    if (!attached) return -e_io;
    static BYTE work[16 * 512];
    const MKFS_PARM parm = {FM_FAT32, 2, 0, 0, 32768};
    const int r = error(f_mkfs("", &parm, work, sizeof(work)));
    detach();
    return r;
}
#endif
int space(uint32_t& sector_bytes, uint32_t& sectors, uint32_t& free_sectors) {
    const int ready = mount();
    if (ready) return ready;
    sector_bytes = fat_region::sector_bytes;
    sectors = uint32_t(volume.n_fatent - 2) * volume.csize;
#if defined(XYF_FAT_READ_ONLY)
    free_sectors = 0;   // read-only FatFs keeps no free count (and nothing can be written)
#else
    DWORD clusters = 0;
    FATFS* fs = 0;
    const int r = error(f_getfree("", &clusters, &fs));
    if (r) return r;
    free_sectors = uint32_t(clusters) * fs->csize;
#endif
    return 0;
}
void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16);
    p[3] = uint8_t(v >> 24);
}
uint32_t unix_time(uint16_t date, uint16_t time) {
    if (!date) return 0;
    static const uint16_t before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const uint32_t year = 1980u + (date >> 9), month = (date >> 5) & 15u, day = date & 31u;
    if (!month || month > 12 || !day) return 0;
    uint32_t days = 3652;                                  // 1970-01-01 to 1980-01-01
    for (uint32_t y = 1980; y != year; ++y) days += (y & 3u) || y == 2100 ? 365u : 366u;
    days += before[month - 1] + day - 1;
    if (month > 2 && !(year & 3u) && year != 2100) ++days;
    return days * 86400u + (time >> 11) * 3600u + ((time >> 5) & 63u) * 60u + (time & 31u) * 2u;
}
void stat_record(const Info& info, uint8_t* out) {
    for (uint32_t i = 0; i != record_bytes; ++i) out[i] = 0;
    put32(out + 8, (info.folder ? 0x4000u : 0x8000u) | (info.attributes & AM_RDO ? 0x124u : 0x1b6u));
    put32(out + 0x1c, info.folder ? 0 : info.size);
    const uint32_t t = unix_time(info.date, info.time);
    put32(out + 0x2c, t);
    put32(out + 0x30, t);
}
void entry_record(const Info& info, uint8_t* out) {
    for (uint32_t i = 0; i != entry_bytes; ++i) out[i] = 0;
    out[8] = uint8_t(entry_bytes);
    out[9] = uint8_t(entry_bytes >> 8);
    out[10] = info.folder ? 4 : 8;
    for (uint32_t i = 0; i != max_name && info.name[i]; ++i) out[11 + i] = uint8_t(info.name[i]);
}
uint32_t open_count() {
    uint32_t n = 0;
    for (uint32_t i = 0; i != max_files; ++i) n += file_used[i];
    for (uint32_t i = 0; i != max_folders; ++i) n += folder_used[i];
    return n;
}
}}

// FatFs's disk layer (diskio.h): drive 0 only, every run mapped and bounded by fat_region before the sector call.
namespace xf = xyf_core::fat;
namespace xr = xyf_core::fat_region;
namespace {
// The sector callback, loaded right at its call (a volatile read): the build's call audit (xyf_build.py
// call_targets) accepts a call through a pointer loaded beside it, not one kept in a register across the loop.
template<class F> F beside(const F& f) { return *static_cast<const volatile F*>(&f); }
}
extern "C" DSTATUS disk_status(BYTE drive) { return drive == 0 && xf::attached ? 0 : STA_NOINIT; }
extern "C" DSTATUS disk_initialize(BYTE drive) { return disk_status(drive); }
extern "C" DRESULT disk_read(BYTE drive, BYTE* buffer, LBA_t sector, UINT count) {
    if (drive || !xf::attached) return RES_NOTRDY;
    while (count) {
        const uint32_t n = xr::run(sector, count < xf::max_run ? count : xf::max_run);
        uint32_t physical = 0;
        if (!n || !xr::map(sector, n, physical)) return RES_PARERR;
        if (!beside(xf::io.read)(xf::io.context, physical, xf::bounce, n)) return RES_ERROR;
        xf::copy(buffer, xf::bounce, n * xr::sector_bytes);
        buffer += n * xr::sector_bytes;
        sector += n;
        count -= n;
    }
    return RES_OK;
}
#if !defined(XYF_FAT_READ_ONLY)
extern "C" DRESULT disk_write(BYTE drive, const BYTE* buffer, LBA_t sector, UINT count) {
    if (drive || !xf::attached) return RES_NOTRDY;
    if (!xf::io.write) return RES_WRPRT;
    while (count) {
        const uint32_t n = xr::run(sector, count < xf::max_run ? count : xf::max_run);
        uint32_t physical = 0;
        if (!n || !xr::map(sector, n, physical)) return RES_PARERR;
        xf::copy(xf::bounce, buffer, n * xr::sector_bytes);
        if (!beside(xf::io.write)(xf::io.context, physical, xf::bounce, n)) return RES_ERROR;
        buffer += n * xr::sector_bytes;
        sector += n;
        count -= n;
    }
    return RES_OK;
}
#endif
extern "C" DRESULT disk_ioctl(BYTE drive, BYTE command, void* out) {
    if (drive || !xf::attached) return RES_NOTRDY;
    switch (command) {
    case CTRL_SYNC: return RES_OK;   // every write is done when its sector call returns
    case GET_SECTOR_COUNT: *static_cast<LBA_t*>(out) = xr::volume_sectors; return RES_OK;
    case GET_SECTOR_SIZE: *static_cast<WORD*>(out) = WORD(xr::sector_bytes); return RES_OK;
    case GET_BLOCK_SIZE: *static_cast<DWORD*>(out) = 0x400; return RES_OK;   // the OS's (8d4f9c94)
    default: return RES_PARERR;
    }
}
