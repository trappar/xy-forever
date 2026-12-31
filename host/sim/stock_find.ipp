// Part of stock.cpp, included inside its anonymous namespace (after stock_files.ipp).
// ---- yaffs lookup (A's final-link guard only) ---------------------------------------------------
// 889fa2be find(relative, path, depth, equivalent, &parent, &notdir, &loop) (1.2.1 listing): the object a path
// names WITHOUT following its final link (links inside the path are followed, depth > 5 sets loop), and the
// folder that holds that name. With relative, path starts there (a relative link's own parent folder); else at
// the mount root. The final "." / ".." are the folder / its parent. Objects are fake yaffs_obj records in emulated
// memory, one per host path whose folders hold no link: parent +0x1c (0 at the root), type +0x64 (1 file, 2 link,
// 3 folder), link text +0x68 (a pointer to it, stored after the record). A host link to an absolute host path in
// the folder stands for a /yaffs2 link (the tests make them so). A hardlink the simulator made is type 4,
// +0x68 its file's object (hardlink_of); one a test made itself looks like a file. Records live
// for one request: the table restarts at each stock executor call (stock.cpp), after A's checks for that request.
const uint32_t objects_base = 0x8aaa0000u, object_bytes = 0x200u, object_text = 0x70u;
const uint32_t objects_max = (0x8aaf0000u - objects_base) / object_bytes;
std::vector<std::string> object_paths;

