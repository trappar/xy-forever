// Rehearse the same file sizes, upload, rename and two closes as an update. No live journal, no
// Bluetooth commands and no claim that a normal close flushes the eMMC cache. Refuse pre-existing names.
namespace {
namespace fc = xy_forever::file_client;
namespace bt = xyf_core::ble;
const char trial_path[] = "/yaffs2/xy-forever/bluetooth.trial";
bool absent(const char* path) {
    // Check the name itself too. A stat alone can follow a dangling link.
    return fc::missing(path, mounted) == P::s_not_found;
}
bool close_window(bool wrote) {
    if (mounted == fc::mounted_stale && !a_serving()) return false;
    const auto r = fc::unmount();
    mounted = r.outcome ? fc::mounted_stale : 0;
    return !r.outcome && r.value == (wrote ? 3 : 1);
}
bool writing() { return menu_link::usb_command(storage_server::file_write_item) && !fc::mount_ready(mounted); }
bool storage_test(uint8_t* data) {
    constexpr U32 total = sizeof(bt::Record) + bt::image_bytes;
    char temp[file_engine::upload_bytes];
    file_engine::upload_name(temp, total, 0x54534554u);
    U32 kib, room;
    if (system_free(kib, &room) || room < total + (128u << 10) || !absent(temp) || !absent(trial_path) ||
        !absent("/yaffs2/xy-forever/bluetooth.job") || !writing())
        return false;
    // Inert record, with its own magic, that no recovery path accepts.
    for (U32 i = 0; i < sizeof(bt::Record); ++i) data[i] = 0;
    data[0] = 'T';
    data[1] = 'E';
    data[2] = 'S';
    data[3] = 'T';
    const U32 crc = xyf::crc::update(0, data, total);
    uint32_t put = 0, back = 0, error = 0;
    const bool stored = !fc::write_file(temp, data, total, crc, put, back, mounted);
    if (!close_window(true) || !stored || !writing()) return false;
    const bool moved = !fc::rename(temp, trial_path, error, mounted);
    if (!close_window(true) || !moved || !a_serving()) return false;
    uint32_t bytes = 0;
    if (fc::read_file(trial_path, 0, false, data, total, bytes, mounted) || bytes != total ||
        xyf::crc::update(0, data, bytes) != crc || !bt::approved(data + sizeof(bt::Record), bt::official_102) ||
        !writing())
        return false;
    const bool removed = !fc::change(0x25, trial_path, error, mounted);
    return close_window(true) && removed;
}
}

const char* bluetooth_check(bool confirm) {
    if (menu_busy() || settings_waiting() || startup_busy() || pack_import_busy() || writes_due)
        return "Busy: try again.";
    pack_scan_end();
    if (pack_import_free()) return "Bluetooth files unavailable";
    // The import scratch and the file client's mount are exclusively ours until this call returns.
    uint8_t* const data = firmware_buffer() + sizeof(bt::Record);
    uint32_t bytes = 0;
    const U32 code = file_client::read_file(bt::candidate, 0, false, data, bt::image_bytes, bytes, mounted);
    const char* why = code == P::s_not_found ? "Add OP-XY 1.2.5 or 1.2.6 first" :
                      code || bytes != bt::image_bytes || !bt::approved(data, bt::official_102) ?
                                               "Bluetooth image did not check" :
                                               nullptr;
    if (mounted && !close_window(false)) return "Storage did not close";
#if defined(XYF_SIM)
    if (!why && !confirm && !xyf_sim::ble_rehearsal()) return xyf_sim::ble_inventory();
#endif
    if (why || !confirm) return why;
    if (!xyf::battery::update_power(xyf::battery::state, xyf::clock::ms(), usb_resets()))
        return "Check USB power and charge to 30%";
#if defined(XYF_SIM)
    if (!xyf_sim::ble_rehearsal()) return xyf_sim::ble_install(data);
#endif
    const U32 start = xyf_boot::clock_ms();
    bool passed = a_serving() && !file_client::mount_ready(mounted) && storage_test(firmware_buffer());
    if (mounted && !close_window(false)) passed = false;
    char elapsed[11];
    xyf::decimal_text(elapsed, xyf_boot::clock_ms() - start);
    menu_log_event("Bluetooth storage test", passed ? "passed" : "stopped", elapsed, "ms");
    return passed ? "Storage checked, chip unchanged" : "Storage test stopped";
}
