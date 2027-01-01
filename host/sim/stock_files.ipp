// Part of stock.cpp, included inside its anonymous namespace.
// ---- yaffs: the host folder standing in for /yaffs2 (A) ------------------------------------
struct Handle {
    bool used = false, directory = false, written = false;
    bool reads = false; // opened to read only: close_file() keeps its fd
    int place = 0; // read_fault's: 1 in tmp/, 3 in blobs/, 4 a stored file's copy (asset.part)
    int fd = -1;
    int watch = -1; // its index in XYF_SIM_WATCH_READS (-1: not watched)
    DIR* dir = 0;
    std::string folder, name; // a folder's host path and the entry its next read returns
};
const unsigned max_handles = 64;
Handle handles[max_handles];
int last_error = 0;
uint32_t yaffs_device = 0;
const uint32_t media_write = 0x88a3454au;              // fresh-shape media write callback (dev + 0x80)
int fail(int error) {
    last_error = error;
    return -1;
}
bool to_host(const char* path, std::string& out, bool stat_parents = false) {
    if (!path || strncmp(path, "/yaffs2", 7) || (path[7] && path[7] != '/')) return false;
    std::string rest = path + 7;
    size_t at = 0;
    while (at < rest.size()) {                         // client requests cannot spell dot components
        size_t end = rest.find('/', at);
        if (end == std::string::npos) end = rest.size();
        const std::string part = rest.substr(at, end - at);
        if (!stat_parents && (part == "." || part == "..")) return false;
        at = end + 1;
    }
    out = std::string(shared->root) + rest;
    return true;
}
bool mounted() { return yaffs_device && r32(yaffs_device + 0xe4) == 1; }
uint32_t selected = 0;                                 // A: 0 user area, 1 or 2 boot partition (stock select)
// A yaffs media change (read-write mount, unmount with its checkpoint, create, write, path change):
// on the device it goes wherever the partition register points. Counted when that is a boot
// partition (the folder still takes it: the count is the evidence).
void media_change(const char* what) {
    if (!selected) return;
    ++shared->boot_writes;
    log("yaffs %s while boot partition %u is selected (the device would write it there)", what, selected);
}
bool read_only() { return r32(yaffs_device + 0xe8) != 0; }
// A media write: allowed only on a read-write mount whose media callbacks are the stock ones.
// A deny gate there (cold_storage begin_fresh) is called as the media would call it.
bool media(int& error) {
    if (!mounted()) {
        error = 19;
        return false;
    }
    if (read_only()) {
        error = 30;
        return false;
    }
    const uint32_t gate = r32(yaffs_device + 0x80);
    if (gate != media_write) {
        if (gate >= 0xc0000000u) function<int()>(gate)();
        error = 5;
        return false;
    }
    media_change("write");
    // The first change after a checkpoint drops it (88a0500a): a cut from here on leaves an unclean volume.
    w32(yaffs_device + 0xec, 0);
    shared->rw_open = 1;
    return true;
}
// Fault hooks: fail_write = the Nth data write from now fails (EIO); space = bytes left (ENOSPC).
bool write_fault(uint32_t bytes, int& error, bool data = true) {
    const int32_t n = data ? int32_t(shared->fail_write) : 0;
    if (n > 0) {
        shared->fail_write = n - 1;
        if (n == 1) {
            log("fault: storage write failed");
            error = 5;
            return true;
        }
    }
    const int64_t space = shared->space;
    if (space >= 0) {
        if (int64_t(bytes) > space) {
            log("fault: storage full");
            error = 28;
            return true;
        }
        shared->space = space - bytes;
    }
    return false;
}
bool provider();
int handle_of(int fd) { return fd >= 0 && unsigned(fd) < max_handles && handles[fd].used ? fd : -1; }
// path's index in XYF_SIM_WATCH_READS, else -1.
int watched(const char* path) {
    const char* list = getenv("XYF_SIM_WATCH_READS");
    const size_t n = path ? strlen(path) : 0;
    for (int i = 0; list && n && i != 4; ++i) {
        const char* end = strchr(list, ',');
        const size_t k = end ? size_t(end - list) : strlen(list);
        if (k == n && !strncmp(list, path, n)) return i;
        if (!end) break;
        list = end + 1;
    }
    return -1;
}
// The fds of the last files closed after reading, for the next open of the same file: the menu reads a few small files again
// and again, and a host open costs ten times a stat. Held open, a file keeps its inode, and an fd reads it as it is now.
struct Kept {
    int fd = -1;
    dev_t device = 0;
    ino_t file = 0;
} kept[64];
unsigned kept_next = 0;
int take_kept(const struct stat& st) {
    for (Kept& k : kept)
        if (k.fd >= 0 && k.file == st.st_ino && k.device == st.st_dev) {
            const int fd = k.fd;
            k.fd = -1;
            if (!lseek(fd, 0, SEEK_SET)) return fd;
            close(fd);
        }
    return -1;
}
void keep(int fd) {
    struct stat st;
    if (fstat(fd, &st) || !st.st_nlink) { // deleted since
        close(fd);
        return;
    }
    Kept& k = kept[kept_next++ % 64];
    if (k.fd >= 0) close(k.fd);
    k = {fd, st.st_dev, st.st_ino};
}
// The same for folders: the menu lists a few of them again and again.
struct KeptFolder {
    DIR* dir = nullptr;
    dev_t device = 0;
    ino_t file = 0;
} kept_folders[16];
unsigned kept_folders_next = 0;
DIR* open_folder(const char* where) {
    struct stat st;
    if (!stat(where, &st) && (st.st_mode & 0777)) // (not a test's unreadable folder: chmod 0)
        for (KeptFolder& k : kept_folders)
            if (k.dir && k.file == st.st_ino && k.device == st.st_dev) {
                DIR* const dir = k.dir;
                k.dir = nullptr;
                rewinddir(dir); // reads it again, as it is now
                return dir;
            }
    return opendir(where);
}
void keep_folder(DIR* dir) {
    struct stat st;
    if (fstat(dirfd(dir), &st) || !st.st_nlink) { // deleted since
        closedir(dir);
        return;
    }
    KeptFolder& k = kept_folders[kept_folders_next++ % 16];
    if (k.dir) closedir(k.dir);
    k = {dir, st.st_dev, st.st_ino};
}
int open_file(const char* path, bool write, bool create, bool truncate, bool exclusive, uint32_t mode = 0644) {
    std::string where;
    if (path && strstr(path, "/xy-forever/stage2/")) ++shared->stage2_opens;          // test count
    if (!mounted()) return fail(19);
    if (!to_host(path, where)) return fail(2);
    search_blobs(where);
    int error = 0;
    if ((write || create || truncate) && !media(error)) return fail(error);
    if ((create || truncate) && write_fault(0, error, false)) return fail(error);
    struct stat st;
    const bool there = !stat(where.c_str(), &st), reads = !write && !create && !truncate;
    if (there) {
        if (S_ISDIR(st.st_mode)) return fail(21);
        if (!(st.st_mode & 0777)) return fail(5); // a test's unreadable file (chmod 0), whoever runs the simulator
    } else if (reads) return fail(errno);
    const int flags =
        (write ? O_RDWR : O_RDONLY) | (create ? O_CREAT : 0) | (truncate ? O_TRUNC : 0) | (exclusive ? O_EXCL : 0);
    const bool made = create && !there;
    int fd = reads ? take_kept(st) : -1;
    if (fd < 0) fd = open(where.c_str(), flags, mode);
    if (fd < 0) return fail(errno);
    if (made) blob_changed(where);
    for (unsigned i = 0; i != max_handles; ++i)
        if (!handles[i].used) {
            handles[i] = Handle();
            handles[i].used = true;
            handles[i].fd = fd;
            handles[i].written = create || truncate;
            handles[i].reads = reads;
            handles[i].watch = watched(path);
            handles[i].place = !path                              ? 0 :
                               strstr(path, "/asset.part")        ? 4 :
                               strstr(path, "/xy-forever/tmp/")   ? 1 :
                               strstr(path, "/xy-forever/blobs/") ? 3 :
                                                                    0;
            if (create || truncate) storage_op_done();
            return int(i);
        }
    close(fd);
    return fail(24);
}
int read_file(int h, uint8_t* out, uint32_t count) {
    if (handle_of(h) < 0 || handles[h].directory) return fail(9);
    const int32_t k = shared->read_fault, kind = shared->read_fault_kind;   // fault hook
    const int place = handles[h].place, wanted = kind < 3 ? 1 : kind;
    const bool hit = (place == wanted || (place == 4 && wanted == 1)) && k > 0 && (shared->read_fault = k - 1) == 0;
    if (hit && (kind & 1)) {
        log("fault: read failed");
        return fail(5);
    }
    const ssize_t n = read(handles[h].fd, out, count);
    if (hit && n > 0) {
        log("fault: read corrupted");
        out[0] ^= 1u;
    }
    if (n > 0 && handles[h].watch >= 0) shared->watched_reads[handles[h].watch] += uint32_t(n);
    return n < 0 ? fail(errno) : int(n);
}
int write_file(int h, const uint8_t* data, uint32_t count) {
    if (handle_of(h) < 0 || handles[h].directory) return fail(9);
    int error = 0;
    if (!media(error) || write_fault(count, error)) return fail(error);
    const int32_t flip = shared->write_flip; // fault hook
    std::vector<uint8_t> flipped;
    if (flip > 0 && (shared->write_flip = flip - 1) == 0 && count) {
        log("fault: write corrupted");
        flipped.assign(data, data + count);
        flipped[0] ^= 1u;
        data = flipped.data();
    }
    const ssize_t n = write(handles[h].fd, data, count);
    if (n < 0) return fail(errno);
    handles[h].written = true;
    storage_op_done();
    return int(n);
}
int close_file(int h) {
    if (handle_of(h) < 0) return fail(9);
    if (handles[h].dir) closedir(handles[h].dir);
    if (handles[h].fd >= 0 && handles[h].reads) keep(handles[h].fd);
    else if (handles[h].fd >= 0) close(handles[h].fd);
    const bool written = handles[h].written;
    handles[h] = Handle();
    if (written) storage_op_done();
    return 0;
}
int seek_file(int h, int offset, int whence) {
    if (handle_of(h) < 0 || handles[h].directory) return fail(9);
    const off_t at = lseek(handles[h].fd, offset, whence == 1 ? SEEK_CUR : whence == 2 ? SEEK_END : SEEK_SET);
    return at < 0 ? fail(errno) : int(at);
}
// A yaffs file is one object with one name; its other names are hardlink objects (type 4) that point to it, and a lookup
// tells them apart. The host's names of a file are all alike, so a file the simulator linked keeps its names (from the
// root, a line each) in an extended attribute: the file's own first, then its hardlinks, newest first. Its own name gone,
// yaffs gives the file the newest hardlink's (yaffs_unlink_obj). A link a test made has none.
const char* const names_key = "user.xyf.names";
// The attribute as last read, by inode: a lookup asks for it several times an operation. Only keep_names() writes it (and
// forgets it here); a file the test replaced has another inode or change time.
struct NamesRead {
    int64_t s, ns; // the file's change time then
    std::string text;
};
std::map<ino_t, NamesRead> names_read;
std::string names_text(const std::string& where, const struct stat& file) {
#if defined(__APPLE__)
    const timespec changed = file.st_ctimespec;
#else
    const timespec changed = file.st_ctim;
#endif
    const auto known = names_read.find(file.st_ino);
    if (known != names_read.end() && known->second.s == changed.tv_sec && known->second.ns == changed.tv_nsec)
        return known->second.text;
    char text[8192];
#if defined(__APPLE__)
    const ssize_t n = getxattr(where.c_str(), names_key, text, sizeof(text), 0, XATTR_NOFOLLOW);
#else
    const ssize_t n = lgetxattr(where.c_str(), names_key, text, sizeof(text));
#endif
    return (names_read[file.st_ino] = {changed.tv_sec, changed.tv_nsec, std::string(text, n > 0 ? size_t(n) : 0)}).text;
}
std::vector<std::string> file_names(const std::string& where) {
    struct stat file, st;
    if (lstat(where.c_str(), &file) || file.st_nlink < 2) return {}; // one name: its own
    const std::string text = names_text(where, file);
    std::vector<std::string> names;
    for (size_t at = 0, end; at < text.size(); at = end + 1) {
        end = std::min(text.find('\n', at), text.size());
        const std::string name = shared->root + ("/" + text.substr(at, end - at));
        if (!lstat(name.c_str(), &st) && st.st_dev == file.st_dev && st.st_ino == file.st_ino)
            names.push_back(name); // (one the test took away itself no longer counts)
    }
    return names;
}
void keep_names(const std::vector<std::string>& names) {
    if (names.empty()) return;
    const size_t root = strlen(shared->root) + 1;
    std::string text;
    for (const std::string& name : names) text += (text.empty() ? "" : "\n") + name.substr(root);
    const char* const where = names[0].c_str();
    struct stat st;
    if (lstat(where, &st) || chmod(where, st.st_mode | 0200)) crash("a linked file's name is gone");
#if defined(__APPLE__)
    const int r = setxattr(where, names_key, text.data(), text.size(), 0, XATTR_NOFOLLOW);
#else
    const int r = lsetxattr(where, names_key, text.data(), text.size(), 0);
#endif
    names_read.erase(st.st_ino);
    if (r || chmod(where, st.st_mode & 07777)) crash("a linked file's names not kept");
}
void drop_name(std::vector<std::string>& names, const std::string& where) {
    for (size_t i = 0; i != names.size(); ++i)
        if (names[i] == where) {
            names.erase(names.begin() + long(i));
            break;
        }
}
void add_name(const std::string& file, const std::string& alias) { // linked already
    std::vector<std::string> names = file_names(file);
    if (names.empty()) names.push_back(file);
    names.insert(names.begin() + 1, alias);
    keep_names(names);
}
// The file's own name when where is one of its hardlinks, else empty.
std::string hardlink_of(const std::string& where) {
    const std::vector<std::string> names = file_names(where);
    return names.empty() || names[0] == where ? std::string() : names[0];
}
int path_op(uint32_t op, const char* path) {          // mkdir 0x26, unlink 0x25, rmdir 0x27, access 0x21
    std::string where;
    if (!mounted()) return fail(19);
    if (!to_host(path, where)) return fail(2);
    search_blobs(where);
    if (op == 0x21) {
        struct stat st;
        return stat(where.c_str(), &st) ? fail(errno) : 0;
    }
    int error = 0;
    if (!media(error) || write_fault(0, error, false)) return fail(error);
    // The device's yaffs error numbers (1.2.1 listing 889fa4b0), not the Mac's: a folder for unlink
    // is EISDIR 21 (the Mac: EPERM), a folder not empty ENOTEMPTY 93 (the Mac: 66).
    struct stat st;
    if (op == 0x25 && !lstat(where.c_str(), &st) && S_ISDIR(st.st_mode)) return fail(21);   // yaffs: a link itself
    std::vector<std::string> names;
    if (op == 0x25) names = file_names(where);
    const int r = op == 0x26 ? mkdir(where.c_str(), 0755) : op == 0x25 ? unlink(where.c_str()) : rmdir(where.c_str());
    if (r) return fail(errno == ENOTEMPTY ? 93 : errno);
    // Its last name gone, a file's space is free at once, in the same write window: 1.2.1's yaffs raises the free chunks
    // (device + 0xd70) as it deletes (889fe27c, 889ff534), and its room check reads them (889fda7a).
    if (op == 0x25 && shared->space.load() >= 0 && st.st_nlink == 1) shared->space += st.st_size;
    drop_name(names, where);
    keep_names(names);
    blob_changed(where);
    if (op != 0x26 && shared->vanish_marker.exchange(0)) {      // test hook: the marker goes with it
        unlink((std::string(shared->root) + "/bootloader.dev").c_str());
        log("fault: /yaffs2/bootloader.dev vanished with this operation");
    }
    storage_op_done();
    return 0;
}
// The yaffs rename A calls itself (889fa834(old, new) -> yaffsfs rename 889fa604, 1.2.1 listing):
// 0, or -1 with the negative error number in yaffs's error word 0x8806f940 (889f998c stores it, the
// posix wrapper 889f165a negates 889f9982's read of it). The stock checks, in order: either parent
// folder or the source missing ENOENT 2, read-only EROFS 30, a file onto a folder EISDIR 21
// (889f9a4a), a folder onto a file ENOTDIR 20 (889f9a28), onto a folder that holds entries ENOTEMPTY 93
// (88a009c2), a folder into itself EINVAL 22; an existing target is otherwise replaced (yaffs_rename_obj
// 88a01afa). The host's rename(2) gives the same outcomes and numbers but ENOTEMPTY (66 there).
int rename_object(const char* from, const char* to) {
    auto failed = [](int error) {
        w32(0x8806f940u, uint32_t(-error));
        return fail(error);
    };
    std::string a, b;
    if (!mounted()) return failed(19);
    if (!to_host(from, a) || !to_host(to, b)) return failed(2);
    search_blobs(a);
    search_blobs(b); // is the name free?
    struct stat st;
    if (stat(a.c_str(), &st)) return failed(2);
    int error = 0;
    if (!media(error) || write_fault(0, error, false)) return failed(error);
    const int32_t n = shared->rename_fault, kind = shared->rename_fault_kind;   // fault hook
    const bool menu_log = strstr(to, "/xy-forever/log/menu.txt") != nullptr;  // aimed past the menu log's own
    const bool hit = n > 0 && !menu_log && (shared->rename_fault = n - 1) == 0;
    if (hit && kind == 1) {
        log("fault: rename failed");
        return failed(5);
    }
    std::vector<std::string> names = file_names(a), replaced = file_names(b);
    struct stat target;
    const bool same = !lstat(b.c_str(), &target) && target.st_dev == st.st_dev && target.st_ino == st.st_ino;
    // The stock code (1.2.1 listing) drops the target's name first, so a file renamed onto its own name by a hardlink of it
    // may end up in the folder twice. No build may ask for it.
    if (same && !names.empty() && names[0] == b && a != b) crash("a hardlink renamed onto its file's own name");
    if (rename(a.c_str(), b.c_str())) return failed(errno == ENOTEMPTY ? 93 : errno);
    if (!same) {
        drop_name(replaced, b);
        keep_names(replaced);
        for (std::string& name : names)
            if (name == a) name = b;
        keep_names(names);
        blob_changed(a);
        blob_changed(b);
    }
    if (hit && kind == 3) {
        log("fault: A silent after this rename");
        shared->a_silent = 1;
    }
    if (hit && kind == 2) shared->cut_after = 1;                         // the power cut right after it
    storage_op_done();
    return 0;
}
// A's local posix stat (889f3516 on A; the query executor's 0x22 record): device, inode, mode, links,
// uid, gid, rdev, size (+0x1c), change time. Links are followed.
int stat_record(const char* path, uint32_t* out) {
    std::string where;
    if (!provider() || !mounted()) return fail(19);
    // A's protection guard uses stat(dir/..) to follow resolved directory ancestors, as stock YAFFS does.
    // Only this local stat adapter admits those internal lookups; request executors retain strict paths.
    if (!to_host(path, where, true)) return fail(2);
    search_blobs(where);
    struct stat st;
    if (stat(where.c_str(), &st)) return fail(errno);
    const uint32_t record[9] = {
        uint32_t(st.st_dev),  uint32_t(st.st_ino),  uint32_t(st.st_mode), uint32_t(st.st_nlink), 0, 0, 0,
        uint32_t(st.st_size), uint32_t(st.st_ctime)};
    memcpy(out, record, sizeof(record));
    return 0;
}
// A folder handle as yaffs keeps it (1.2.1 listing 889fb51e): the entry last read at its start, the object the next
// read returns at +0x214 (type +0x64, length +0x68; a file with more than one name is a hardlink, type 4: +0x68 its
// file's object); the object before it keeps its place, as yaffs's do. Read ahead from the host folder: "." and ".." never listed.
const uint32_t dir_handles = 0x8aa90000u, dir_bytes = 0x400u, dirent_bytes = 0x10cu;
const uint32_t dir_next = 0x214u, dir_objects = 0x230u, object_stride = 0x70u; // two entries' objects, two each
void look_ahead(int i) {
    const uint32_t at = dir_handles + uint32_t(i) * dir_bytes;
    const uint32_t object =
        r32(at + dir_next) == at + dir_objects ? at + dir_objects + 2 * object_stride : at + dir_objects;
    const uint32_t file = object + object_stride;
    w32(at + dir_next, 0);
    dirent* e;
    do e = readdir(handles[i].dir);
    while (e && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")));
    if (!e) return;
    ++shared->folder_reads;
    struct stat st = {};
    if (fstatat(dirfd(handles[i].dir), e->d_name, &st, AT_SYMLINK_NOFOLLOW))
        st.st_mode = e->d_type == DT_DIR ? S_IFDIR : S_IFREG;
    const uint32_t type = S_ISLNK(st.st_mode) ? 2 : S_ISDIR(st.st_mode) ? 3 : 1;
    const std::string where = handles[i].folder + "/" + e->d_name;
    const std::vector<std::string> names =
        type == 1 && st.st_nlink > 1 ? file_names(where) : std::vector<std::string>();
    const bool hard = type == 1 && st.st_nlink > 1 && (names.empty() || names[0] != where);
    w32(file + 0x64, type);
    w32(file + 0x68, type == 1 ? uint32_t(st.st_size) : 0);
    w32(object + 0x64, hard ? 4 : type);
    w32(object + 0x68, hard ? file : r32(file + 0x68));
    w32(at + dir_next, object);
    handles[i].name = e->d_name;
}
uint32_t open_directory(const char* path) {
    std::string where;
    if (!mounted() || !to_host(path, where)) {
        last_error = 2;
        return 0;
    }
    const size_t length = strlen(path);
    if (shared->fail_dlc_list && length >= 12 && !strcmp(path + length - 12, "/content/dlc")) { // fault hook
        log("fault: content/dlc listing failed");
        last_error = 24;
        return 0;
    }
    DIR* d = open_folder(where.c_str());
    if (!d) {
        last_error = errno;
        return 0;
    }
    for (unsigned i = 0; i != max_handles; ++i)
        if (!handles[i].used) {
            handles[i] = Handle();
            handles[i].used = true;
            handles[i].directory = true;
            handles[i].dir = d;
            handles[i].folder = where;
            look_ahead(int(i));
            return dir_handles + i * dir_bytes;
        }
    closedir(d);
    last_error = 24;
    return 0;
}
int directory_of(uint32_t handle) {
    const uint32_t i = (handle - dir_handles) / dir_bytes;
    return handle >= dir_handles && i < max_handles && handles[i].used && handles[i].directory ? int(i) : -1;
}
uint32_t next_entry(uint32_t handle) {                 // yaffs_dirent: type at +10, name at +11
    const int i = directory_of(handle);
    if (i < 0) {
        last_error = 9;
        return 0;
    }
    const uint32_t at = dir_handles + uint32_t(i) * dir_bytes;
    if (!r32(at + dir_next)) return 0;
    const uint32_t type = r32(r32(at + dir_next) + object_stride + 0x64);
    memset(host(at), 0, dirent_bytes);
    w8(at + 10, type == 3 ? 4 : type == 2 ? 10 : 8);                          // yaffs reports links (DT_LNK)
    strncpy(static_cast<char*>(host(at + 11)), handles[i].name.c_str(), 255);
    look_ahead(i);
    return at;
}
int close_directory(uint32_t handle) {
    const int i = directory_of(handle);
    if (i < 0) return fail(9);
    keep_folder(handles[i].dir);
    handles[i] = Handle();
    return 0;
}
bool any_open() {
    for (const Handle& h : handles)
        if (h.used) return true;
    return false;
}
