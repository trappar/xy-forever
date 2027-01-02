// Part of storage_server.cpp, included there at this point: not compiled alone.
// A's file engine: every request B sends in an engine entry, decided and run (serve_engine).
// Every request in the engine: file_engine::decide_request (with the path policy) first, then
// the class's stock executor, which must be the CRC-checked one (vtable +0x14).
void serve_engine(U32 request, U32 vtable, U32 op, cold_storage::Stock121ReadOnlySession& storage,
                  Stock121PeerSession& session) {
    Result& r = result;
    const bool writable = engine == entry_write;
    const bool window = writable && mounted && window_open && window_result == U32(cold_storage::Result::ok);
    protect_reset();                                                  // the marker and the inbox: asked anew
    const U32 path_pointer = vtable == path_class || vtable == file_engine::query_class ? word(request + 0x18) : 0;
    if (path_pointer == path_buffer) {
        for (U32 i = 0; i != max_path; ++i)
            if (!(path_copy[i] = char(byte(path_buffer + i)))) break;
        word(request + 0x18) = XYF_ADDR(U32, path_copy);
    }
    const U32 handle = word(request + 8);
    const char* source = rename_armed ? rename_source : 0;           // the request just before only
    rename_armed = 0;
    // rename_upload carries its source in its path (file_engine::split_upload: path_copy keeps the target).
    if (vtable == path_class && op == 0x21u && handle == file_engine::rename_upload)
        source = word(request + 0x18) == XYF_ADDR(U32, path_copy) && // A's copy of the stock buffer's path
                         file_engine::split_upload(path_copy, rename_source) ?
                     rename_source :
                     0;
    file_engine::State state;
    state.on = engine != entry_none && !engine_refused;
    state.session = mounted != 0; // the write entry opens it lazily
    state.window = window;
    state.fd_known = known(int(handle));
    state.fd_space = space();
    state.dir_known = dir_known(handle);
    state.dir_space = dir_space();
    state.partition = boot_selected();
    file_engine::Action action;
    for (;;) {
        action = file_engine::decide_request(vtable, op, handle, path_pointer,
                                             path_pointer == path_buffer ? path_copy : 0, state, source);
        // The write entry's first change opens the window (the policy has passed:
        // refuse_read_only comes after it); the request is then decided again with the window open.
        if (action == file_engine::refuse_read_only && engine == entry_write && !state.window && open_window(storage)) {
            state.window = true;
            continue;
        }
        break;
    }
    if (window_open) window_touched = 1;
    // B's write area on A too (MTP and the serial file commands): open for
    // writing, unlink, mkdir and rmdir only where write_root passes and no link reaches the marker or the inbox
    // (reaches_protected; rename: rename_now), whatever B checked. A writable open also follows a final link
    // (final_link_reaches_inbox); unlink, mkdir and rmdir act on the name itself.
    const bool writing = action == file_engine::run_open && handle;
    const bool change = writing || (action == file_engine::run_path && (op == 0x25u || op == 0x26u || op == 0x27u));
    // Object protection too: a lexical area can contain directory aliases.
    if (change && (!write_root(path_copy) || reaches_protected(path_copy) ||
                   (writing && inbox_exists() && final_link_reaches_inbox(path_copy)))) {
        session.reply(request, 0xffffffffu, error_access);
        ++r.refused;
        note(op, file_engine::refuse_outside_path, 0xfff6u);
        return;
    }
    const U32 executor = action == file_engine::run_file || action == file_engine::run_closedir ? 0x889f76cau :
                         action == file_engine::run_open || action == file_engine::run_opendir ||
                                 action == file_engine::run_path || action == file_engine::run_remove_marker ?
                                                                                                  0x889f6feau :
                         action == file_engine::run_query   ? 0x889f72e4u :
                         action == file_engine::run_read    ? 0x889f6cd6u :
                         action == file_engine::run_readdir ? 0x889f6b7cu :
                         action == file_engine::run_write   ? 0x889f6dcau :
                                                              0;
    if (executor && word(vtable + 0x14) != executor) {
        session.reply(request, 0xffffffffu, error_access);
        ++r.refused;
        note(op, file_engine::refuse_class, 0xffffu);
        return;
    }
    // Only these leave every name as it is; before anything else the table of blobs goes.
    if (writing ||
        (action != file_engine::run_open && action != file_engine::run_query && action != file_engine::run_read &&
         action != file_engine::run_file && action != file_engine::run_opendir && action != file_engine::run_readdir &&
         action != file_engine::run_closedir && action != file_engine::run_load_blobs &&
         !(action == file_engine::run_path && op == 0x21u)))
        drop_blobs();
    switch (action) {
    case file_engine::run_mount: {
        const bool ok = mount(storage);
        session.reply(request, ok ? 0 : 0xffffffffu, ok ? 0 : held_files() ? error_busy : error_access); // 0 = mounted
        ++r.executed;
        note(op, action, ok ? 0 : 0xffffu);
        return;
    }
    case file_engine::run_unmount: {
        const bool had = window_open != 0;
        close_engine(storage);
        // Failure while the window is still open, and when this close's
        // read-only reopen failed (a's storage is then unmounted).
        const bool ok = !window_open && (!had || window_result == U32(cold_storage::Result::ok));
        if (!window_open && engine == entry_write) engine = entry_read; // one write per item
#if defined(XYF_SIM)
        // The simulated adapter asks for an additional eMMC barrier after the YAFFS checkpoint.
        // Never forward a raw partition operation. An ordinary op 9 has no such acknowledgement.
        if (handle == xy_forever::ble_journal::flush_request) {
            const bool flushed = ok && had && writable && !boot_selected() && xyf_sim::ble_flush();
            session.reply(request, flushed ? xy_forever::ble_journal::flushed : 0, flushed ? 0 : error_access);
            return;
        }
#endif
        // Stock success is 1 (889f7710); 3 when this op 9 closed a window.
        session.reply(request, ok ? (had ? 3 : 1) : 0, ok ? 0 : error_access);
        ++r.executed;
        note(op, action, mounted ? 0xfffeu : 1);
        return;
    }
    case file_engine::run_file:
        if (op == 0x2d) untrack(int(handle));
        stock<0x889f76cau, void>(request); // queues its own reply
        break;
    case file_engine::run_open: {
        stock<0x889f6feau, void>(request);
        const int opened = int(word(request + 0x10)); // fd (stock reply value)
        if (opened >= 0) track(opened);
        break;
    }
    case file_engine::run_path: { // access, unlink, mkdir, rmdir
        const bool marker = (op == 0x25u || op == 0x27u) && marker_exists();
        if (marker && stat_into(path_copy, marker_record[1]) && same_object()) {
            session.reply(request, 0xffffffffu, error_access);
            ++r.refused;
            note(op, file_engine::refuse_protected_path, 0xfffau); // the marker by another name
            return;
        }
        stock<0x889f6feau, void>(request);
        if (marker && !stat_into(marker_path, marker_record[1])) restore_marker(op);
        break;
    }
    case file_engine::run_load_blobs:
        session.reply(request, load_blobs() ? 1 : 0, 0);
        ++r.executed;
        note(op, action, 0);
        return;
    case file_engine::run_remove_marker: stock<0x889f6feau, void>(request); break; // (never put back)
    case file_engine::run_rename_from: { // keep the source
        const bool ok = writable && write_root(path_copy);
        if (ok) {
            for (U32 i = 0; i != max_path; ++i)
                if (!(rename_source[i] = path_copy[i])) break;
            rename_armed = 1;
        }
        session.reply(request, ok ? 0 : 0xffffffffu, ok ? 0 : error_access);
        ++(ok ? r.executed : r.refused);
        note(op, action, ok ? 0 : 0xffffu);
        return;
    }
    case file_engine::run_rename_to:
    case file_engine::run_rename_over: { // rename it
        const U32 error = rename_now(path_copy, action == file_engine::run_rename_over);
        session.reply(request, error ? 0xffffffffu : 0, error);
        ++r.executed;
        note(op, action, error ? 0xff00u | error : 0);
        return;
    }
    case file_engine::run_read: stock<0x889f6cd6u, void>(request); break; // may re-post itself (889f66fc)
    case file_engine::run_write: stock<0x889f6dcau, void>(request); break;
    case file_engine::run_closedir:
        stock<0x889f76cau, void>(request);
        untrack_dir(handle);
        break;
    case file_engine::run_opendir: {
        stock<0x889f6feau, void>(request);
        const U32 dir = word(request + 0x10); // stock DIR pointer, 0 = failed
        if (dir) track_dir(dir);
        break;
    }
    case file_engine::run_readdir:
        if (word(request + 0x18) & file_engine::list_page)
            serve_list(request, handle, word(request + 0x18), storage, session);
        else stock<0x889f6b7cu, void>(request);
        break;
    case file_engine::run_query:
        if (op != 0x22u || !serve_blob_stat(request, session)) stock<0x889f72e4u, void>(request);
        break;
    default: {
        const U32 error = action == file_engine::refuse_handle || action == file_engine::refuse_mount ? error_badf :
                          action == file_engine::refuse_full                                          ? error_mfile :
                          action == file_engine::refuse_read_only                                     ? error_rofs :
                                                                                                        error_access;
        // 0x31 has no error in its value: 0. A readdir's -1 is not the stock end of folder (0), so B's file.list reports it.
        const bool query = vtable == file_engine::query_class;
        refuse(request, session, error, query && op == 0x31u ? 0u : 0xffffffffu);
        ++r.refused;
        note(op, action, query ? 0xfffcu : vtable == sector_class && op == 0x2fu ? 0xfffdu : 0xffffu);
        return;
    }
    }
    ++r.executed;
    note(op, action, word(request + 0x10));
}
