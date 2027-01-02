// Dedicated observation, never a menu action. B asks before home_start. A answers only the first
// command of a fresh held session and both take cold.cpp's no-image stop, even on a bad reply.
#if defined(XYF_EMMC_PROBE) || defined(XYF_SIM)
namespace emmc = xyf::emmc_probe;
constexpr U32 emmc_item = 0x16, emmc_magic = 0x314d4d45; // EMM1
struct Observation {
    U32 magic;
    emmc::Report report;
};
static_assert(sizeof(Observation) == 32, "eMMC response");
U32 emmc_screen XYF_DATA = 0; // B only: 1 requested, 2 received

#endif
bool emmc_mode() {
#if defined(XYF_SIM)
    return xyf_sim::emmc_mode();
#else
    return true;
#endif
}
bool emmc_chord(U32 frame) {
    if (!emmc_mode() || ho::arrived() || usb_menu::menu_requested() || byte(frame + 2) != 0x42 || byte(frame + 3) != 10)
        return false;
    // Check both halves before home_begin clears them, even when stock USB masks presence().
    const auto* marker = XYF_PTR(const volatile U32*, usb_menu::reboot_marker);
    if (marker[0] == usb_menu::reboot_magic || marker[1] == ~usb_menu::reboot_magic) return false;
    // Stock 1.2.1 refreshes this bitmap before a normal boot. Accept exactly PLAY and STOP, no COM or SHIFT.
    for (U32 i = 0; i != 10; ++i)
        if (byte(frame + 4 + i) != (i == 6 ? 0x18u : 0u)) return false;
    return true;
}
#if defined(XYF_EMMC_PROBE) || defined(XYF_SIM)
void a_emmc(Stock121PeerSession& session, cold_storage::Stock121ReadOnlySession& storage, bool mounted) {
    const bool safe = mounted && storage.direct_ready() && a_attempts == 1 && !a_repair &&
                      result.menu.scan_error == 0 && !result.storage.handles && !result.storage.denied_writes &&
                      !ho::arrived() && !session.blob_pending() && storage_server::emmc_idle();
    auto& out = *XYF_PTR(Observation*, xyf_boot::status_buffer);
    out.magic = emmc_magic;
    out.report = emmc::observe(safe);
    XYF_SIM_LOG("eMMC: A sampled flags %08x", out.report.flags);
    session.touch(now());
    // The link blob carries its own CRC. A only polls the peer transport from here. Even if
    // the result looks normal, never unmount, scan again, serve a file, reset, or boot an image.
    if (session.freeze_blob(XYF_PTR(const Byte*, xyf_boot::status_buffer), sizeof(out)) == SessionResult::ok) {
        const U32 start = now();
        while (session.blob_pending() && now() - start < xyf_boot::blob_ms && running(session.poll(now()))) {}
        a_answer_out(session);
    }
    session.end();
}
void b_emmc(Stock121PeerSession& session) {
    emmc_screen = 1;
    auto* const data = XYF_PTR(Byte*, xyf_boot::b_status_buffer);
    *XYF_PTR(volatile U32*, xyf_boot::b_status_buffer) = 0;
    if (!b_lost && b_send(session, emmc_item, xyf_boot::start_ms) &&
        session.transfer(data, xyf_boot::b_status_capacity, true) == SessionResult::waiting) {
        const U32 start = now();
        while (!session.blob_done() && now() - start < xyf_boot::blob_ms && b_step(session)) {}
        if (!b_lost && session.blob_done() && session.image_size() == sizeof(Observation) &&
            XYF_PTR(const Observation*, xyf_boot::b_status_buffer)->magic == emmc_magic)
            emmc_screen = 2;
    }
    session.end();
}
#endif
