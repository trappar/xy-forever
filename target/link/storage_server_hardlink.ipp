// Included by storage_server.cpp after the normal mount/marker helpers: the managed content links.
namespace HP = xyf::usbp;
constexpr U32 yaffs_device_at = 0x08, yaffs_mode_at = 0x34;
constexpr U32 yaffs_file = 1, yaffs_hardlink = 4;
#if defined(XYF_SIM)
// The simulator reserves a separate pool for its fake lookup objects.
constexpr U32 object_low = 0x8aaa0000u, object_high = 0x8b000000u;
#else
constexpr U32 object_low = cold_heap::arena_base, object_high = cold_heap::arena_end;
#endif

bool managed_object(U32 at, U32 device) {
    return !(at & 3u) && at >= object_low && at <= object_high - 0x70u && word(at + yaffs_device_at) == device;
}
// Raw lookup of one fixed component. Do not follow an alias in the parent
// walk or accept a name whose reported parent differs from its real parent.
__attribute__((noinline)) bool hardlink_lookup(U32 dir, const char* name, U32 device, U32& result) {
    int notdir = 0, loop = 0;
    U32 parent = 0;
    result = stock<0x889fa2beu, U32>(dir, name, 0, 0, &parent, &notdir, &loop);
    if (notdir || loop || (dir && parent != dir)) return false;
    if (!result) return dir != 0;
    return managed_object(result, device) && (!dir || word(result + object_parent) == dir);
}

__attribute__((noinline, noclone)) U32 hardlink_create_alias(U32 dir, const char* name, U32 source) {
    // Stock YAFFS generic object creator, type 4. The two object pointers
    // were obtained on this same mount. It returns the new alias or null.
    return stock<0x88a0199au, U32>(yaffs_hardlink, dir, name, 0u, 0u, 0u, source, static_cast<const char*>(0), 0u);
}

namespace ml = managed_blob_link;

bool managed_directory(U32 parent, const char* name, U32 device, U32& child) {
    return hardlink_lookup(parent, name, device, child) && child && word(child + object_type) == type_folder;
}

// XY Forever's folder on the mount of device.
bool managed_home(U32 device, U32& home) {
    U32 mount_dir = 0;
    return managed_directory(0, "/yaffs2", device, mount_dir) &&
           managed_directory(mount_dir, "xy-forever", device, home);
}

struct ManagedObjects {
    U32 device, tmp, source;
};

U32 managed_objects(const char* name, const char* hash, ManagedObjects& found) {
    uint32_t retained = 0;
    if (retained_lookup::stock121_yaffs_device(retained) != retained_lookup::Result::ok) return HP::s_storage;
    found.device = retained;
    if (word(found.device + 0xe4u) != 1 || word(found.device + 0xe8u) != 0) return HP::s_storage;
    U32 xyf_dir = 0, blobs = 0, alias = 0;
    if (!managed_home(found.device, xyf_dir) || !managed_directory(xyf_dir, "tmp", found.device, found.tmp) ||
        !hardlink_lookup(xyf_dir, "blobs", found.device, blobs))
        return HP::s_refused;
    if (!blobs) return HP::s_not_found;
    if (word(blobs + object_type) != type_folder || !hardlink_lookup(blobs, hash, found.device, found.source))
        return HP::s_refused;
    if (!found.source) return HP::s_not_found;
    if (word(found.source + object_type) == yaffs_hardlink) { // a pack's file (adopt): the link's own
        found.source = word(found.source + object_alias);
        if (!managed_object(found.source, found.device)) return HP::s_refused;
    }
    if (word(found.source + object_type) != yaffs_file || !hardlink_lookup(found.tmp, name, found.device, alias) ||
        alias)
        return HP::s_refused;
    return HP::s_ok;
}

U32 stage_managed_link(const char* name, const ManagedObjects& found) {
    if ((word(found.source + yaffs_mode_at) & 0777u) != 0444u) return HP::s_state;
    const U32 created = hardlink_create_alias(found.tmp, name, found.source);
    U32 alias = 0;
    if (!created || !hardlink_lookup(found.tmp, name, found.device, alias) || alias != created ||
        word(alias + object_type) != yaffs_hardlink || word(alias + object_alias) != found.source)
        return HP::s_storage;
    return HP::s_ok;
}

// The real folder holding path's last name (name: that name), each folder on the way looked up as itself (0: not so).
__attribute__((noinline)) U32 folder_of(char* path, U32 device, char*& name) {
    U32 folder = 0;
    name = path; // the first one is looked up with its slash, "/yaffs2"
    for (char* p = path + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = 0;
        const bool there = managed_directory(folder, name, device, folder);
        *p = '/';
        if (!there) return 0;
        name = p + 1;
    }
    return folder;
}

