// The sender's page work (ui/ble_sender.hpp): the pinned file read again each time, then a look at the chip or, after a
// finished hold, one attempt.
namespace {
// ---- the file from the stock updater's folder ----
// /yaffs2/upgrade/ is only read. Its ble.bin is taken when it is a pinned file whose own copy is missing. Read a piece a
// pass while the menu sits idle, or at once for the question; written once, in one go.
const char stock_image[] = "/yaffs2/upgrade/firmware/ble/bin/ble.bin";
const U32 take_piece = 0x8000u, take_after_ms = 3000;
enum Take : uint8_t { take_look, take_read, take_done };
uint8_t take XYF_DATA = take_look;
U32 take_at XYF_DATA = 0;
xyf_core::ble::App take_app XYF_DATA = xyf_core::ble::App::none;
void take_step() {
    namespace bt = xyf_core::ble;
    namespace files = xy_forever::ble_journal;
    uint8_t* const work = firmware_buffer();
    if (take == take_look) {
        bool have[3];
        if (mounted && !bluetooth_close_window(false)) return; // staged() opens and closes its own
        take_at = 0;
        take_app = files::staged(have, stock_image);
        take = take_app == bt::App::none || have[U32(take_app)] ? take_done : take_read;
        return;
    }
    const bt::Release& want = bt::release(take_app);
    uint32_t got = 0;
    const U32 left = want.bytes - take_at, most = left < take_piece ? left : take_piece;
    const U32 code = file_client::read_file(stock_image, take_at, true, work + take_at, most, got, mounted);
    take_at += got;
    if (!code && got == most && take_at != want.bytes) return;
    take = take_done;
    if (code || take_at != want.bytes || !bt::approved(work, want))
        return; // another file, or something used the buffer
    U32 kib, room;
    const bool full = system_free(kib, &room) || room < want.bytes + (128u << 10);
    if (mounted && !bluetooth_close_window(false)) return;
    const bool kept = !full && files::keep_image(want.file, work, want.bytes);
    if (kept) xyf::ble_sender::staged(take_app);
    menu_log_event(kept ? "Bluetooth file copied:" : "Bluetooth file not copied:", want.name,
                   full ? "storage is full" : "");
}
}
void bluetooth_turn() {
    if (take == take_done) return;
#if defined(XYF_SIM)
    if (!xyf_sim::ble_sender()) return;
#endif
    if (now() - start_ms < take_after_ms || !usb_quiet() || menu_log_saving() || xy_forever::mods_io::setup_or_plan() ||
        xyf_boot::storage_view() != xyf::menu::storage_ready || bluetooth_busy()) {
        take = take_look; // what was read may be gone
        return;
    }
    take_step();
}
// The question, as soon as nothing else works. always: also with nothing to install.
static bool bluetooth_question(bool always) {
    if (bluetooth_busy()) return false;
    if (mounted && !bluetooth_close_window(false)) return false; // (before take_step: it would wait for that here)
    while (take != take_done) take_step();
    if (mounted && !bluetooth_close_window(false)) return false;
    xyf::ble_sender::ask(firmware_buffer(), always);
    bluetooth_ran();
    return true;
}
bool bluetooth_ask() {
#if defined(XYF_SIM)
    if (!xyf_sim::ble_sender()) return true;
#endif
    static bool done XYF_DATA = false;
    if (!done) done = xyf::ble_sender::chip().asked || bluetooth_question(false);
    return done;
}
// Before an uninstall changes anything: the stock OP-XY has 1.0.1. A chip that doesn't answer holds nothing up,
// unless a saved answer says that an install was open: the uninstall would remove what its repair needs.
uint32_t bluetooth_uninstall(bool running) {
#if defined(XYF_SIM)
    if (!xyf_sim::ble_sender()) return xyf::ble_sender::no_start() ? P::s_refused : P::s_ok;
#endif
    const xyf::ble_sender::Chip& c = xyf::ble_sender::chip();
    if (!c.asked && (running || !bluetooth_question(true))) return P::s_busy;
    if (!c.answered) menu_log_event("Bluetooth does not answer");
    if (!xyf::ble_sender::no_start() && (c.answered ? c.now == xyf_core::ble::App::v101 : !c.saved)) return P::s_ok;
    menu_log_event("uninstall refused: Bluetooth is not 1.0.1");
    return P::s_refused;
}
xyf::ble_sender::Said bluetooth_sender(xyf_core::ble::App target, bool confirm, bool& verify) {
    namespace S = xyf::ble_sender;
    namespace bt = xyf_core::ble;
    if (const char* busy = bluetooth_busy()) return {busy, nullptr};
    static_assert(firmware_buffer_bytes >= S::work_bytes, "room for the file and the gate's copy");
    uint8_t* const work = firmware_buffer();
    uint8_t* const data = work + bt::owner::header_bytes;
    uint32_t bytes = 0;
    const bt::Release& want = bt::release(target);
    if (!want.bytes) return {"Open this page again.", nullptr};
    const bool first = target == bt::App::v101;
    const U32 code = file_client::read_file(want.file, 0, false, data, want.bytes, bytes, mounted);
    const bool verified = !code && bytes == want.bytes && bt::approved(data, want);
    if (mounted && !bluetooth_close_window(false)) return {"Storage did not close", nullptr};
    if (code == P::s_not_found) {
        if (!S::saved_image(data, target))
            return {first ? "The file for Bluetooth 1.0.1 is missing" : "The file for Bluetooth 1.0.2 is missing",
                    first ? "Add OP-XY 1.2.1 on the website." : "Add OP-XY 1.2.6 on the website."};
    } else if (!verified) return S::damaged_file(target);
    if (!confirm) return S::look(work, target, verify);
    bt::owner::OneAttempt hold(true); // this finished hold alone, never saved
    if (!xyf::battery::update_power(xyf::battery::state, xyf::clock::ms(), usb_resets())) return S::power_changed();
    return S::install(work, target, hold);
}
