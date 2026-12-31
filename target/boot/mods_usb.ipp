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
    v.packs = b.pack_view; // as read just now, or a change not written yet
    v.packs_saving = pack_gave_up() ? 2u : ppick.stage == 1 || ppick.written != ppick.flips ? 1u : 0u;
    return s_ok;
}
// config.set version 2: the pack inputs (the selection must be empty, as version 1's).
uint32_t remote_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, const char*& reason) {
    auto& pack_view = buffers().pack_view;
    const uint32_t n = xyf_core::text::length(packs);
    if (!xpk::inputs_ok(packs, n)) return xyf::usbp::s_bad_request;
    const uint32_t code = remote_set(flags, mods, reason);
    if (code != s_ok) return code;
    uint32_t marks = 0;
    const char* deleted = xg::value(packs, n, "deleted", marks);
    const uint32_t stock = index_of(adopt_id);
    if (deleted && xpk::listed(deleted, marks, adopt_id) && stock != ~0u && base_kept(stock)) {
        reason = base_kept(stock);
        return xyf::usbp::s_refused;
    }
    const char* saved = config_startup();
    if (!xg::same(base, saved ? saved : "")) {
        reason = "Another base is saved now: read the saved inputs again.";
        return xyf::usbp::s_refused;
    }
    if (n >= pack_view_bytes) {
        reason = "The pack lists do not fit.";
        return xyf::usbp::s_refused;
    }
    for (uint32_t i = 0; i <= n; ++i) pack_view[i] = packs[i];
    pack_dirty = 1;
    pack_changed();
    usb_menu::content_stale(); // the host's own change: what is on the device read again (a .tfw it just put)
    return s_ok;
}
