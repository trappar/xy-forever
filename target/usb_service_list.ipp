// Part of usb_service.cpp, included there at this point: not compiled alone.
// FILE_LIST: path NUL + u32 skip. Reply: u32 status, u32 count, u32 more, entries (file_client::list_entry), at most
// read_range_max reply bytes after the status. The folder stays open on A after a page that did not end it: the next
// request for the same path at the skip where that page ended reads on (file_client::list_more), so a listing reads
// each entry once. Opened again for every page, its earlier entries were read past each time: 1,759 files took 52 s.
// The folder is closed as a read stream's file is (usb_service_read_stream.ipp): after the page that ends it, on any
// other request (home_receive, before it runs), after read_stream_idle_ms without one, or on a page that does not
// continue it; its handle is used only while no op 8 or op 9 went out since the open, and the menu loop's own file work
// waits while it is open (XYF_OR_MTP_BUSY).
U32 ls_dir __attribute__((section(".data"))) = 0; // A's folder handle (0: none open)
U32 ls_next __attribute__((section(".data"))) = 0; // the skip the next page starts at
U32 ls_epoch __attribute__((section(".data"))) = 0; // file_client::mount_epoch() at the open
U32 ls_ms __attribute__((section(".data"))) = 0; // the last page
char ls_path[file_engine::max_path] __attribute__((section(".data"))) = {0};

bool same_text(const char* a, const char* b); // usb_service_job_slot.ipp
bool transfer_held() { return read_stream_held() || ls_dir != 0 || hash_active; } // (#327: file.hash's job)
bool list_valid() { return mounted == 1 && file_client::mount_epoch() == ls_epoch; }
void list_end() {
    const U32 dir = ls_dir;
    ls_dir = 0;
    if (dir && list_valid() && file_client::closedir(dir).outcome == file_client::link)
        mounted = file_client::mounted_stale;
}
void list_turn() {
    if (ls_dir && now() - ls_ms > read_stream_idle_ms) list_end();
}
// Opens path and reads past its first skip entries (s_ok; ended: the folder has no more), else the status.
U32 list_open(const char* path, U32 skip, bool& ended) {
    namespace fc = file_client;
    const U32 ready = fc::mount_ready(mounted);
    if (ready != P::s_ok) return ready;
    const fc::Reply d = fc::opendir(path); // op 0x2e
    if (d.outcome == fc::link) mounted = fc::mounted_stale;
    if (d.outcome) return fc::status(d.outcome);
    if (!d.value || d.value == -1) return d.error == fc::emfile ? P::s_storage : P::s_not_found;
    ls_dir = U32(d.value);
    ls_epoch = fc::mount_epoch();
    U32 i = 0;
    for (; path[i]; ++i) ls_path[i] = path[i];
    ls_path[i] = 0;
    uint8_t entry[fc::entry_bytes + 4];
    for (U32 seen = 0; seen != skip && !ended; ++seen) {
        const fc::Reply r = fc::readdir(ls_dir, entry); // op 0x2f
        if (r.outcome == fc::link) mounted = fc::mounted_stale;
        if (r.outcome) return fc::status(r.outcome);
        const U32 got = fc::readdir_result(r.value);
        if (got == fc::folder_error) return P::s_storage;
        ended = got == fc::folder_end;
    }
    ls_next = skip;
    return P::s_ok;
}
void list_dir(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 n = 0;
    while (n != length && payload[n]) ++n;
    const char* path = reinterpret_cast<const char*>(payload);
    const U32 skip = n + 5 == length ? P::get32(payload + n + 1) : 0;
    uint32_t count = 0, more = 0, bytes = 0;
    bool ended = false;
    U32 code = P::s_ok;
    if (n + 5 != length || n + 1 > storage_server::max_path) code = P::s_bad_request;
    else if (file_engine::decide_engine(file_engine::op_list, path) != file_engine::allow) code = P::s_refused;
    else if (!a_serving()) {
        ls_dir = 0; // A is not ours: nothing sent to it
        code = P::s_link;
    } else if (!ls_dir || skip != ls_next || !list_valid() || !same_text(path, ls_path)) {
        list_end();
        code = list_open(path, skip, ended);
    }
    if (code == P::s_ok && !ended)
        code = file_client::list_more(ls_dir, path, files + 12, read_range_max - 8, count, more, bytes, mounted);
    P::put32(files, code);
    P::put32(files + 4, count);
    P::put32(files + 8, more);
    result.last_status = code;
    ls_next += count;
    ls_ms = now();
    send(P::t_list_dir, seq, files, code == P::s_ok ? 12 + bytes : 4);
    if (code != P::s_ok || !more) list_end(); // the close while the host takes the reply
}