std::string link_text(const std::string& where) {
    char text[1024];
    const ssize_t n = readlink(where.c_str(), text, sizeof(text) - 1);
    if (n < 0) return std::string();
    std::string alias(text, size_t(n));
    char real[PATH_MAX];
    const std::string root = shared->root, resolved = realpath(shared->root, real) ? real : root;
    for (const std::string& host_root : {root, resolved})
        if (alias.compare(0, host_root.size(), host_root) == 0 &&
            (alias.size() == host_root.size() || alias[host_root.size()] == '/'))
            return "/yaffs2" + alias.substr(host_root.size());
    return alias;
}
uint32_t object_type(const struct stat& st) { return S_ISLNK(st.st_mode) ? 2u : S_ISDIR(st.st_mode) ? 3u : 1u; }
uint32_t object_type(const std::string& where) {
    struct stat st;
    return lstat(where.c_str(), &st) ? 0 : object_type(st);
}
std::string parent_of(const std::string& where) {
    if (where == shared->root) return std::string();
    return where.substr(0, where.rfind('/'));
}
// blobs/ and its files are kept as yaffs keeps them, for A's table of blobs: from A's first lookup of the folder until the
// next mount one record each, in the folder's list (+0x68, each entry at its object's +0x20: next, back), a new
// file's first. A deleted file's record is the next one used. Each mount puts them elsewhere.
const uint32_t blobs_base = 0x8ac40000u, blobs_end = 0x8b000000u, blob_object_bytes = 0x70u; // (unused memory)
struct BlobObjects {
    uint32_t folder = 0, used = 0, mounts = 0;
    timespec read = {0, 0}; // the host folder's change time as it was last read
    std::map<std::string, uint32_t> files; // name -> record
    std::vector<uint32_t> free;
} blob_objects;
uint32_t blob_sum(const std::string& name) {
    uint32_t sum = 0;
    for (size_t i = 0; i != name.size() && i != 126; ++i) sum += uint32_t(i + 1) * (uint8_t(name[i]) & 0x1fu);
    return sum & 0xffffu;
}
uint32_t new_blob_object() {
    if (!blob_objects.free.empty()) {
        const uint32_t at = blob_objects.free.back();
        blob_objects.free.pop_back();
        return at;
    }
    const uint32_t at = blobs_base + (blob_objects.mounts % 7u + blob_objects.used++) * blob_object_bytes;
    if (at + blob_object_bytes > blobs_end) crash("simulated blob objects exhausted");
    return at;
}
std::string blobs_path() { return std::string(shared->root) + "/xy-forever/blobs"; }
void drop_blob_object(std::map<std::string, uint32_t>::iterator file) {
    const uint32_t at = file->second, next = r32(at + 0x20), back = r32(at + 0x24);
    w32(back, next);
    w32(next + 4, back);
    memset(host(at), 0, blob_object_bytes);
    if (at >= blobs_base) blob_objects.free.push_back(at); // else a record of object_paths (rename_found)
    blob_objects.files.erase(file);
}
// lazy: yaffs has not loaded it since the mount (its +0x01, bit 0).
void add_blob_object(const std::string& name, const std::string& where, uint32_t at = 0, bool lazy = false) {
    if (!at) at = new_blob_object();
    blob_objects.files[name] = at;
    const uint32_t folder = blob_objects.folder, head = folder + 0x68, next = r32(head);
    memset(host(at), 0, blob_object_bytes);
    w32(at, lazy ? 0x100u : 0u);
    w32(at + 4, blob_sum(name));
    w32(at + 8, yaffs_device);
    w32(at + 0x1c, folder);
    w32(at + 0x20, next);
    w32(at + 0x24, head);
    w32(next + 4, at + 0x20);
    w32(head, at + 0x20);
    w32(at + 0x28, 1);
    // After a mount a file with several names may be a link here, the file itself kept under another one.
    struct stat st;
    const bool other = lazy && !lstat(where.c_str(), &st) && S_ISREG(st.st_mode) && st.st_nlink > 1;
    w32(at + 0x64, hardlink_of(where).empty() && !other ? object_type(where) : 4u);
}
timespec blobs_time() { // the host folder's last change
    struct stat st;
    if (lstat(blobs_path().c_str(), &st)) return {0, 0};
#if defined(__APPLE__)
    return st.st_mtimespec;
#else
    return st.st_mtim;
#endif
}
// Before object_paths restarts: a blob that A renamed into the folder (rename_found) gets a record of its own.
void keep_blob_objects() {
    std::vector<std::string> moved;
    for (const auto& file : blob_objects.files)
        if (file.second < blobs_base) moved.push_back(file.first);
    for (const std::string& name : moved) {
        drop_blob_object(blob_objects.files.find(name));
        add_blob_object(name, blobs_path() + "/" + name);
    }
}
// A changed what this path names (stock_files.ipp): its record goes or comes as yaffs's does.
void blob_changed(const std::string& where) {
    if (!blob_objects.folder || parent_of(where) != blobs_path()) return;
    const std::string name = where.substr(where.rfind('/') + 1);
    const auto file = blob_objects.files.find(name);
    if (file != blob_objects.files.end()) drop_blob_object(file);
    if (object_type(where)) add_blob_object(name, where);
    blob_objects.read = blobs_time(); // no need to read the folder for this one
}
// Every record as the folder is: at A's lookup of the folder, once a test or A changed it.
void blobs_read() {
    const timespec changed = blobs_time();
    if (changed.tv_sec == blob_objects.read.tv_sec && changed.tv_nsec == blob_objects.read.tv_nsec) return;
    blob_objects.read = changed;
    std::map<std::string, uint32_t> now;
    if (DIR* d = opendir(blobs_path().c_str())) {
        while (const dirent* e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) now[e->d_name] = 0;
        closedir(d);
    }
    for (auto file = blob_objects.files.begin(); file != blob_objects.files.end();) {
        const auto at = file++;
        if (!now.count(at->first)) drop_blob_object(at);
    }
    for (const auto& file : now)
        if (!blob_objects.files.count(file.first))
            add_blob_object(file.first, blobs_path() + "/" + file.first, 0, true);
}
void load_blob(uint32_t at) { // 88a00f26: its header read, once a mount
    if (!(r32(at) & 0x100u)) return;
    w32(at, 0);
    ++shared->blob_loads;
    header_cost();
}
// yaffs's search for a name (88a0175a): along the folder's list, each entry loaded, to the one that has it.
void search_blobs(const std::string& where) {
    if (!blob_objects.folder || parent_of(where) != blobs_path()) return;
    const auto file = blob_objects.files.find(where.substr(where.rfind('/') + 1));
    const uint32_t head = blob_objects.folder + 0x68, wanted = file == blob_objects.files.end() ? 0 : file->second;
    for (uint32_t at = r32(head); at != head; at = r32(at)) {
        load_blob(at - 0x20);
        ++shared->blob_steps;
        if (at - 0x20 == wanted) return;
    }
}
void blobs_mounted() { // a mount or an unmount: every object is gone
    if (blob_objects.folder) memset(host(blobs_base), 0xa5, (7 + blob_objects.used) * blob_object_bytes);
    const uint32_t mounts = blob_objects.mounts + 1;
    blob_objects = BlobObjects();
    blob_objects.mounts = mounts;
}
uint32_t object_at(const std::string& where);
uint32_t blobs_folder() {
    if (!blob_objects.folder) {
        const uint32_t at = blob_objects.folder = new_blob_object();
        memset(host(at), 0, blob_object_bytes);
        w32(at + 0x68, at + 0x68);
        w32(at + 0x6c, at + 0x68);
    }
    const uint32_t at = blob_objects.folder;
    w32(at + 8, yaffs_device);
    w32(at + 0x1c, object_at(parent_of(blobs_path())));
    w32(at + 0x64, 3);
    blobs_read();
    return at;
}
// The name of a blob's record; anything else is no yaffs object any more.
std::string blob_name(uint32_t at) {
    for (const auto& file : blob_objects.files)
        if (file.second == at) return file.first;
    crash("A used an object that yaffs no longer has: %08x", at);
}
void object_name(uint32_t at, char* text, uint32_t room) { // 88a0145e
    memset(text, 0, room);
    snprintf(text, room, "%s", blob_name(at).c_str());
}
void stat_fields(const struct stat& st, uint32_t* out) { // the stock yaffs stat record (889fa848)
    out[1] = uint32_t(st.st_ino);
    out[2] = uint32_t(st.st_mode);
    out[3] = uint32_t(st.st_nlink);
    out[7] = S_ISDIR(st.st_mode) ? 0 : uint32_t(st.st_size);
}
int object_stat(uint32_t at, uint32_t* out) { // 889fa848; the request's path must name this very object
    const std::string name = blob_name(at), asked = static_cast<const char*>(host(0x8803f6e0u));
    if (asked != "/yaffs2/xy-forever/blobs/" + name) crash("A answers %s with blob %s", asked.c_str(), name.c_str());
    struct stat st;
    memset(out, 0, 0x34);
    if (stat((blobs_path() + "/" + name).c_str(), &st)) return fail(errno);
    stat_fields(st, out);
    ++shared->object_stats;
    return 0;
}
uint32_t object_at(const std::string& where) {
    if (where.empty()) return 0;
    struct stat st;
    const uint32_t type = lstat(where.c_str(), &st) ? 0 : object_type(st);
    const std::string file = type && st.st_nlink > 1 ? hardlink_of(where) : std::string();
    if (where == blobs_path() && type == 3) return blobs_folder();
    if (parent_of(where) == blobs_path() && type) {
        blobs_folder();
        search_blobs(where);
        const auto blob = blob_objects.files.find(where.substr(where.rfind('/') + 1));
        if (blob != blob_objects.files.end()) {
            w32(blob->second + 0x34, st.st_mode);
            w32(blob->second + 0x64, file.empty() ? type : 4u);
            w32(blob->second + 0x68, object_at(file)); // a link's file
            return blob->second;
        }
    }
    uint32_t i = 0;
    while (i != object_paths.size() && object_paths[i] != where) ++i;
    if (i == object_paths.size()) {
        if (i == objects_max) crash("simulated yaffs objects exhausted");
        object_paths.push_back(where);
    }
    const uint32_t at = objects_base + i * object_bytes;
    memset(host(at), 0, object_bytes);
    w32(at + 0x1c, object_at(parent_of(where)));
    w32(at + 0x64, type);
    if (type) w32(at + 0x34, st.st_mode);
    w32(at + 8, yaffs_device);
    if (!file.empty()) { // type 4, its equivalent object
        w32(at + 0x64, 4);
        w32(at + 0x68, object_at(file));
    }
    if (r32(at + 0x64) == 2) {
        const std::string alias = link_text(where);
        if (alias.size() >= object_bytes - object_text) crash("simulated link text too long");
        memcpy(host(at + object_text), alias.c_str(), alias.size() + 1);
        w32(at + 0x68, at + object_text);
    }
    return at;
}
std::string object_path(uint32_t at) {
    if (at && at == blob_objects.folder) return blobs_path();
    if (at >= blobs_base && at < blobs_end) return blobs_path() + "/" + blob_name(at);
    const uint32_t i = (at - objects_base) / object_bytes;
    if (at < objects_base || i >= object_paths.size() || (at - objects_base) % object_bytes)
        crash("not a yaffs object");
    return object_paths[i];
}
std::string find_path(const std::string& relative, const char* path, int depth, std::string* parent, int* loop);
// Stock FollowLink (889fa134): a link's text from the root ("/...") or from the link's own folder.
std::string follow(std::string where, int depth, int* loop) {
    while (!where.empty() && object_type(where) == 2) {
        const std::string alias = link_text(where);
        where = find_path(alias[0] == '/' ? std::string() : parent_of(where), alias.c_str(), depth++, 0, loop);
    }
    return where;
}
std::string find_path(const std::string& relative, const char* path, int depth, std::string* parent, int* loop) {
    if (parent) parent->clear();
    if (depth > 5) {
        if (loop) *loop = 1;
        return std::string();
    }
    std::string dir = relative;
    const char* rest = path;
    if (dir.empty()) {
        if (!mounted() || strncmp(path, "/yaffs2", 7) || (path[7] && path[7] != '/')) return std::string();
        dir = shared->root;
        rest = path + 7;
    }
    for (;;) {
        while (*rest == '/') ++rest;
        const char* name = rest;
        while (*rest && *rest != '/') ++rest;
        const std::string part(name, size_t(rest - name));
        const char* after = rest;
        while (*after == '/') ++after;
        if (!*after) {                                  // the final name: not followed
            if (parent) *parent = dir;
            if (part.empty() || part == ".") return dir;
            if (part == "..") return parent_of(dir);
            const std::string where = dir + "/" + part;
            return object_type(where) ? where : std::string();
        }
        if (part == "..") dir = parent_of(dir);
        else if (part != ".") {
            const std::string where = dir + "/" + part;
            dir = object_type(where) ? follow(where, depth, loop) : std::string();
            if (!dir.empty() && object_type(dir) != 3) dir.clear();
        }
        if (dir.empty()) return std::string();
    }
}
uint32_t find_object(uint32_t relative, const char* path, int depth, uint32_t* parent, int* notdir, int* loop) {
    (void)notdir;
    std::string folder;
    const std::string where = find_path(relative ? object_path(relative) : std::string(), path, depth, &folder, loop);
    if (parent) *parent = object_at(folder);
    return object_at(where);
}

