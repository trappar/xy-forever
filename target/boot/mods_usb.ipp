// Part of mods_io.cpp: config.get and config.set (usb_menu_settings.cpp), the saved inputs over USB, included
// in place (in its anonymous namespace, after mods_save.ipp). Their mod selection, Mod memory and safe mode fields
// stay in the wire format: with no mods the device reports none and takes none (a set with a selection, Mod memory or safe
// mode is refused). config.set never converges.
char remote_reason[80] XYF_DATA = {};
uint32_t remote_set(uint32_t flags, const char* mods, const char*& reason) {
    reason = "";
    if (sv.stage != sv_idle || usb_menu::page_claim()) return xyf::usbp::s_busy;
    // saved later: A is asked only when nothing of ours is out on it (page_held: it serves, and would answer late)
    if (!usb_menu::page_held() && usb_menu::page_serving() != s_ok) return xyf::usbp::s_link;
    if (mods[0] || (flags & 3u)) {
        copy(remote_reason, "This XY Forever has no mods.", sizeof(remote_reason));
        reason = remote_reason;
        return xyf::usbp::s_refused;
    }
    return s_ok;
}
uint32_t packs_saving() {
    if (pack_gave_up()) return 2;
    if (ppick.stage == 1 || ppick.written != ppick.flips || usb_menu::mods_writing()) return 1;
    return ppick.mods_lost == ppick.flips + 1u ? 2u : 0u;
}
uint32_t remote_view(ConfigView& v) {
    auto& b = buffers();
    if (sv.stage != sv_idle || usb_menu::page_claim()) return xyf::usbp::s_busy;
    if (usb_menu::page_serving() != s_ok) return xyf::usbp::s_link;
    uint32_t bytes = 0;
    const uint32_t code = read_record(bytes);
    if (code != s_ok) return code;
    const char* base = config_startup();
    v.record = rec.state == xg::present ? 1u : 0u;
    v.count = v.flags = 0;
    v.saving = 0;
    v.base = base ? base : "";
    v.generation = "";
    v.mods = b.switches_view;
    v.mods_bytes = xyf_core::text::length(b.switches_view);
    v.packs_saving = packs_saving();
    return s_ok;
}
// config.get's pack lists: as the last read record has them, or a change not written yet.
uint32_t remote_packs(uint32_t from, char* out, uint32_t room, PacksView& v) {
    if (sv.stage != sv_idle) return xyf::usbp::s_busy;
    if (rec.state != xg::present && rec.state != xg::none) { // (not read since the last write)
        if (usb_menu::page_claim()) return xyf::usbp::s_busy;
        if (usb_menu::page_serving() != s_ok) return xyf::usbp::s_link;
        uint32_t bytes = 0;
        if (const uint32_t code = read_record(bytes)) return code;
    }
    v.total = xpk::inputs_text(buffers().choice, out, room, from);
    v.bytes = v.total > from ? v.total - from : 0u;
    if (v.bytes > room) v.bytes = room;
    v.edition = ppick.flips;
    v.saving = packs_saving();
    return s_ok;
}
// The pack inputs (text: inputs_ok), or the changes to them (signs), from a host: saved as the menu's own.
uint32_t remote_take(const char* text, uint32_t n, bool signs, const char*& reason) {
    const uint32_t stock = index_of(adopt_id);
    bool kept = false;
    if (stock != ~0u && base_kept(stock))
        xpk::each_input(text, n, signs, [&kept](uint32_t list, bool add, const char* name, uint32_t bytes) {
            kept = kept || (bytes && add && list == xpk::in_deleted && xyf_core::text::same(name, bytes, adopt_id));
            return true;
        });
    if (kept) {
        reason = base_kept(stock);
        return xyf::usbp::s_refused;
    }
    if (!xpk::take_inputs(buffers().choice, text, n, signs)) {
        reason = "The pack lists do not fit.";
        return xyf::usbp::s_refused;
    }
    pack_dirty = 1;
    pack_changed();
    usb_menu::content_stale(); // the host's own change: what is on the device read again (a .tfw it just put)
    return s_ok;
}
// config.set version 3: changes alone, so it needs no base and the lists may be longer than a request.
uint32_t remote_edit_packs(const char* edits, const char*& reason) {
    const uint32_t n = xyf_core::text::length(edits);
    if (!n || !xpk::inputs_ok(edits, n, true)) return xyf::usbp::s_bad_request;
    const uint32_t code = remote_set(0, "", reason);
    if (code != s_ok) return code;
    if (rec.state != xg::present && rec.state != xg::none) return xyf::usbp::s_busy; // (pump reads it)
    return remote_take(edits, n, true, reason);
}
// config.set version 2: the pack inputs (the selection must be empty, as version 1's).
uint32_t remote_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, const char*& reason) {
    const uint32_t n = xyf_core::text::length(packs);
    if (!xpk::inputs_ok(packs, n)) return xyf::usbp::s_bad_request;
    const uint32_t code = remote_set(flags, mods, reason);
    if (code != s_ok) return code;
    const char* saved = config_startup();
    if (!xg::same(base, saved ? saved : "")) {
        reason = "Another base is saved now: read the saved inputs again.";
        return xyf::usbp::s_refused;
    }
    if (xpk::inputs_text(buffers().choice, nullptr, 0) > view2_bytes) {
        reason = "Many sound packs: this needs a newer tool.";
        return xyf::usbp::s_refused;
    }
    return remote_take(packs, n, false, reason);
}