bool managed_device(U32& device) { // the mounted volume, open for writing
    uint32_t retained = 0;
    if (retained_lookup::stock121_yaffs_device(retained) != retained_lookup::Result::ok) return false;
    device = retained;
    return word(device + 0xe4u) == 1 && word(device + 0xe8u) == 0;
}
// path's folder (folder_of: every folder from /yaffs2 down to it looked up here as a real one, not a link; name: the
// last name) lies outside the updater's inbox: path runs through xy-forever, and the inbox is absent or a real folder
// of /yaffs2, not a link that may lead into ours. False proves nothing: the caller walks the parents.
bool outside_inbox(char* path, U32 device, char*& name, U32& folder) {
    folder = folder_of(path, device, name);
    const char* const ours = "/yaffs2/xy-forever/";
    for (U32 i = 0; ours[i]; ++i)
        if (path[i] != ours[i]) return false;
    U32 root = 0, inbox = 0;
    return folder && managed_directory(0, "/yaffs2", device, root) && hardlink_lookup(root, "upgrade", device, inbox) &&
           (!inbox || word(inbox + object_type) == type_folder);
}

// adopt: path (create's, closed) gets its second name, the blob hash names: one link, whole or not there after a cut. The
// creator itself looks for the name in blobs/ and makes nothing when one is there. Nothing is renamed, removed or
// written over, so the marker needs no look.
U32 adopt_managed(char* path, const char* hash) {
    U32 device = 0;
    if (!managed_device(device)) return HP::s_storage;
    char blob[max_path];
    ml::blob_path(blob, hash);
    char *name = 0, *blob_name = 0;
    U32 folder = 0, source = 0, alias = 0;
    const U32 blobs = folder_of(blob, device, blob_name); // the same proof for blob: a fixed path through xy-forever
    const bool outside = outside_inbox(path, device, name, folder) && blobs;
    if (!blobs || !folder) return HP::s_refused;
    if (!hardlink_lookup(folder, name, device, source)) return HP::s_refused;
    if (!source) return HP::s_not_found;
    if (word(source + object_type) != yaffs_file || (word(source + yaffs_mode_at) & 0777u) != 0444u)
        return HP::s_refused;
    protect_reset(); // the marker and the inbox: asked anew, as serve_engine does
    if (!outside && (reaches_protected(path) || reaches_protected(blob))) return HP::s_refused;
    const U32 created = hardlink_create_alias(blobs, blob_name, source);
    if (!hardlink_lookup(blobs, blob_name, device, alias)) return HP::s_storage;
    if (!created) return alias ? HP::s_state : HP::s_storage;
    if (alias != created || word(alias + object_type) != yaffs_hardlink || word(alias + object_alias) != source)
        return HP::s_storage;
    return HP::s_ok;
}

// Create a new scratch file. Only restore requests a writable one.
U32 create_managed(cold_storage::Stock121ReadOnlySession& storage, bool writable) {
    if (!write_root(path_copy) || file_engine::decide_engine(file_engine::op_write, path_copy) != file_engine::allow)
        return HP::s_refused;
    U32 device = 0, folder = 0;
    char* name = 0;
    protect_reset(); // the marker and the inbox: asked anew
    const bool outside = managed_device(device) && outside_inbox(path_copy, device, name, folder);
    // Proven outside, only a name already there could reach them, and the exclusive open takes none.
    if (!outside && reaches_protected(path_copy)) return HP::s_refused;
    managed_blob_out = storage.managed_blob_create(path_copy, writable);
    return managed_blob_out >= 0 ? HP::s_ok : HP::s_storage;
}

// put: B's piece is the write request's body (+0x20, its bytes +0x24), as the stock write executor reads it (the
// stock receiver stores the count at +0x18 too).
U32 put_managed(cold_storage::Stock121ReadOnlySession& storage, U32 request, U32& detail) {
    const U32 bytes = word(request + 0x24);
    if (!bytes || bytes > ml::piece_bytes || word(request + 0x18) != bytes || !word(request + 0x20)) {
        close_managed_blob(storage);
        return HP::s_bad_request;
    }
    if (storage.managed_blob_write(managed_blob_out, XYF_PTR(const void*, word(request + 0x20)), bytes) !=
        cold_storage::Result::ok) {
        close_managed_blob(storage);
        return HP::s_storage;
    }
    detail = bytes;
    return HP::s_ok;
}

