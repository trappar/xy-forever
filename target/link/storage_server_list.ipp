// Part of storage_server.cpp, included there at this point: not compiled alone.
// A page of a folder in one answer (file_engine::list_page): the names with their kind and size, where B used to
// send a readdir and a stat by path for each. /yaffs2: the session's own folder read (cold_storage direct_readdir:
// yaffs_readdir, which the stock readdir executor also ends in), so only while that session is ready (read-only; with
// the write window open B asks entry by entry). /fat32: our volume.
// The folder (1.2.1 listing): a yaffs_DIR keeps the object its next read returns at +0x214 (889fb544). That read
// loads the object's details, and a hardlink's file's (88a0142e -> 88a00f26), before it returns; a stat would find the
// same object. yaffs_obj: type +0x64 (1 file, 2 link, 3 folder, 4 hardlink), +0x68 a file's length (88a01c22, what
// stat reports) or a hardlink's file (88a0144a). No pointer is kept past the entry it was read for.
const U32 dir_next = 0x214, object_length = 0x68, object_file = 0x68, type_file = 1, type_hardlink = 4;
int next_yaffs(U32 dir, cold_storage::Stock121ReadOnlySession& storage, uint8_t* out, U32 room, U32& bytes) {
    U32 object = word(dir + dir_next);
    const services::Byte* entry = storage.direct_readdir(dir);
    if (!entry || !object) return 0;                                  // the end of the folder
    bytes = file_client::list_entry(entry, false, 0, out, room);
    if (!bytes) return 1;
    if (word(object + object_type) == type_hardlink) object = word(object + object_file);
    const U32 type = object ? word(object + object_type) : 0;
    out[0] = uint8_t(type == type_file ? 0 : type == type_folder ? 1 : type == type_link ? 2 : file_engine::list_ask);
    if (type == type_file) xyf::usbp::put32(out + 1, word(object + object_length));
    return 1;
}
int next_fat(int folder, uint8_t* out, U32 room, U32& bytes) {
    const int r = F::next(folder, fat_info);
    if (r <= 0) return r;
    uint8_t record[F::record_bytes];
    F::entry_record(fat_info, fat_entry);
    F::stat_record(fat_info, record);
    bytes = file_client::list_entry(fat_entry, true, record, out, room);
    return 1;
}
void serve_list(U32 request, U32 dir, U32 asked, cold_storage::Stock121ReadOnlySession& storage,
                Stock121PeerSession& session) {
    namespace fe = file_engine;
    const int fat = dir_slot(dir);
    const U32 room = asked >> fe::list_room_shift & 0x7ffu;
    if (room > fe::list_bytes || (fat < 0 && !storage.direct_ready()))
        return refuse_folder(request, session, room > fe::list_bytes ? error_access : fe::list_unserved);
    uint8_t* const out = XYF_PTR(uint8_t*, XYF_ADDR(U32, folder_body));
    U32 skip = asked & fe::list_skip_max, count = 0, bytes = 0, ended = 0;
    while (count != fe::list_count_max) {
        // The folder stays open: no entry is read unless any name fits.
        if (!skip && !(asked & fe::list_last) && room - bytes < 6 + file_client::max_name) break;
        U32 n = 0;
        const U32 left = skip ? fe::list_bytes - bytes : room - bytes;
        const int r = fat < 0 ? next_yaffs(dir, storage, out + bytes, left, n) : next_fat(fat, out + bytes, left, n);
        if (r < 0) return refuse_folder(request, session, 5);
        if (!r) {
            ended = fe::list_ended;
            break;
        }
        if (skip) {
            --skip;
            continue;
        }
        if (!n) break;
        bytes += n;
        ++count;
    }
    folder_reply(request, session, fe::list_page_ok | ended | count << fe::list_count_shift | bytes, 0);
}
