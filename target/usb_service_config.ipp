// Part of usb_service.cpp, included there at this point: not compiled alone.
// #26: the saved inputs over USB, the Mods page's own (xyf_mods_io config_view, config_set); a build without the page:
// unsupported. CONFIG_GET: u32 version. Reply: u32 status, version, record, count, flags, saving, base NUL,
// generation NUL, the mods= line. CONFIG_SET: u32 version, u32 flags, mods NUL, SHA-256 of every byte before it.
// Reply: u32 status, u32 version, the reason (refused). Version 2 (#290, protocol 1.36): CONFIG_GET's mods line ends
// in NUL and the pack inputs follow (the record's packs= and deleted= lines); CONFIG_SET has base NUL before
// mods and packs NUL after it (config_set_packs).
void config_get(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 version = length == 4 ? P::get32(payload) : 0;
    U32 code = length != 4 ? P::s_bad_request : version != 1 && version != 2 ? P::s_unsupported : P::s_ok;
#if defined(XYF_MODS_PAGE)
    xy_forever::mods_io::ConfigView v;
    if (code == P::s_ok) code = xy_forever::mods_io::config_view(v);
#else
    if (code == P::s_ok) code = P::s_unsupported;
#endif
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_config_get, seq, code);
        return;
    }
#if defined(XYF_MODS_PAGE)
    uint8_t* const p = files;
    const U32 saving = version == 2 && !v.saving ? v.packs_saving : v.saving; // 2: a pack change too
    const U32 words[6] = {code, version, v.record, v.count, v.flags, saving};
    for (U32 i = 0; i != 6; ++i) P::put32(p + 4 * i, words[i]);
    U32 at = 24;
    const char* const texts[2] = {v.base, v.generation};
    for (U32 k = 0; k != 2; ++k) {
        for (U32 i = 0; texts[k][i] && i != 31; ++i) p[at++] = uint8_t(texts[k][i]);
        p[at++] = 0;
    }
    const U32 mods_max = version == 2 ? 2047u : 2048u;
    for (U32 i = 0; i != v.mods_bytes && i != mods_max; ++i) p[at++] = uint8_t(v.mods[i]);
    if (version == 2) {
        p[at++] = 0;
        for (U32 i = 0; v.packs[i] && i != 1023; ++i) p[at++] = uint8_t(v.packs[i]);
    }
    send(P::t_config_get, seq, p, at);
