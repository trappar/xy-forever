#ifndef XYF_MTP_RESPONDER_HPP
#define XYF_MTP_RESPONDER_HPP
#include "ldr.hpp"
// The MTP (PTP) responder core, freestanding (no heap, no libc), no USB. The transport hands it
// whole bulk-OUT transfers (receive), takes the bulk-IN byte stream (take: data container, then the
// response container; one container per IN phase, so the transport ends a phase whose length is a
// multiple of the packet size with a ZLP), forwards the class request Cancel (cancel) and asks the
// device status (device_status). All storage work happens in step(), at most one file call per step,
// so B's main loop can run it between USB services (docs/hardware/usb.md).
//
// Two storages: "system" (system_storage) rooted at /yaffs2, "user" (user_storage) rooted at /fat32, the
// stock OS's own files (projects, samples, presets), which A serves with its own FAT layer. A storage id of
// 0xffffffff (all) names system. Changes (SendObjectInfo, SendObject, DeleteObject, renames) anywhere below
// /yaffs2/ (the write rule) except /yaffs2/bootloader.dev (the dev-menu marker) and /yaffs2/upgrade
// and below (the stock updater's inbox), both ASCII case ignored: those are read-only (ProtectionStatus 1):
// creating answers Access_Denied, deleting Object_WriteProtected; and anywhere below /fat32/. The engine's policy (B, then A, which also follows
// links) refuses the same. A rename stays in its storage (the name changes, never the folder).
//
// Object handles are assigned when a folder is listed (or an object created), from a bounded table (Table: max_handles
// objects); the same path keeps its handle while it stays in the table. OpenSession and CloseSession clear the table.
// A full table lets the least recently used object go to make room: a file first, else a folder with what is below it,
// and of each one the client asked about (an operation named it) before one only listed, so a depth-first walk keeps
// the handles it has not reached yet; never one the operation in progress uses (its stamp is the operation's clock). A
// handle is its slot and the slot's generation (slot | generation << 16), new each time the slot is taken: a handle
// whose object went answers Invalid_ObjectHandle and never reaches another object. A client that walks the whole tree
// (libmtp) or browses many folders keeps working. A folder with more entries than the table holds lists as many as fit
// (MTP has no answer for "and more"); deleting it still removes everything.
// An object is found by its folder and name through a hash index, and the least recently used one is the end of a
// list, so no operation's work per entry grows with the table. Names are not all kept: they share a ring (name_pool
// bytes: 5,532 names of 64 bytes) where a new one takes the oldest one's place, and the object keeps two 32-bit hashes
// and the length. An operation on an object whose name went first reads its folder again (names_step) and takes the
// name that matches, with those after it, which a client asks about next. A listing keeps its first names, for the same
// reason.
// DeleteObject of a folder removes everything inside it too, links never followed (PTP; OpenMTP relies on it): one
// file call per step, the first failure answers Partial_Deletion. The client waits for the response (go-mtpx: 15 s; a file takes about 5 ms).
// Limits: GetObjectHandles with parent 0 lists the root only (no recursive "all objects"); file sizes are 32-bit.
//
// MTP object properties (go-mtpfs / go-mtpx read ObjectSize through GetObjectPropValue; renames are
// SetObjectPropValue ObjectFileName): GetObjectPropsSupported, GetObjectPropDesc, GetObjectPropValue (from
// the handle table, no file call), SetObjectPropValue (ObjectFileName only: a rename where writable() allows
// both names; A refuses an existing new name: Invalid_ObjectProp_Value; any other property Access_Denied), GetObjectPropList for one object at depth
// 0 (answered, not listed in DeviceInfo: a client that sees it asks for whole trees, which is not answered).
// Properties: object_props below. DateModified is a fixed date (the file client has no times yet).
namespace xyf_core { namespace mtp {
typedef unsigned short U16;
// FileOps results: >= 0 done (open: a handle; read/write: bytes), else one of these.
enum FileError : int {
    f_not_found = -2,
    f_storage = -5,
    f_refused = -13,
    f_exists = -17,
    f_not_empty = -93,
    f_link = -110
};
static const U32 max_name = 254;                         // UTF-8 bytes of one name
struct Entry {
    U32 kind;
    U32 size;
    char name[max_name + 2];
};   // kind 0 file, 1 folder, 2 other
// The storage calls, shaped like processor B's file client (target/link/file_client.hpp): one page of a
// folder (entries after skip, each with its stat; more = 1 when the folder goes on), stat, statfs,
// open/read/write/seek/close (read, write <= chunk bytes), mkdir, unlink, rmdir, rename. A write may return
// before the bytes are stored (B's adapter leaves the request out); its failure then comes from the next write or
// the close, and SendObject fails (the upload removed) when the close fails.
struct FileOps {
    void* context;
    int (*list)(void* context, const char* folder, U32 skip, Entry* out, U32 room, U32& count, U32& more);
    int (*stat)(void* context, const char* path, Entry& out);                 // kind and size
    int (*space)(void* context, const char* path, U32& block, U32& blocks, U32& free_blocks);
    int (*open)(void* context, const char* path, bool write);                 // write: create/truncate
    int (*read)(void* context, int fd, Byte* out, U32 count);
    int (*write)(void* context, int fd, const Byte* data, U32 count);
    int (*seek)(void* context, int fd, U32 offset);
    int (*close)(void* context, int fd);
    int (*mkdir)(void* context, const char* path);
    int (*unlink)(void* context, const char* path);
    int (*rmdir)(void* context, const char* path);
    int (*rename)(void* context, const char* from, const char* to);
    // Hooks (optional, null: none): prepare runs before an operation that reaches the files; nonzero is the
    // response instead (Device_Busy while another user holds B's file client), r_hold: not yet (the operation
    // waits, unanswered and taking no more bytes, and prepare runs again at the next step). log sees every operation:
    // code, first parameter, response code, data: 1 a data phase came in, 2 one went out, 3 an unasked data
    // phase was dropped (code = its container code).
    // log gets the operation's parameters (params[0..2]; nparams of them came with the command).
    U32 (*prepare)(void* context);
    void (*log)(void* context, U32 code, const U32* params, U32 nparams, U32 response, U32 data);
    // SendObject: upload opens a temporary file for path (size: the announced bytes; tag: the handle) and
    // returns its handle for write/close, the name untouched; commit (after close) renames it onto path in one
    // step, replacing a file there (keep; /fat32: an unlink, then the rename), or removes it (!keep). 0 done, else a
    // FileError.
    int (*upload)(void* context, const char* path, U32 size, U32 tag);
    int (*commit)(void* context, const char* path, bool keep);
    // (optional, null: none): GetObject and GetPartialObject will read count more bytes from fd, in order, until
    // its close; the adapter may start reading them now (read-ahead) and answer the reads from what came.
    void (*ahead)(void* context, int fd, U32 count);
};
static const U32 chunk = 1024;                           // bytes per read or write call (file_client::chunk)
// the piece a transfer's read or write call moves, chunk up to buffer_bytes (set_piece; default_piece, the
// stock client's own 4 KiB, measured on the device: +16% write, +26% read over chunk). A read then fills what the
// IN staging has room for, at least chunk at a time.
static const U32 buffer_bytes = 4096;                    // largest OUT transfer; IN staging
static const U32 default_piece = buffer_bytes;
static const U32 max_handles = 13312, name_buckets = 8192, name_pool = 370688;   // Table: 768 KiB
static const U32 page = 16;                              // entries per list call
static const U32 max_path = 240;                         // with the NUL (file_engine::max_path)
static const U32 system_storage = 0x00010001u, user_storage = 0x00020001u;
static const U32 storages = 2;                           // 0 system (/yaffs2), 1 user (/fat32)
// Container types, operation and response codes (PTP 1.1 / MTP 1.1).
enum : U16 { t_command = 1, t_data = 2, t_response = 3 };
enum : U16 {
    op_get_device_info = 0x1001,
    op_open_session = 0x1002,
    op_close_session = 0x1003,
    op_get_storage_ids = 0x1004,
    op_get_storage_info = 0x1005,
    op_get_object_handles = 0x1007,
    op_get_object_info = 0x1008,
    op_get_object = 0x1009,
    op_delete_object = 0x100b,
    op_send_object_info = 0x100c,
    op_send_object = 0x100d,
    op_get_device_prop_desc = 0x1014,
    op_get_device_prop_value = 0x1015,
    op_get_partial_object = 0x101b,
    op_get_object_props_supported = 0x9801,
    op_get_object_prop_desc = 0x9802,
    op_get_object_prop_value = 0x9803,
    op_set_object_prop_value = 0x9804,
    op_get_object_prop_list = 0x9805
};
// object property codes and data types.
enum : U16 {
    p_storage_id = 0xdc01,
    p_object_format = 0xdc02,
    p_protection_status = 0xdc03,
    p_object_size = 0xdc04,
    p_object_file_name = 0xdc07,
    p_date_modified = 0xdc09,
    p_parent_object = 0xdc0b,
    p_puoid = 0xdc41,
    p_name = 0xdc44
};
enum : U16 { d_u16 = 0x0004, d_u32 = 0x0006, d_u64 = 0x0008, d_u128 = 0x000a, d_string = 0xffff };
static const char fixed_date[] = "20250101T000000";      // DateModified, ObjectInfo's dates
static const U32 prop_friendly_name = 0xd402;            // the only device property (a string, read-only)
enum : U16 {
    r_ok = 0x2001,
    r_general_error = 0x2002,
    r_session_not_open = 0x2003,
    r_not_supported = 0x2005,
    r_incomplete_transfer = 0x2007,
    r_invalid_storage_id = 0x2008,
    r_invalid_object_handle = 0x2009,
    r_store_full = 0x200c,
    r_object_write_protected = 0x200d,
    r_access_denied = 0x200f,
    r_partial_deletion = 0x2012,
    r_no_valid_object_info = 0x2015,
    r_device_busy = 0x2019,
    r_hold = 1, // prepare's "not yet": no response (mtp_responder.hpp FileOps)
    r_device_prop_not_supported = 0x200a,
    r_invalid_parent = 0x201a,
    r_invalid_parameter = 0x201d,
    r_session_already_open = 0x201e,
    r_invalid_dataset = 0x2023,
    r_invalid_object_prop_code = 0xa801,
    r_invalid_object_prop_value = 0xa803,
    r_specification_by_group_unsupported = 0xa807,
    r_specification_by_depth_unsupported = 0xa808
};
enum : U16 { f_undefined = 0x3000, f_association = 0x3001 };
// The write rule (pure): below /yaffs2/, first name not "upgrade", not the marker /yaffs2/bootloader.dev
// (ASCII case ignored); or below /fat32/.
bool writable(const char* path);
// Left out of every listing (pure): /yaffs2/xy-forever/blobs, the imported packs' files by hash (thousands of them:
// nothing to browse, and a client that walks the whole tree would list every one).
bool hidden(const char* folder, const char* name, U32 kind);
// The depth rule (target/link/file_engine.hpp; /yaffs2 only): a new folder at most 6 names below /yaffs2, a new
// file at most 7 (deeper hangs the stock dev-menu MTP, then Track 5). SendObjectInfo answers Access_Denied
// past it; B's policy refuses the same when the folder is made or the file opened.
inline bool within_depth(const char* path, bool folder) {
    if (path[1] != 'y') return true;                     // /fat32: no depth rule
    U32 names = 0;
    for (U32 i = 7; path[i]; ++i)
        if (path[i] != '/' && path[i - 1] == '/') ++names;
    return names <= 6u + (folder ? 0u : 1u);
}

// The object table, outside the Responder for its size. Objects are numbered from 1 (0: a storage's root, or none).
struct Object {
    U16 parent;
    U16 chain;                 // the next one of its hash bucket (a free slot: the next free one)
    U16 older, newer;          // its neighbours in its list (Responder::oldest)
    U16 gen, stamp; // the slot's generation (the handle's high half); the clock of the last operation that used it
    U16 inside; // objects whose parent it is
    Byte name_len;
    Byte kind : 1, used : 2; // used: 1 listed, 2 asked about (an operation named it), 0 a free slot
    Byte fresh : 1; // kind, size known
    Byte store : 1; // its storage (0 system, 1 user), the same as its parent's
    Byte held : 1; // its name is in the ring
    Byte list : 2;
    U32 size;
    U32 hash, name_at; // of its name; the name's place in names (not held: the name's second hash)
};
struct Table {
    Object objects[max_handles];
    U16 buckets[name_buckets];
    U16 listed[max_handles]; // the listing in progress, in the folder's order
    Byte names[name_pool]; // the ring: {U16 object, U8 length, the name} each, never across the end
};
static_assert(sizeof(Table) == 0xc0000, "the object table's room (target/boot/cold_layout.hpp)");

class Responder {
public:
    void init(const FileOps& ops, Table& table); // also a device reset: no session
    // One bulk-OUT transfer, or a part (<= buffer_bytes) -> bytes taken; the transport offers the rest again. 0: not
    // now (it calls step() first; this is the USB backpressure: the urb stays held). An upload takes only what fills
    // its piece, so file offsets stay multiples of it however the transfers are cut (the container's header shifts
    // them by 12 bytes, and a write that starts inside a sector costs /fat32 another one).
    U32 receive(const Byte* data, U32 count);
    U32 pending() const { return cancelling ? 0 : out_len - out_pos; }
    U32 take(Byte* out, U32 room); // bulk-IN bytes
    // One bounded piece of work (at most one file call). false: nothing to do until the host acts.
    bool step();
    void cancel() { cancelling = 1; } // class request Cancel (may come from an interrupt)
    void reset() {
        resetting = 1;
        cancelling = 1;
    } // Device Reset, bus reset: cancel, then no session
    // An operation is in flight (it may hold a file): other users of the file client must wait.
    bool busy() const { return cancelling || phase != p_idle || fd >= 0; }
    U32 staged_length() const; // the length of the container at the IN head (0: < 4 bytes)
    bool session_open() const { return session != 0; }
    U16 device_status() const { return cancelling || phase == p_close ? r_device_busy : r_ok; }
    U32 handles_used() const { return live; }
    // GetObjectInfo of an object whose kind and size came from the last listing of its folder
    // (or from our own change) is answered from the handle table at once: no file call, no prepare. invalidate()
    // forgets every such fact (the next GetObjectInfo stats); the session calls it on every change made outside
    // MTP (serial file commands, jobs). A listing marks its folder's children stale first, then fresh as listed.
    void invalidate();
    U32 cache_hits() const { return hits; }
    void set_piece(U32 bytes) { piece = bytes < chunk ? chunk : bytes > buffer_bytes ? buffer_bytes : bytes; }
    // (USB mode Serial): nonzero, every operation but GetDeviceInfo answers this response as it starts and an
    // open session ends; 0 (init): answered as usual.
    void refuse(U16 response) { refusal = response; }
    U32 piece_bytes() const { return piece; }
    // DeviceInfo's SerialNumber (0 or empty: "0"), as the stock dev-menu MTP's: the unit's own serial, which
    // the stock 88a0fd5e copies from its iSerialNumber. Kept by pointer: the text must outlive the session.
    void set_serial(const char* text) { serial = text; }

private:
    // p_held: prepare said r_hold; p_names: names of the objects the operation uses are read again first
    enum Phase : U32 { p_idle, p_data, p_work, p_close, p_held, p_names };
    enum { lists = 4 };
    FileOps ops;
    volatile U32 cancelling, resetting;
    U32 data_flag;
    U32 phase, stage, session, tid, nparams, params[5];
    U16 code;
    // OUT data phase
    U32 data_total, data_got, data_seen, in_len;
    Byte in[buffer_bytes];
    // IN staging
    U32 out_len, out_pos;
    Byte out[buffer_bytes + 64];
    // the operation in progress
    int fd;
    U32 left, failed, result, target, skip, more, count, offset, opened;
    Entry entries[page];
    char path[max_path];
    U32 pending_handle, pending_size, pending_new; // SendObjectInfo -> SendObject (new: no such name before)
    Table* table;
    Object* objects; // table->objects
    U32 top, free_slot, live; // slots ever taken; the first free one below; objects in use
    // By use, each from the oldest: files asked about, files listed, folders asked about, folders listed (evict's order).
    U16 oldest[lists], newest[lists];
    U32 facts; // an object may be fresh
    U32 subject; // the object the operation names (0: none)
    // The ring of names: [names_head, names_tail), or wrapped: [names_head, names_end) then [0, names_tail).
    U32 names_head, names_tail, names_end, names_wrapped;
    U16 clock; // counts operations (stamps: which objects are recently used)
    U32 hits;
    U32 piece; // set_piece (init: default_piece)
    U32 refusal; // refuse (init: 0)
    const char* serial; // set_serial (init: 0)
    bool cached_info(); // GetObjectInfo from the table (true: answered)
    void object_info(U32 handle, const char* where); // the ObjectInfo dataset and the response

