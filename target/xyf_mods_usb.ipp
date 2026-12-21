// Part of xyf_mods_io.cpp: config.get and config.set (#26, usb_service_config.ipp), the saved inputs over USB, included
// in place (in its anonymous namespace, after xyf_mods_save.ipp). Their mod selection, Mod memory and safe mode fields
// stay in the wire format: since #402 the device reports none and takes none (a set with a selection, Mod memory or safe
// mode is refused). config.set never converges.
char remote_reason[80] XYF_DATA = {};
uint32_t remote_set(uint32_t flags, const char* mods, const char*& reason) {
    reason = "";
    if (sv.stage != sv_idle || usb_service::page_claim()) return xyf::usbp::s_busy;
    if (usb_service::page_serving() != s_ok) return xyf::usbp::s_link;
    if (mods[0] || (flags & 3u)) {
        copy(remote_reason, "This XY Forever has no mods.", sizeof(remote_reason));
        reason = remote_reason;
        return xyf::usbp::s_refused;
    }
    return s_ok;
}
uint32_t remote_view(ConfigView& v) {
    if (sv.stage != sv_idle || usb_service::page_claim()) return xyf::usbp::s_busy;
    if (usb_service::page_serving() != s_ok) return xyf::usbp::s_link;
    uint32_t bytes = 0;
    const uint32_t code = read_record(bytes);
    if (code != s_ok) return code;
    const char* base = config_base();
    v.record = rec.state == xg::present ? 1u : 0u;
    v.count = v.flags = v.mods_bytes = 0;
    v.saving = 0;
    v.base = base ? base : "";
    v.generation = "";
    v.mods = 0;
    v.packs = pack_view; // #290: as read just now, or a change not written yet
    v.packs_saving = ppick.stage == 1 || ppick.written != ppick.flips ? 1u : 0u;
    return s_ok;
}
// #290: config.set version 2: the pack inputs (the selection must be empty, as version 1's).
uint32_t remote_set_packs(uint32_t flags, const char* base, const char* mods, const char* packs, const char*& reason) {
    const uint32_t n = text_length(packs);
    if (!xpk::inputs_ok(packs, n)) return xyf::usbp::s_bad_request;
    const uint32_t code = remote_set(flags, mods, reason);
    if (code != s_ok) return code;
    const char* saved = config_base();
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
    ++ppick.flips;
    ppick.since = units();
    ch_due = 1; // #470: home's changes (and pending) as of now
#if defined(XYF_TFW_CHECK)
    usb_service::content_stale(); // the host's own change: what is on the device read again (a .tfw it just put)
#endif
    return s_ok;
}