#endif
}
// The end (its NUL) of the ASCII text at payload + at, at most max bytes and before the request's SHA-256; length when
// there is none.
U32 config_text_end(const uint8_t* payload, U32 at, U32 length, U32 max) {
    const U32 start = at;
    while (at + 32 < length && payload[at] && payload[at] < 0x80 && at - start < max) ++at;
    return at + 32 < length && !payload[at] ? at : length;
}
void config_set(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 version = length >= 4 ? P::get32(payload) : 0;
    U32 code = length < 41 || length > 3144                                     ? P::s_bad_request :
               version != 1 && version != 2                                     ? P::s_unsupported :
               (version == 1 && length > 2088) || (version == 2 && length < 43) ? P::s_bad_request :
               P::get32(payload + 4) > 7                                        ? P::s_bad_request :
                                                                                  P::s_ok;
    // version 1: mods NUL; version 2: base NUL, mods NUL, packs NUL; then the SHA-256 of every byte before it
    U32 base = 8, mods = 8, packs = 8, end = length;
    if (code == P::s_ok && version == 1) end = config_text_end(payload, mods, length, 2047);
    if (code == P::s_ok && version == 2) {
        const U32 b = config_text_end(payload, base, length, 31);
        mods = b + 1;
        const U32 m = b < length ? config_text_end(payload, mods, length, 2047) : length;
        packs = m + 1;
        end = m < length ? config_text_end(payload, packs, length, 1023) : length;
    }
    if (code == P::s_ok && end + 1 + 32 != length) code = P::s_bad_request;
    if (code == P::s_ok) {
        xyf_core::hash::Sha256 h;
        xyf_core::hash::Digest d;
        if (!h.update(payload, end + 1) || !h.finish(d) || !sha_equal(d.bytes, payload + end + 1)) code = P::s_sha;
    }
    const char* reason = "";
#if defined(XYF_MODS_PAGE)
    const char* const text = reinterpret_cast<const char*>(payload);
    const U32 crc = code == P::s_ok ? xyf::crc::update(0, payload, length) : 0u;
    if (code == P::s_ok && version == 1)
        code = xy_forever::mods_io::config_set(P::get32(payload + 4), text + mods, crc, reason);
    else if (code == P::s_ok)
        code = xy_forever::mods_io::config_set_packs(P::get32(payload + 4), text + base, text + mods, text + packs, crc,
                                                     reason);
#else
    if (code == P::s_ok) code = P::s_unsupported;
#endif
    result.last_status = code;
    if (code == P::s_busy) {
        status_only(P::t_config_set, seq, code);
        return;
    }   // as any command's busy
    uint8_t* const p = files;
    P::put32(p, code);
    P::put32(p + 4, version == 2 ? 2u : 1u);
    U32 at = 8;
    for (U32 i = 0; reason[i] && i != 80; ++i) p[at++] = uint8_t(reason[i]);
    send(P::t_config_set, seq, p, at);
}
// CONFIG_BOOTS_NEXT (#457): version, prepare, library entry id NUL. The Firmware page's knob 2 over USB
// (mods_io::boots_next): what boots next, saved at a quiet moment; the next boot does the rest. With prepare, that
// rest now, still at the menu (prepare_now: its content, then the default). Reply: u32 status, version (ok only).
#if defined(XYF_USB_SET_DEFAULT)
U32 prepare_now(const char* request_id, U32 n);
#endif
void boots_next(uint8_t seq, const uint8_t* payload, U32 length) {
    const char* frame = reinterpret_cast<const char*>(payload + 8);
    const U32 prepare = length >= 8 ? P::get32(payload + 4) : 0;
    U32 code = length < 10 || length > 40 || payload[length - 1] ? P::s_bad_request :
               P::get32(payload) != 1                            ? P::s_unsupported :
               prepare > 1 || !xyf::store::valid_id(frame)       ? P::s_bad_request :
                                                                   P::s_ok;
    char id[xyf::store::max_id + 1] = {};
    if (code == P::s_ok) frame_id(id, frame, length - 9); // the frame's bytes are gone after a fetch (frame_id)
#if defined(XYF_MODS_PAGE)
#if defined(XYF_USB_SET_DEFAULT)
    if (code == P::s_ok && prepare) code = prepare_now(id, length - 9);
#else
    if (code == P::s_ok && prepare) code = P::s_unsupported;
#endif
    else if (code == P::s_ok) code = xy_forever::mods_io::boots_next(id);
#if defined(XYF_MENU_LOG)
    if (code == P::s_ok || code == P::s_started)
        menu_log_event(prepare ? "usb: boots next, prepared:" : "usb: boots next:", id);
#endif
#else
    if (code == P::s_ok) code = P::s_unsupported;
#endif
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_boots_next, seq, code);
        return;
    }
    uint8_t* const p = files;
    P::put32(p, code);
    P::put32(p + 4, 1);
    send(P::t_boots_next, seq, p, 8);
}
// MENU_CONVERGE: version, mode (0 report, 1 boot saved, 2 try once, 3 save base and stay), id NUL
// (modes 2 and 3), SHA-256 confirmation. Mode 3 keeps USB available for readback before menu.continue.
void menu_converge(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length < 41 || length > 72 ? P::s_bad_request :
               P::get32(payload) != 1     ? P::s_unsupported :
               P::get32(payload + 4) > 3  ? P::s_bad_request :
                                            P::s_ok;
    U32 end = 8;
    const char* id = reinterpret_cast<const char*>(payload + 8);
    if (code == P::s_ok) {
        while (end < length && payload[end]) ++end;
        const bool named = end != 8;
        if (end + 1 + 32 != length || named != (P::get32(payload + 4) >= 2) ||
            (named && (end - 8 > xyf::store::max_id || !xyf::store::valid_id(id))))
            code = P::s_bad_request;
    }
    if (code == P::s_ok) {
        xyf_core::hash::Sha256 h;
        xyf_core::hash::Digest d;
        // The commit binds the name to the last closed session. An intervening transaction,
        // an expired session or a repeated request cannot select a stale upload.
        const bool save = P::get32(payload + 4) == 3;
        if (save && !package_closed) code = P::s_state;
        else if (!h.update(payload, end + 1) || (save && !h.update(package_token, sizeof(package_token))) ||
                 !h.finish(d) || !sha_equal(d.bytes, payload + end + 1))
            code = P::s_sha;
    }
#if defined(XYF_MODS_PAGE)
    if (code == P::s_ok && P::get32(payload + 4)) {
        if (!menu_link::usb_link_up()) code = P::s_link;
        else if (page_busy()) code = P::s_busy;
        else {
            char named[xyf::store::max_id + 1] = {};
            frame_id(named, id, end - 8); // #455: before the settle (usb_service_files.ipp frame_id)
            if (P::get32(payload + 4) >= 2) settle_writes(); // A's window closed, the catalog fetched again
            code = xy_forever::mods_io::converge_request(P::get32(payload + 4), named, true);
            if (code == P::s_ok && P::get32(payload + 4) == 3) package_closed = 0;
        }
    }
#else
    if (code == P::s_ok) code = P::s_unsupported;
#endif
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_menu_converge, seq, code);
        return;
    }
#if defined(XYF_MODS_PAGE)
    xy_forever::mods_io::ConvergeView v;
    xy_forever::mods_io::converge_report(v);
    uint8_t* const p = files;
    const U32 words[4] = {code, 1, v.state, v.job};
    for (U32 i = 0; i != 4; ++i) P::put32(p + 4 * i, words[i]);
    U32 at = 16;
    for (U32 i = 0; v.reason[i] && i != 80; ++i) p[at++] = uint8_t(v.reason[i]);
    send(P::t_menu_converge, seq, p, at);
#endif
}
