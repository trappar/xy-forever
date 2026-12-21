// Part of usb_service.cpp, included there at this point: not compiled alone.
// #516: the device settings over USB, the Settings pages' own (usb_service_settings.ipp settings, settings_set): a
// change takes the path a value's knob takes, applied at once and saved quiet_ms after the last change; the pages
// show it on their next pass (settings_view). A build without them: unsupported.
// SETTINGS_GET: u32 version. Reply: u32 status, version, power_on, usb, confirm, saver, workspaces, newer, saving.
// SETTINGS_SET: u32 version, setting (xyf_settings.hpp usb_row), value. Reply: u32 status, version, the reason
// (refused: the line the pages would show). busy until settings.json is read.
void settings_get(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length != 4 ? P::s_bad_request : P::get32(payload) != 1 ? P::s_unsupported : P::s_ok;
#if defined(XYF_SETTINGS)
    namespace us = xy_forever::usb_service;
    if (code == P::s_ok && !us::settings_load()) code = P::s_busy; // A's first read still to come
#else
    if (code == P::s_ok) code = P::s_unsupported;
#endif
    result.last_status = code;
    if (code != P::s_ok) {
        status_only(P::t_settings_get, seq, code);
        return;
    }
#if defined(XYF_SETTINGS)
    const xyf::settings::Record& r = us::settings();
    const U32 words[] = {code, 1, r.power_on, r.usb, r.confirm, r.saver, r.workspaces, r.newer, us::settings_saving()};
    uint8_t* const p = files;
    for (U32 i = 0; i != sizeof(words) / sizeof(words[0]); ++i) P::put32(p + 4 * i, words[i]);
    send(P::t_settings_get, seq, p, sizeof(words));
#endif
}
void settings_put(uint8_t seq, const uint8_t* payload, U32 length) {
    U32 code = length != 12 ? P::s_bad_request : P::get32(payload) != 1 ? P::s_unsupported : P::s_ok;
    const char* reason = "";
#if defined(XYF_SETTINGS)
    namespace xs = xyf::settings;
    namespace us = xy_forever::usb_service;
    const U32 row = code == P::s_ok ? xs::usb_row(P::get32(payload + 4), P::get32(payload + 8)) : U32(xs::rows);
    if (code == P::s_ok && row == xs::rows) code = P::s_bad_request;
    if (code == P::s_ok && !us::settings_load()) code = P::s_busy;
    if (code == P::s_ok) {
        const char* note = us::settings_set(row, P::get32(payload + 8));
        if (note == xs::note_loading) code = P::s_busy;
        else if (note) {
            code = P::s_refused; // a newer record: kept unchanged
            reason = note;
        }
    }
#if defined(XYF_SIM)
    if (code == P::s_ok)
        ::xyf_sim::log("settings: usb set row %u to %u", unsigned(row), unsigned(P::get32(payload + 8)));
#endif
#else
    if (code == P::s_ok) code = P::s_unsupported;
#endif
    result.last_status = code;
    uint8_t* const p = files;
    P::put32(p, code);
    P::put32(p + 4, 1);
    U32 at = 8;
    for (U32 i = 0; reason[i] && i != 80; ++i) p[at++] = uint8_t(reason[i]);
    send(P::t_settings_set, seq, p, at);
}
