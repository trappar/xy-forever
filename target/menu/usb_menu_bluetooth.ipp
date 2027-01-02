// The simulator's owner model behind the page (set ble_trial 0). The OP-XY's own is usb_menu_bluetooth_sender.ipp.
const char* bluetooth_check(bool confirm) {
    namespace bt = xyf_core::ble;
    if (const char* busy = bluetooth_busy()) return busy;
    // The import scratch and the file client's mount are exclusively ours until this call returns.
    uint8_t* const data = firmware_buffer() + bt::owner::header_bytes;
    const bt::Release& want = bt::release(bt::App::v102);
    uint32_t bytes = 0;
    const U32 code = file_client::read_file(want.file, 0, false, data, want.bytes, bytes, mounted);
    const char* why = code == P::s_not_found                                       ? "Add OP-XY 1.2.5 or 1.2.6 first" :
                      code || bytes != want.bytes || !bt::approved(data, want.pin) ? "Can't verify the Bluetooth file" :
                                                                                     nullptr;
    if (mounted && !bluetooth_close_window(false)) return "Storage did not close";
    if (why) return why;
    if (!confirm) return xyf_sim::ble_inventory();
    bt::owner::OneAttempt hold(true); // local to this completed physical hold, never serialized
    if (!xyf::battery::update_power(xyf::battery::state, xyf::clock::ms(), usb_resets()))
        return "Check power, then try again";
    return xyf_sim::ble_install(data, hold);
}
