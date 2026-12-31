// Included by cold_storage.cpp in its stock namespace.
namespace {
__attribute__((noinline)) int y_open(const char* path, int flags, int mode) {
    return call<int(const char*, int, int)>(0x889fbfe6u)(path, flags, mode);
}
__attribute__((noinline)) int y_write(int fd, const void* data, U32 count) {
    return call<int(int, const void*, U32)>(0x889fbb0cu)(fd, data, count);
}
__attribute__((noinline)) int y_read(int fd, void* out, U32 count) {
    return call<int(int, void*, U32)>(0x889fb928u)(fd, out, count);
}
__attribute__((noinline)) int y_close(int fd) { return call<int(int)>(0x889fb6fau)(fd); }
}

int Stock121ReadOnlySession::managed_blob_create(const char* path, bool writable) {
    if (!fresh_ || !mounted_ || !direct_ok_ || media_guarded(device_) || word(device_ + 0xe4) != 1 ||
        word(device_ + 0xe8) != 0 || diagnostic_.handles || !managed_blob_link::scratch_path(path))
        return -1;
    const int fd = y_open(path, 0xc1, writable ? 0644 : 0444); // new only (O_EXCL): never an existing link
    if (fd >= 0) ++diagnostic_.handles;
    return fd;
}

int Stock121ReadOnlySession::copy_open(const char* path) {
    if (!fresh_ || !folder_ready() || diagnostic_.handles != 1 ||
        file_engine::volume(path) != file_engine::volume_yaffs ||
        file_engine::decide_engine(file_engine::op_read, path) != file_engine::allow)
        return -1;
    const int fd = y_open(path, 0, 0);
    if (fd >= 0) ++diagnostic_.handles;
    return fd;
}
int Stock121ReadOnlySession::copy_read(int input, void* data, U32 bytes) {
    if (input < 0 || !data || bytes != managed_blob_link::piece_bytes || !fresh_ || !folder_ready() ||
        diagnostic_.handles != 2)
        return -1;
    return y_read(input, data, bytes);
}

Result Stock121ReadOnlySession::managed_blob_write(int output, const void* data, U32 bytes) {
    if (output < 0 || !data || !bytes || bytes > managed_blob_link::piece_bytes || !fresh_ || !mounted_ ||
        !direct_ok_ || (diagnostic_.handles != 1 && diagnostic_.handles != 2) || media_guarded(device_) ||
        word(device_ + 0xe4) != 1 || word(device_ + 0xe8) != 0)
        return Result::write_refused;
    return y_write(output, data, bytes) == int(bytes) ? Result::ok : Result::write_failed;
}
