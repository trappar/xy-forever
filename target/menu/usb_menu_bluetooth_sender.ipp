// The sender's page work (ui/ble_sender.hpp): the pinned file read again each time, then a look at the chip or, after a
// finished hold, one attempt.
bool bluetooth_ask() {
    namespace S = xyf::ble_sender;
#if defined(XYF_SIM)
    if (!xyf_sim::ble_sender()) return true;
#endif
    static bool done XYF_DATA = false;
    if (done) return true;
    if (bluetooth_busy()) return false;
    if (mounted && !bluetooth_close_window(false)) return false;
    S::ask(firmware_buffer());
    bluetooth_ran();
    return done = true;
}
xyf::ble_sender::Said bluetooth_sender(xyf_core::ble::App target, bool confirm, bool& verify) {
    namespace S = xyf::ble_sender;
    namespace bt = xyf_core::ble;
    if (const char* busy = bluetooth_busy()) return {busy, nullptr};
    static_assert(firmware_buffer_bytes >= S::work_bytes, "room for the file and the gate's copy");
    uint8_t* const work = firmware_buffer();
    uint8_t* const data = work + bt::owner::header_bytes;
    uint32_t bytes = 0;
    const U32 code =
        file_client::read_file(bt::release(bt::App::v102).file, 0, false, data, bt::image_bytes, bytes, mounted);
    const bool verified = !code && bytes == bt::image_bytes && bt::approved(data, bt::release(bt::App::v102).pin);
    if (mounted && !bluetooth_close_window(false)) return {"Storage did not close", nullptr};
    if (code == P::s_not_found) {
        if (!S::saved_image(data)) return {"Add OP-XY 1.2.5 or 1.2.6 first", nullptr};
    } else if (!verified) return {"Can't verify the Bluetooth file", nullptr};
    if (!confirm) return S::look(work, target, verify);
    bt::owner::OneAttempt hold(true); // this finished hold alone, never saved
    if (!xyf::battery::update_power(xyf::battery::state, xyf::clock::ms(), usb_resets()))
        return {"Power changed: check it, then try again", nullptr};
    return S::install(work, target, hold);
}
