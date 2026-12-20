// Part of storage_server.cpp, included there at this point: not compiled alone.
// #513: /fat32, the stock OS's user volume (docs/hardware/fat32.md), on A. The stock 1.2.1 posix layer looks a path's
// provider up by name; next to yaffs ("/yaffs2") A registers its own provider for "/fat32", whose methods run
// xyf_core::fat (native/fat_volume.cpp: ChaN's FatFs over the eMMC sectors of native/fat_region.hpp). So the stock
// executors serve B's /fat32 requests as they serve yaffs's (streamed reads included), and A's own code (#508's
// convergence) calls the same layer directly (user_files below).
// Sectors: the bootloader's own eMMC calls (A_FAT_CALLS in xyf_build.py; a_side::fat_sectors is their one caller),
// only for runs inside the /fat32 region (checked there again), only while no boot partition is selected, only
// while the stock code they reach matches fat_spans (CRC, once per attach). The 1.2.1 bootloader installs no RSI
// lock: A's single loop makes every yaffs and FAT access, one at a time.
// No mount-time write: FatFs's mount reads the MBR, the boot sector and FSINFO. Nothing is ever formatted.
#if defined(XYF_MTP)
namespace F = xyf_core::fat;
// The stock eMMC code the four sector calls reach (re/reach.py 88a08558 88a08566 88a08574 88a08582; re/spans.py
// over all 26 census files). Their remaining calls are the log (11a01f32) and assert (11a01f4c) helpers.
const U32 fat_spans[][3] = {
    {0x88a0604cu, 0x18cu, 0xc9630b7eu}, {0x88a06538u, 0x454u, 0xdedae26du}, {0x88a07734u, 0x1b4u, 0x40106742u},
    {0x88a08034u, 0x1a4u, 0xfba9c24eu}, {0x88a08558u, 0x38u, 0x3b07ff94u},
};
U32 fat_mismatch() {
    U32 bits = 0;
    for (U32 i = 0; i != sizeof(fat_spans) / sizeof(fat_spans[0]); ++i)
        if (crc(fat_spans[i][0], fat_spans[i][1]) != fat_spans[i][2]) bits |= 1u << i;
    return bits;
}
// 0 not attached, 1 attached, 2 refused for this boot (the spans differ).
volatile U32 fat_state __attribute__((section(".data"))) = 0;
volatile U32 fat_spans_seen __attribute__((section(".data"))) = 0;    // fat_mismatch() at the refusal
bool sectors_read(void*, uint32_t physical, uint8_t* buffer, uint32_t count) {
    return a_side::fat_sectors(physical, buffer, count, false);
}
#if !defined(XYF_FAT_READ_ONLY)
bool sectors_write(void*, uint32_t physical, const uint8_t* buffer, uint32_t count) {
    return a_side::fat_sectors(physical, const_cast<uint8_t*>(buffer), count, true);
}
#endif
// The volume may be used now: attached (spans checked) and no boot partition selected.
bool fat_ready() {
    if (boot_selected()) return false;
    if (fat_state == 1) return true;
    if (fat_state == 2) return false;
    fat_spans_seen = fat_mismatch();
    if (fat_spans_seen) {
        fat_state = 2;
        return false;
    }
#if defined(XYF_FAT_READ_ONLY)
    const F::SectorIo io = {0, sectors_read, 0};
#else
    const F::SectorIo io = {0, sectors_read, sectors_write};
#endif
    F::attach(io);
    fat_state = 1;
    return true;
}
// Every file and folder closed (written ones flushed), the volume unmounted: before A's storage ends, a reset or a
// boot (close_engine). Writes nothing when nothing was written.
void fat_close() {
    if (fat_state == 1) F::detach();
    if (fat_state != 2) fat_state = 0;
}

