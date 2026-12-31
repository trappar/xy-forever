// Part of storage_server.cpp, included there at this point: not compiled alone.
// A stat of a blob by its table (blob_table.hpp), as a look at a firmware's files asks for hundreds in a row.
namespace bt = blob_table;
bt::State blobs XYF_DATA = {0, 0, 0};
volatile U32 blobs_asked XYF_DATA = 0;  // stats of blobs since the last change
volatile U32 blobs_mounts XYF_DATA = 0; // cold_storage::mount_changes() at the last one
volatile U32 blobs_device XYF_DATA = 0; // the yaffs device of the table's folder
// Fewer in a row (an import looks at one and then writes) are not worth reading the folder's list.
const U32 blobs_worth = 8;
static_assert(XYF_BLOB_TABLE_END - XYF_BLOB_TABLE_BEGIN == bt::slots * 4, "the table's memory");

// load_blobs' place in the folder's list (0: its start) and the mount it belongs to.
uint32_t load_at XYF_DATA = 0;
U32 load_folder XYF_DATA = 0, load_mounts XYF_DATA = 0;
const U32 load_ms = 3;

void drop_blobs() {
    load_at = 0;
    blobs.folder = 0;
    blobs_asked = 0;
}

struct BlobMemory {
    U32 device;
    U32 word(U32 at) const { return ::word(at); }
    U32 half(U32 at) const { return *XYF_PTR(volatile uint16_t*, at); }
    U32 byte(U32 at) const { return ::byte(at); }
    volatile U32& slot(U32 i) const { return ::word(XYF_BLOB_TABLE_BEGIN + i * 4); }
    bool object(U32 at, U32 folder) const {
        return !(at & 3u) && at >= object_low && at <= object_high - 0x70u && ::word(at + yaffs_device_at) == device &&
               ::word(at + object_parent) == folder;
    }
    void name(U32 at, char* text) const { a_side::object_name(at, text); }
};

bool find_blobs(U32& folder) {
    uint32_t device = 0;
    U32 home = 0;
    if (retained_lookup::stock121_yaffs_device(device) != retained_lookup::Result::ok || word(device + 0xe4u) != 1 ||
        !managed_home(device, home) || !managed_directory(home, "blobs", device, folder))
        return false;
    blobs_device = device;
    return true;
}
// Reads the folder from its start: the table is empty until the first search.
bool start_blobs() {
    U32 folder = 0;
    if (!find_blobs(folder)) return false;
    BlobMemory memory = {blobs_device};
    bt::start(blobs, memory, folder);
    return true;
}
// path's blob from the table: its stat record in record (the stock one: 889fa848 fills it for a stat by path too).
bool blob_record(const char* path, U32* record) {
    if (!mounted || !managed_blob_link::valid_blob_path(path) || !spans_match()) return false;
    const U32 mounts = cold_storage::mount_changes();
    if (blobs_mounts != mounts) drop_blobs();
    blobs_mounts = mounts;
    if (blobs_asked != blobs_worth && ++blobs_asked != blobs_worth) return false;
    if (!blobs.folder && !start_blobs()) {
        blobs_asked = 0; // not again at once
        return false;
    }
    BlobMemory memory = {blobs_device};
    const U32 object = bt::find(blobs, memory, path + sizeof(managed_blob_link::blob_dir) - 1);
    return object && a_side::object_stat(object, record) == 0;
}
bool serve_blob_stat(U32 request, Stock121PeerSession& session) {
    if (!blob_record(path_copy, const_cast<U32*>(folder_body))) return false;
    body_reply(request, session, 0x34, 0, 0);
    return true;
}
// yaffs loads a file's header on its first use after a mount from the checkpoint, and a new name in blobs/ makes it load
// every one there first: 1 s for 2,650. Here the ones not loaded yet, for load_ms. True: more are left. What is loaded
// stays so until the next mount; a change of names only starts the walk along the list over, which reads no header twice.
bool load_blobs() {
    if (!mounted || !spans_match()) return false;
    const U32 mounts = cold_storage::mount_changes();
    if (load_mounts != mounts) load_at = 0;
    load_mounts = mounts;
    if (!load_at) {
        if (!find_blobs(load_folder)) return false;
        load_at = word(load_folder + bt::folder_list);
    }
    const uint64_t from = xyf::clock::cycles();
    BlobMemory memory = {blobs_device};
    do {
        const U32 object = bt::unloaded(load_at, memory, load_folder);
        if (object) a_side::object_load(object);
        if (!load_at) return false;
    } while (xyf::clock::cycles() - from < uint64_t(load_ms) * 400000u); // 400 MHz
    return true;
}