    void clear_objects();
    void respond(U16 code, U32 n = 0, U32 a = 0, U32 b = 0, U32 c = 0);
    void command(const Byte* data, U32 count);
    void start();
    bool work();
    U32 store; // the storage of the operation's root (a storage id parameter; an object's own otherwise)
    bool path_of(U32 handle, char* out) const; // handle 0: store's root
    U32 find(U32 parent, const char* name) const;
    U32 add(U32 parent, const char* name, U32 kind, U32 size, bool listing = false);
    U32 take_slot(); // (0: full of objects in use)
    void index(U32 handle); // into its hash bucket
    void unindex(U32 handle);
    void unlist(U32 handle); // out of its list
    void enlist(U32 handle); // the newest of the list for its kind and use, used by this operation
    void use(U32 handle);
    void known(U32 handle); // its kind and size (fresh)
    void forget(U32 handle); // a deleted object (and what was below it)
    void forget_inside(U32 handle); // what is below it
    void let_go(U32 handle); // its slot free, its name's bytes no longer live
    bool evict(); // the least recently used object not in use let go, as above (false: none can go)
    void hash_name(U32 handle, const char* name);
    bool hold_name(U32 handle, const char* name, bool listing); // into the ring (listing: not over its own names)
    bool drop_oldest_name(bool listing);
    bool needed(U32 handle) const; // the operation's object, the pending one or a folder of theirs: its name stays
    bool names_held(U32 handle) const; // its name and its folders'
    bool names_step(); // p_names: one page of a folder whose names are needed again
    void deny(U32 response); // the operation ends with response, after its data phase
    void touch(U32 handle); // handle and its folders used by this operation
    U32 inside(U32 handle) const; // a client's handle as the table's (0 and 0xffffffff as they are; stale: invalid)
    U32 outside(U32 handle) const; // the table's handle as the client sees it
    bool valid(U32 handle) const;
    bool parent_of(U32 param, U32& parent); // the root: store stays as the storage parameter set it
    bool store_of(U32 id); // a storage id (0xffffffff: system) into store; false: none of ours
    Byte* begin_data(U32 payload); // reserves header + payload in out
    void end_data(U32 payload);
    void shift_out(); // the staged IN bytes to out's start
    bool send_handles(); // GetObjectHandles' array, as the host takes it
    bool stream(); // GetObject / GetPartialObject reads
    bool send_object(); // SendObject (mtp_responder_send.ipp)
    bool delete_object(); // DeleteObject: a file, or a folder and everything inside it
    U32 prop_value(Byte* p, U32 handle, U32 prop); // one property's value at p: bytes (0: unknown)
    void rename_object(U32 handle, const char* name); // the table after a rename
    U32 error_code(int error) const;
};
}}
#endif