// The provider's methods, as the stock posix layer calls them (the stock FAT provider's 19 slots, vtable
// 0x11906004): this first; failures set the stock errno (0x8807da98) and answer -1 (opendir and readdir: 0).
int fat_fail(int r) {
    word(0x8807da98u) = U32(r < 0 ? -r : F::e_io);
    return -1;
}
int fat_result(int r) { return r < 0 ? fat_fail(r) : r; }
const char* fat_path(const char* path) { return fat_ready() ? path : 0; }
int p_nothing(U32) { return 0; }
int p_open(U32, const char* path, int flags, int) {
    return fat_path(path) ? fat_result(F::open(path, U32(flags))) : fat_fail(-F::e_io);
}
int p_close(U32, int fd) { return fat_result(F::close(fd)); }
int p_write(U32, int fd, const void* data, U32 count) { return fat_result(F::write(fd, data, count)); }
int p_read(U32, int fd, void* out, U32 count) { return fat_result(F::read(fd, out, count)); }
int p_seek(U32, int fd, int offset, int whence) { return fat_result(F::seek(fd, offset, whence)); }
int p_rename(U32, const char* from, const char* to) {
    return fat_path(from) ? fat_result(F::rename(from, to)) : fat_fail(-F::e_io);
}
int p_mkdir(U32, const char* path, U32) {
    return fat_path(path) ? fat_result(F::make_folder(path)) : fat_fail(-F::e_io);
}
// A folder handle: the address of its slot word (the stock layer keeps it as an opaque DIR pointer).
U32 fat_dirs[F::max_folders] __attribute__((section(".data"))) = {};
U32 p_opendir(U32, const char* path) {
    const int r = fat_path(path) ? F::open_folder(path) : -F::e_io;
    if (r < 0) {
        fat_fail(r);
        return 0;
    }
    return reinterpret_cast<U32>(&fat_dirs[r]);
}
int dir_slot(U32 dir) {
    for (U32 i = 0; i != F::max_folders; ++i)
        if (dir == reinterpret_cast<U32>(&fat_dirs[i])) return int(i);
    return -1;
}
int p_closedir(U32, U32 dir) { return fat_result(F::close_folder(dir_slot(dir))); }
F::Info fat_info __attribute__((section(".data"))) = {};
int p_access(U32, const char* path, int) {
    return fat_path(path) ? fat_result(F::stat(path, fat_info)) : fat_fail(-F::e_io);
}
int p_rmdir(U32, const char* path) { return fat_path(path) ? fat_result(F::remove_folder(path)) : fat_fail(-F::e_io); }
int p_unlink(U32, const char* path) { return fat_path(path) ? fat_result(F::remove_file(path)) : fat_fail(-F::e_io); }
// The entry the stock readdir executor copies (889f6b7c: 0x10c bytes, after a cache flush of them).
uint8_t fat_entry[0x120] __attribute__((section(".data"), aligned(32))) = {};
U32 p_readdir(U32, U32 dir) {
    const int r = F::next(dir_slot(dir), fat_info);
    if (r <= 0) {
        if (r < 0) fat_fail(r);
        return 0;                                   // the end of the folder, as stock
    }
    F::entry_record(fat_info, fat_entry);
    return reinterpret_cast<U32>(fat_entry);
}
int p_stat(U32, const char* path, uint8_t* record) {
    if (!fat_path(path)) return fat_fail(-F::e_io);
    const int r = F::stat(path, fat_info);
    if (r < 0) return fat_fail(r);
    F::stat_record(fat_info, record);
    return 0;
}
int p_statvfs(U32, const char* path, U32* out) {           // {sector bytes, sectors, free sectors}
    uint32_t bytes = 0, sectors = 0, free_sectors = 0;
    const int r = fat_path(path) ? F::space(bytes, sectors, free_sectors) : -F::e_io;
    if (r < 0) return fat_fail(r);
    out[0] = bytes;
    out[1] = sectors;
    out[2] = free_sectors;
    return 0;
}
int p_refuse(U32) { return fat_fail(-F::e_inval); }         // utime, futimens: never sent (decide_request)
typedef void (*Slot)();
#define XYF_FAT_SLOT(f) reinterpret_cast<Slot>(&f)
// Static data (no constructor runs on the device): function addresses only.
const Slot fat_vtable[19] = {
    XYF_FAT_SLOT(p_nothing), XYF_FAT_SLOT(p_nothing), XYF_FAT_SLOT(p_open),     XYF_FAT_SLOT(p_close),
    XYF_FAT_SLOT(p_write),   XYF_FAT_SLOT(p_read),    XYF_FAT_SLOT(p_seek),     XYF_FAT_SLOT(p_rename),
    XYF_FAT_SLOT(p_mkdir),   XYF_FAT_SLOT(p_opendir), XYF_FAT_SLOT(p_closedir), XYF_FAT_SLOT(p_access),
    XYF_FAT_SLOT(p_rmdir),   XYF_FAT_SLOT(p_unlink),  XYF_FAT_SLOT(p_readdir),  XYF_FAT_SLOT(p_stat),
    XYF_FAT_SLOT(p_statvfs), XYF_FAT_SLOT(p_refuse),  XYF_FAT_SLOT(p_refuse),
};
#undef XYF_FAT_SLOT
const char fat_name[] = "/fat32";
volatile U32 fat_object __attribute__((section(".data"))) = 0;   // {vtable}, as the stock providers
// After the yaffs registration: the registry then holds both. false: it does not (A's storage refuses then).
bool register_fat() {
    fat_object = reinterpret_cast<U32>(fat_vtable);
    stock<0x889f3910u, void>(&fat_object, reinterpret_cast<U32>(fat_name));
    const U32 begin = word(0x8803f6bcu), end = word(0x8803f6c0u);
    return end - begin == 16 && word(begin) == reinterpret_cast<U32>(&provider_object) &&
           word(begin + 4) == 0x119073acu && word(begin + 8) == reinterpret_cast<U32>(&fat_object) &&
           word(begin + 12) == reinterpret_cast<U32>(fat_name);
}
// #508: A's own /fat32 calls (the boot-time workspace convergence) are the volume's API (native/fat_volume.hpp:
// stat, open/read/write/seek/close, make_folder, remove_file, rename never over) after fat_ready(), every path
// passed through fat::convergence_path first. Mounted on first use, nothing written before the first change.
// rename_now's /fat32 pair (both there: valid_rename): FatFs never replaces (EEXIST). 0 or the error number.
U32 fat_rename(const char* from, const char* to) {
    if (!fat_ready()) return error_access;
    const int r = F::rename(from, to);
    return r < 0 ? U32(-r) : 0;
}
#else
void fat_close() {}
bool register_fat() { return true; }
#endif