// A has separate SDRAM at B's read-ahead addresses. One request at a time: B takes this
// body before another request can reuse it. Only the fresh scratch file is ever written.
U32 copy_page(cold_storage::Stock121ReadOnlySession& storage, U32& bytes) {
    auto* data = XYF_PTR(uint8_t*, XYF_READ_BUFFER_BEGIN);
    while (bytes < ml::copy_bytes) {
        const int n = storage.copy_read(copy_input, data + bytes, ml::piece_bytes);
        if (n < 0 || U32(n) > ml::piece_bytes) return HP::s_not_found;
        if (n && storage.managed_blob_write(managed_blob_out, data + bytes, U32(n)) != cold_storage::Result::ok)
            return HP::s_storage;
        bytes += U32(n);
        if (U32(n) < ml::piece_bytes) break;
    }
    return HP::s_ok;
}
void copy_reply(U32 request, Stock121PeerSession& session, U32 bytes, U32 code) {
    const U32 buffer = XYF_READ_BUFFER_BEGIN;
    static_assert(ml::copy_bytes <= XYF_READ_BUFFER_END - buffer, "one copy page");
    for (U32 i = code ? 0u : bytes; i < ml::copy_bytes; ++i) byte(buffer + i) = 0;
    stock<0x889f4f10u, void>(buffer, ml::copy_bytes);
    word(request + 0x20) = buffer;
    word(request + 0x24) = ml::copy_bytes;
    session.reply(request, code ? ~0u : bytes, code);
}

bool managed_link_query(void* context, U32 request, Stock121PeerSession& session) {
    const U32 arg = word(request + 8), op = arg & 0xffu;
    const bool put = word(request) == file_engine::write_class && byte(request + 5) == 0x2bu;
    const bool copy =
        word(request) == sector_class && byte(request + 5) == 0x2fu && word(request + 0x18) == ml::copy_page;
    const bool path = word(request) == path_class && byte(request + 5) == 0x21u;
    if (!copy && ((!put && !path) || (arg & ml::mask) != ml::tag)) return false;
    rename_armed = 0;
    drop_blobs();
    const char* hash = 0;
    U32 code = HP::s_ok, detail = 0;
    if (arg >> 24 != ml::version) code = HP::s_unsupported;
    else if (copy || put) {
        if (arg != (copy ? ml::copy_handle : ml::put_handle)) code = HP::s_bad_request;
    } else if (word(request + 0x18) != path_buffer) code = HP::s_bad_request;
    else if (op == ml::create || op == ml::restore || op == ml::source) {
        U32 n = 0;
        while (n != max_path && (path_copy[n] = char(byte(path_buffer + n)))) ++n;
        if (n == max_path || (op != ml::source && !ml::scratch_path(path_copy))) code = HP::s_bad_request;
    } else if (op == ml::stage) {
        for (U32 i = 0; i != ml::frame_bytes; ++i) path_copy[i] = char(byte(path_buffer + i));
        if (!ml::decode(path_copy, hash)) code = HP::s_bad_request;
    } else if (op == ml::adopt) {
        for (U32 i = 0; i != max_path; ++i) path_copy[i] = char(byte(path_buffer + i));
        if (!ml::decode_adopt(path_copy, hash) ||
            file_engine::decide_engine(file_engine::op_write, path_copy) != file_engine::allow)
            code = HP::s_bad_request;
    } else if (op != ml::close) code = HP::s_bad_request;
    if (!code) {
        latch(session);
        // B's own files (its source) may stay open while it writes create's file; a link needs none.
        const bool state = op == ml::close         ? managed_blob_active() :
                           copy                    ? managed_blob_out >= 0 && copy_input >= 0 :
                           put || op == ml::source ? managed_blob_out >= 0 && copy_input < 0 :
                                                     !managed_blob_active();
        if (boot_selected() || ((op == ml::stage || op == ml::adopt) && held_files()) || !window_open ||
            engine != entry_write || !state || window_result != U32(cold_storage::Result::ok))
            code = HP::s_busy;
        else if (engine_refused || !spans_match() || xyf::spans::mismatch(ml::creator_spans)) code = HP::s_identity;
        else {
            auto& storage = *static_cast<cold_storage::Stock121ReadOnlySession*>(context);
            window_touched = 1;
            if (op == ml::put) code = put_managed(storage, request, detail);
            else if (op == ml::create || op == ml::restore) code = create_managed(storage, op == ml::restore);
            else if (op == ml::source) {
                copy_input = storage.copy_open(path_copy);
                if (copy_input < 0) code = HP::s_not_found;
            } else if (copy) code = copy_page(storage, detail);
            else if (op == ml::close) {
                if (!close_managed_blob(storage)) code = HP::s_storage;
                else detail = 1;                                          // closed: B's hash names it
            } else if (op == ml::adopt) code = adopt_managed(path_copy, hash);
            else {
                const char* name = path_copy + sizeof(ml::scratch) - 1;
                ManagedObjects found = {};
                code = managed_objects(name, hash, found);
                if (!code) code = stage_managed_link(name, found);
            }
        }
    }
    if (copy) copy_reply(request, session, detail, code);
    else session.reply(request, code, detail);
    return true;
}