// A rename keeps the file's object: its record names the new folder (a replaced target's record goes).
int rename_found(const char* from, const char* to) {
    std::string a, b;
    const int result = rename_object(from, to);
    if (result || !to_host(from, a) || !to_host(to, b) || a == b) return result;
    for (std::string& path : object_paths)
        if (path == b) path = "(replaced)";
    for (std::string& path : object_paths)
        if (path == a) path = b;
    const std::string name = b.substr(b.rfind('/') + 1);
    const auto blob = blob_objects.files.find(name);
    for (size_t i = 0; i != object_paths.size(); ++i)
        if (object_paths[i] == b) {
            if (parent_of(b) == blobs_path() &&
                blob != blob_objects.files.end()) { // into blobs/: in its list, as it is
                drop_blob_object(blob);
                add_blob_object(name, b, objects_base + uint32_t(i) * object_bytes);
            }
            object_at(b);
            break;
        }
    return result;
}

uint32_t create_managed_alias(uint32_t directory, const char* name, uint32_t source) {
    const auto directory_path = object_path(directory);
    const auto base = object_path(source);
    namespace ml = xy_forever::managed_blob_link;
    const std::string alias = directory_path + "/" + name, blobs = blobs_path() + "/";
    const auto in = [](const std::string& where, const std::string& folder) {
        return where.compare(0, folder.size(), folder) == 0;
    };
    std::string scratch, packs;
    to_host("/yaffs2/xy-forever/tmp", scratch);
    to_host("/yaffs2/xy-forever/tmp/pkg-", packs); // an import's own staging folder
    const auto names = file_names(base);
    // stage: a scratch name for a blob, which may be a link itself (its file a pack's)
    const bool stage = directory_path == scratch && ml::temporary_path((std::string(ml::scratch) + name).c_str()) &&
                       (in(base, blobs) || std::any_of(names.begin(), names.end(),
                                                       [&](const std::string& other) { return in(other, blobs); }));
    const bool adopt = ml::valid_blob_path((std::string(ml::blob_dir) + name).c_str()) && in(alias, blobs) &&
                       in(base, packs); // a member's blob
    if (!stage && !adopt) crash("hardlink creator outside managed scratch");
    search_blobs(alias);
    if (object_type(alias)) return 0; // as stock: the name is taken
    int error = 0;
    const int32_t n = shared->link_fault; // fault hook
    const bool hit = n > 0 && (shared->link_fault = n - 1) == 0;
    if (hit && shared->link_fault_kind == 1) {
        log("fault: a hardlink refused");
        return 0;
    }
    if (!media(error) || write_fault(0, error, false) || link(base.c_str(), alias.c_str())) return 0;
    blob_changed(alias);
    add_name(base, alias);
    if (hit && shared->link_fault_kind == 2) shared->cut_after = 1; // the power cut right after it
    storage_op_done();
    return object_at(alias);
}
