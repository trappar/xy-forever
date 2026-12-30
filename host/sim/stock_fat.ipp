// Part of host/sim/stock.cpp, included there at this point (its helpers in scope): not compiled alone.
// ---- /fat32 on A ----------------------------------------------------------------------------------------
// A registers its own provider for "/fat32" (target/link/storage_server_fat.ipp); the stock posix layer then calls its
// methods for every /fat32 path and handle. Here the same: the executors' posix steps call the registered
// provider's vtable. Its eMMC sector calls reach a sparse image of the /fat32 region (<bootpart>.fat32), made at
// its first use as the device's: an MBR, one FAT32 partition, /projects/workspace.xy.
const uint32_t fat_fd_base = max_handles;               // A's handles for /fat32 files (yaffs's: below)
const uint32_t fat_first = 0xcf8000u, fat_end = 0x1cf8000u;   // native/fat_region.hpp
std::vector<uint32_t> fat_folders;                       // the provider's folder handles in use
bool fat_path(const char* path) { return path && !strncmp(path, "/fat32", 6) && (!path[6] || path[6] == '/'); }
int fat_image() {                                        // opened once per processor start
    static int fd = -1;
    if (fd < 0) {
        const std::string name = std::string(shared->bootpart) + ".fat32";
        if ((fd = open(name.c_str(), O_RDWR | O_CREAT, 0644)) < 0)
            crash("fat image %s: %s", name.c_str(), strerror(errno));
    }
    return fd;
}
bool fat_formatting = false;                             // fat_format() runs; fat_bytes: the image it made
off_t fat_bytes = 0;
// The bootloader's eMMC calls (88a08558 / 88a08574 read, 88a08566 / 88a08582 write): 0 done.
int fat_sectors(bool write, uint32_t sector, uint8_t* data, uint32_t count) {
    if (sector < fat_first || sector >= fat_end || count > fat_end - sector || !count || count > 128)
        crash("A's eMMC %s outside /fat32: sector %08x, %u sectors", write ? "write" : "read", sector, count);
    if (reinterpret_cast<uintptr_t>(data) & 31u) crash("A's eMMC buffer is not 32-byte aligned");
    const off_t at = off_t(sector - fat_first) * 512;
    // The format's empty tables (2 MB of zeros past the image's end): no data written, only its size (fat_format).
    static const uint8_t zeros[128 * 512] = {};
    if (write && fat_formatting) {
        const off_t end = at + off_t(count) * 512;
        const bool skip = at >= fat_bytes && !memcmp(data, zeros, count * 512u);
        if (end > fat_bytes) fat_bytes = end;
        if (skip) return 0;
    }
    const ssize_t n = write ? pwrite(fat_image(), data, count * 512u, at) : pread(fat_image(), data, count * 512u, at);
    if (!write && n >= 0 && size_t(n) < count * 512u) memset(data + n, 0, count * 512u - size_t(n));   // sparse end
    if (write && !fat_formatting) storage_op_done(); // each write: a cut can fall inside a FAT change
    return n < 0 ? 1 : 0;
}
bool fat_io(void*, uint32_t sector, uint8_t* data, uint32_t count) { return !fat_sectors(false, sector, data, count); }
bool fat_io_write(void*, uint32_t sector, const uint8_t* data, uint32_t count) {
    return !fat_sectors(true, sector, const_cast<uint8_t*>(data), count);
}
void fat_format() {                                      // a new image only
    struct stat st;
    if (fstat(fat_image(), &st) || st.st_size) return;
    fat_formatting = true;
    namespace F = xyf_core::fat;
    const F::SectorIo io = {nullptr, fat_io, fat_io_write};
    F::attach(io);
    if (F::format()) crash("fat image: format failed");
    F::attach(io);
    if (F::make_folder("/fat32/projects")) crash("fat image: no /projects");
    const int f = F::open("/fat32/projects/workspace.xy", F::o_write | F::o_create | F::o_truncate);
    if (f < 0 || F::write(f, "song", 4) != 4 || F::close(f)) crash("fat image: no workspace.xy");
    F::detach();
    fat_formatting = false;
    if (ftruncate(fat_image(), fat_bytes)) crash("fat image: %s", strerror(errno));
    log("fat image: formatted (an MBR, FAT32, /projects/workspace.xy)");
}
// The registered "/fat32" provider object (a device address), 0 when none.
uint32_t fat_object() {
    static bool made = false;
    if (!made) {
        made = true;
        fat_format();
    }
    for (uint32_t e = r32(0x8803f6bcu); e && e < r32(0x8803f6c0u); e += 8)
        if (r32(e + 4) != 0x119073acu && !strcmp(static_cast<const char*>(host(r32(e + 4))), "/fat32")) return r32(e);
    return 0;
}
typedef void (*FatSlot)();
template<class F> F fat_method(unsigned slot) {
    const uint32_t object = fat_object();
    if (!object) crash("no /fat32 provider registered");
    return reinterpret_cast<F>(static_cast<const FatSlot*>(host(r32(object)))[slot]);
}
int fat_errno(int r) {                                   // the provider set the stock errno word
    if (r < 0) last_error = int(r32(0x8807da98u));
    w32(0x8807da98u, 0);
    return r;
}
int fat_open(const char* path, uint32_t flags) {
    if (!fat_object()) return fail(19);
    const int r = fat_errno(fat_method<int (*)(uint32_t, const char*, int, int)>(2)(fat_object(), path, int(flags), 0));
    return r < 0 ? r : int(fat_fd_base) + r;
}
bool fat_handle(int h) { return h >= int(fat_fd_base) && h < int(fat_fd_base) + 64; }
int fat_close(int h) { return fat_errno(fat_method<int (*)(uint32_t, int)>(3)(fat_object(), h - int(fat_fd_base))); }
int fat_read(int h, uint8_t* out, uint32_t count) {
    return fat_errno(
        fat_method<int (*)(uint32_t, int, void*, uint32_t)>(5)(fat_object(), h - int(fat_fd_base), out, count));
}
int fat_write(int h, const uint8_t* data, uint32_t count) {
    return fat_errno(
        fat_method<int (*)(uint32_t, int, const void*, uint32_t)>(4)(fat_object(), h - int(fat_fd_base), data, count));
}
int fat_seek(int h, int offset, int whence) {
    return fat_errno(
        fat_method<int (*)(uint32_t, int, int, int)>(6)(fat_object(), h - int(fat_fd_base), offset, whence));
}
int fat_path_op(uint32_t op, const char* path) {        // mkdir 0x26, unlink 0x25, rmdir 0x27, access 0x21
    if (!fat_object()) return fail(19);
    const uint32_t o = fat_object();
    if (op == 0x26) return fat_errno(fat_method<int (*)(uint32_t, const char*, uint32_t)>(8)(o, path, 0));
    if (op == 0x25) return fat_errno(fat_method<int (*)(uint32_t, const char*)>(13)(o, path));
    if (op == 0x27) return fat_errno(fat_method<int (*)(uint32_t, const char*)>(12)(o, path));
    return fat_errno(fat_method<int (*)(uint32_t, const char*, int)>(11)(o, path, 0));
}
uint32_t fat_opendir(const char* path) {
    if (!fat_object()) {
        last_error = 19;
        return 0;
    }
    const uint32_t d = fat_method<uint32_t (*)(uint32_t, const char*)>(9)(fat_object(), path);
    if (!d) last_error = int(r32(0x8807da98u));
    else fat_folders.push_back(d);
    return d;
}
bool fat_folder(uint32_t d) {
    for (uint32_t f : fat_folders)
        if (f == d) return true;
    return false;
}
uint32_t fat_readdir(uint32_t d) {                      // 0 at the end (errno as left) or on a failure (set)
    const uint32_t e = fat_method<uint32_t (*)(uint32_t, uint32_t)>(14)(fat_object(), d);
    if (!e) fat_errno(r32(0x8807da98u) ? -1 : 0);
    return e;
}
int fat_closedir(uint32_t d) {
    for (size_t i = 0; i != fat_folders.size(); ++i)
        if (fat_folders[i] == d) {
            fat_folders.erase(fat_folders.begin() + long(i));
            break;
        }
    return fat_errno(fat_method<int (*)(uint32_t, uint32_t)>(10)(fat_object(), d));
}
int fat_stat(const char* path, uint8_t* record) {
    if (!fat_object()) return fail(19);
    return fat_errno(fat_method<int (*)(uint32_t, const char*, uint8_t*)>(15)(fat_object(), path, record));
}
int fat_statfs(const char* path, uint32_t* out) {
    if (!fat_object()) return fail(19);
    return fat_errno(fat_method<int (*)(uint32_t, const char*, uint32_t*)>(16)(fat_object(), path, out));
}
