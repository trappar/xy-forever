// Included by devices.cpp. Only the dedicated A-side diagnostic uses this scripted controller.
// Every controller store is checked for its exact order, address and value.
bool emmc_status_mode() { return shared->emmc_status && !shared->emmc_probe && !ble_adapter() && !ble_observe(); }
namespace {
uint32_t stores = 0, events = 0;
}
void emmc_write(uint32_t address, uint32_t value) {
    constexpr uint32_t ports[] = {0x20076024u, 0x20076028u, 0x2007602cu}, words[] = {0, 0x5a7e0000u, 0xa000214du};
    if (role || !emmc_status_mode() || shared->rw_open || shared->partition || stores >= 3 ||
        address != ports[stores] || value != words[stores])
        crash("invalid CMD13 observer write");
    log("CMD13 write %u %08x %08x", ++stores, address, value);
    if (stores == 1 && shared->emmc_status == 5) return;
    w32(address, value);
    if (stores == 3) {
        w32(address, 0x2000214du);
        w32(0x20076030u, shared->emmc_status == 4 ? 0xe00 : 0x900);
    }
}
uint32_t emmc_read(uint32_t address) {
    if (role || !emmc_status_mode()) crash("unarmed CMD13 observation");
    const int fault = shared->emmc_status;
    switch (address) {
    case 0x20076000u:
    case 0x20076080u:
    case 0x2007602cu:
    case 0x20076024u: break;
    case 0x20076044u:
        if (stores == 3 && (++events > 1 || fault == 2) && fault != 3) return fault == 6 ? 0x45u : 5u;
        if (stores == 2 && fault == 7) return 5u;
        break;
    case 0x20076030u:
        if (stores != 3 || events < 2) crash("premature response read");
        log("CMD13 response read");
        if (fault == 8) w32(0x11b002acu, 0x80);
        break;
    default: crash("unexpected CMD13 observation");
    }
    return r32(address);
}
