// All rehearsal frames, the trial journal, marker and synthetic identities stay in RAM.
// The old inert storage-only exercise remains available separately in the host simulator.
namespace {
namespace fc = xy_forever::file_client;
namespace bt = xyf_core::ble;
namespace own = bt::owner;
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
#if defined(XYF_SIM)
bool writing() { return menu_link::usb_command(storage_server::file_write_item) && !fc::mount_ready(mounted); }
// An inert record and synthetic digest, with the same layout as the owner's public evidence.
// Never sample a real identity or manufacture a live job in the Blackfin rehearsal.
bool trial_header(uint8_t* data, bool check) {
    bt::Record r = {};
    r.bytes[0] = 'T';
    r.bytes[1] = 'E';
    r.bytes[2] = 'S';
    r.bytes[3] = 'T';
    r.bytes[4] = 2;
    r.bytes[5] = 1;
    r.bytes[6] = 1;
    bt::Original original = {};
    original.size = own::digest_bytes;
    for (U32 i = 0; i != original.size; ++i) original.bytes[i] = uint8_t(i + 1);
    uint8_t* const identity = data + sizeof(r);
    if (!check && !own::encode_digest(identity, r, original)) return false;
    bt::Original got = {};
    if (!own::decode_digest(got, r, identity) || got.size != original.size) return false;
    for (U32 i = 0; i != got.size; ++i)
        if (got.bytes[i] != original.bytes[i]) return false;
    xyf_core::hash::Sha256 sha;
    xyf_core::hash::Digest sum;
    if (!sha.update(r.bytes, 32) || !sha.update(bt::official_102.bytes, 32) || !sha.update(got.bytes, got.size) ||
        !sha.finish(sum))
        return false;
    for (U32 i = 0; i != 32; ++i) r.bytes[i + 32] = sum.bytes[i];
    for (U32 i = 0; i != sizeof(r); ++i) {
        if (check && r.bytes[i] != data[i]) return false;
        if (!check) data[i] = r.bytes[i];
    }
    return true;
}
bool storage_test(uint8_t* data, own::OneAttempt& hold) {
    constexpr U32 total = own::header_bytes + bt::image_bytes;
    char temp[file_engine::upload_bytes];
    file_engine::upload_name(temp, total, 0x54534554u);
    U32 kib, room;
    if (system_free(kib, &room) || room < total + (128u << 10) || !absent(temp) || !absent(trial_path) ||
        !absent("/yaffs2/xy-forever/bluetooth.job") || !writing())
        return false;
    if (!trial_header(data, false) ||
        own::decide(own::Version::original, own::Evidence::writing, hold.consume(), true, 0) != own::Action::write)
        return false;
    const U32 crc = xyf::crc::update(0, data, total);
    uint32_t put = 0, back = 0, error = 0;
    const bool stored = !fc::write_file(temp, data, total, crc, put, back, mounted);
    if (!close_window(true) || !stored || !writing()) return false;
    const bool moved = !fc::rename(temp, trial_path, error, mounted);
    if (!close_window(true) || !moved || !a_serving()) return false;
    uint32_t bytes = 0;
    if (fc::read_file(trial_path, 0, false, data, total, bytes, mounted) || bytes != total ||
        xyf::crc::update(0, data, bytes) != crc || !trial_header(data, true) ||
        !bt::approved(data + own::header_bytes, bt::official_102) ||
        own::decide(own::Version::original, own::Evidence::writing, hold.consume(), true, 0) != own::Action::confirm ||
        !writing())
        return false;
    const bool removed = !fc::change(0x25, trial_path, error, mounted);
    return close_window(true) && removed;
}
#endif
}

const char* bluetooth_check(bool confirm) {
    if (menu_busy() || settings_waiting() || startup_busy() || pack_import_busy() || writes_due)
        return "Busy: try again.";
    pack_scan_end();
    if (pack_import_free()) return "Bluetooth files unavailable";
    // The import scratch and the file client's mount are exclusively ours until this call returns.
    static_assert(firmware_buffer_bytes >= own::header_bytes + bt::rehearsal_bytes, "room for RAM-only transfer");
    uint8_t* const data = firmware_buffer() + own::header_bytes;
    uint32_t bytes = 0;
    const U32 code = file_client::read_file(bt::candidate, 0, false, data, bt::image_bytes, bytes, mounted);
    const char* why = code == P::s_not_found ? "Add OP-XY 1.2.5 or 1.2.6 first" :
                      code || bytes != bt::image_bytes || !bt::approved(data, bt::official_102) ?
                                               "Can't verify the Bluetooth file" :
                                               nullptr;
    bool rehearsal = true;
#if defined(XYF_SIM)
    rehearsal = xyf_sim::ble_rehearsal() && !xyf_sim::ble_storage_trial();
#endif
    if (rehearsal && confirm && !why && (!absent(trial_path) || !absent("/yaffs2/xy-forever/bluetooth.job")))
        why = "Unfinished Bluetooth files found";
    if (mounted && !close_window(false)) return "Storage did not close";
#if defined(XYF_SIM)
    if (!why && !confirm && !xyf_sim::ble_rehearsal()) return xyf_sim::ble_inventory();
#endif
    if (why || !confirm) return why;
    own::OneAttempt hold(confirm); // local to this completed physical hold, never serialized
    if (!xyf::battery::update_power(xyf::battery::state, xyf::clock::ms(), usb_resets()))
        return "Check power, then try again";
#if defined(XYF_SIM)
    if (!xyf_sim::ble_rehearsal()) return xyf_sim::ble_install(data, hold);
    if (xyf_sim::ble_storage_trial()) {
        bool passed = a_serving() && !file_client::mount_ready(mounted) && storage_test(firmware_buffer(), hold);
        if (mounted && !close_window(false)) passed = false;
        return passed ? "Storage checked, chip unchanged" : "Rehearsal stopped";
    }
#endif
    const U32 start = xyf_boot::clock_ms();
    U32 chunks = 0;
    const bool passed = a_serving() && bt::rehearse(data, hold, chunks);
    char elapsed[11], count[11];
    xyf::decimal_text(elapsed, xyf_boot::clock_ms() - start);
    xyf::decimal_text(count, chunks);
    menu_log_event("Bluetooth rehearsal", passed ? "passed" : "stopped", count, "chunks");
    if (passed) menu_log_event("Simulated 1.0.2 verified", "chip unchanged", elapsed, "ms");
    return passed ? "Rehearsal passed, chip unchanged" : "Rehearsal stopped";
}
