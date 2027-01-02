// What the simulator puts in place of the parts it does not host: the stock 1.2.1 image in
// memory and the retained state the stock bootloader leaves at XY Forever's cold entry;
// cold.cpp's policy and report fixture. B's menu: host/sim/key_ui.cpp.
#include "runtime.hpp"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include "../../native/ldr.hpp"
#include "menu/usb_menu.hpp"
#include "boot/cold_layout.hpp"
#include "ui/knob_input.hpp"

namespace xyf_sim {
const char* stock_path = 0;
void cdc_wait(int ms, uint64_t event);
namespace {
std::vector<uint8_t> stock_image;    // {u32 address, u32 bytes, bytes...} records (xyf_dev/sim.py)
}
uint32_t driver() { return role ? b_driver : a_driver; }
uint32_t greet_flag_address(const uint8_t* b_sdram) {
    using namespace xy_forever::usb_menu;
    uint32_t marker[4];
    memcpy(marker, b_sdram + (reboot_marker - 0x80000000u), sizeof(marker));
    return marker[2] == marker_os && marker[3] ? marker[3] : greet_sites[0].flag;
}
void os_loaded() {
    for (const auto& site : xy_forever::usb_menu::greet_sites) *static_cast<volatile uint8_t*>(host(site.flag)) = 0;
}
// The board reads the stock image once, before it forks: each processor's start (power-on or reset) copies it from
// memory it shares with the board, never reading the file again.
void read_stock() {
    if (!stock_image.empty()) return;
    FILE* f = fopen(stock_path, "rb");
    if (!f) crash("stock memory image %s missing", stock_path);
    struct stat st;
    if (fstat(fileno(f), &st) || st.st_size <= 0) crash("stock memory image %s unreadable", stock_path);
    stock_image.resize(size_t(st.st_size));
    if (fread(stock_image.data(), 1, stock_image.size(), f) != stock_image.size())
        crash("stock memory image short read");
    fclose(f);
}
// fresh_sdram: this processor's SDRAM is all zeros (a new or cleared file, never started on); its private memory is at
// a power-on or reset start (reset_private_memory): a zero run is skipped there, written elsewhere.
void load_stock(bool fresh, bool fresh_sdram) {
    read_stock();
    for (size_t at = 0; at + 8 <= stock_image.size();) {
        uint32_t address, bytes;
        memcpy(&address, &stock_image[at], 4);
        memcpy(&bytes, &stock_image[at + 4], 4);
        at += 8;
        if (bytes & 0x80000000u) { // zero_run (xyf_dev/sim.py)
            bytes &= 0x7fffffffu;
            const bool zero = address >= 0x80000000u ? fresh_sdram : fresh;
            if (!zero && mapped(address, bytes)) memset(host(address), 0, bytes);
            continue;
        }
        if (at + bytes > stock_image.size()) crash("stock memory image truncated");
        if (mapped(address, bytes)) memcpy(host(address), &stock_image[at], bytes);
        at += bytes;
    }
}
// The retained state at cold entry that the hosted code checks (cold_storage capture_state,
// peer_services capture_state, cold_heap inspect, retained_lookup), as the device's cold-entry reports showed it.
#include "emmc_status.ipp"
bool emmc_mode() { return (shared->emmc_probe || shared->emmc_status) && !ble_adapter() && !ble_observe(); }
void cold_state(int which, bool power_on, bool play) {
    otp_start();                                      // stock may have initialized B's OTP before XY Forever
    if (!which && ble_observe()) {
        // Last two stock EXT_CSD reads. The negative case tests refusal before dereferencing the pointer.
        constexpr uint32_t first = 0x11802f80u, second = 0x11803180u;
        w32(0x11802f4cu, first);
        w32(0x11802f50u, shared->ble_fault == 4 ? 0xffffffffu : second);
        for (uint32_t at : {first, second}) {
            w8(at + 192, 8);
            w8(at + 33, at == second);
            w8(at + 249, 0);
            w8(at + 250, 8);
            w8(at + 251, 0);
            w8(at + 252, 0);
        }
    }
    if (!which && emmc_mode()) {
        const int fault = shared->emmc_probe;
        w32(0x880730f8u, 3);
        w32(0x880730f4u, 0x5a7e);
        w32(0x20076000u, 0x10);
        w32(0x20076024u, 0xffc2);
        w32(0x20076044u, fault == 2 ? 0x10025 : 0x10021);
        w32(0x2007602cu, fault == 3 ? 0xa000204d : fault == 8 ? 0x20002251 : 0x2000204d);
        w32(0x20076030u, fault == 4 ? 0xe00 : 0x900);
        if (emmc_status_mode()) {
            w32(0x2007602cu, 0x2000204cu);
            w32(0x20076044u, shared->emmc_status == 9 ? 5 : 1);
        }
        w32(0x20076080u, 0x600);
        w32(0x11b002a4u, 0);
        w32(0x11b002a8u, 0);
        w32(0x11b002acu, fault == 5 ? 0x80 : 0);
        w32(0x88072d90u, 0);
        constexpr uint32_t first = 0x11802f80u, second = 0x11803180u;
        w32(0x11802f4cu, first);
        w32(0x11802f50u, fault == 6 ? 0xffffffffu : second);
        for (uint32_t at : {first, second}) {
            w8(at + 179, fault == 7 ? 1 : 0);
            w8(at + 192, 8);
            w8(at + 33, 1);
            w8(at + 249, 0);
            w8(at + 250, 4);
            w8(at + 251, 0);
            w8(at + 252, 0);
        }
    }
    if (which == 1) w32(0x11b0128cu, 0); // stock reloads idle metadata, even after a cut
    w8(0x8807cac4u, uint8_t(which));                    // role
    w32(0x88a1cdb4u, 0x10);                             // the PSoC's power state: on
    w8(0x88a1f3bcu, 0);
    w8(0x8804f6e4u, 0);
    w8(0x11907ab4u, 1);
    w32(0x11b0029cu, 1);
    w32(0x88073000u, 0x11b00200u);  // storage controller open, its reference held
    w32(0x11b00298u, 0x88072d8cu);
    w8(0x88072d8cu, 1);
    w32(0x1fc02104u, 1u << 11);                          // IMASK: IVG11
    const uint32_t rsi = 0x48;                           // storage controller interrupt (SEC source 0x48)
    w8(0x11b00ac4u + rsi, rsi + 1);
    w32(0x11b008d0u + (rsi + 1) * 4, 0x88a061d6u);
    w32(0x11b005d4u + (rsi + 1) * 8, 0x11b00200u);
    w32(0x20004800u + rsi * 8, 5);
    for (uint32_t i = 0; i != 4; ++i) w32(0x8803d06cu + 4 * i, 0);   // stock log sinks (muted)
    for (uint32_t i = 0; i != 4; ++i) w32(0x8803f6b8u + 4 * i, 0);   // posix provider registry: empty
    for (uint32_t i = 0; i != 9; ++i) w8(0x8803d880u + i, uint8_t("SIM00001"[i]));   // the metadata's serial
    // Stock allocator: one heap, break above the SPI driver records placed below.
    w32(0x889ebaa0u, 0x88a65bf8u);
    w32(0x889ebaa4u, 1);
    w32(0x88a2a4d0u, 0x88a65bf8u);
    w32(0x88a2a4d4u, 0x01fffffcu);
    w32(0x88a2a4d8u, 0);
    w32(0x88a2a4dcu, 0);
    const uint32_t context = 0x88a65bf8u;
    w32(context, 0x88a65c18u);
    w32(context + 4, 0x01ffffdcu);
    w32(context + 8, 0);
    w32(context + 12, 0x88a68000u);
    w32(context + 16, 0);
    w32(context + 20, 0);
    w32(context + 24, 0);
    // SPI link driver (peer_services capture_state / shape): retained, closed.
    const uint32_t d = driver(), spi = which ? 0x20055004u : 0x20057004u;
    memset(host(d), 0, 0x400);
    w32(which ? 0x11b00060u : 0x11b00064u, d);
    w32(d, which ? 0x11906f24u : 0x119072f0u);
    w32(d + 8, spi);
    w32(d + 0xc, which ? 0x20080000u : 0x20084000u);
    w32(d + 0x10, which ? 0x20081000u : 0x20085000u);
    for (uint32_t id = 0x14; id <= 0x15; ++id) {        // the two link DMA-error interrupts stay registered
        w8(0x11b00ac4u + id, uint8_t(id + 1));
        w32(0x11b008d0u + (id + 1) * 4, 0x88a303d4u);
        w32(0x11b005d4u + (id + 1) * 8, 0x88a306e8u + (id - 0x14) * 0x34u);
        w32(0x20004800u + id * 8, 5);
    }
    const uint32_t gpio = d + 0x800;                     // the retained GPIO callback vector
    memset(host(gpio), 0, 0x40);
    w32(0x88a30650u, gpio);
    w32(0x88a30654u, which ? 2 : 1);
    if (which) {
        w32(gpio, 1);
        w32(gpio + 4, 0x20);
        w32(gpio + 8, 0x11a00664u);
        w32(gpio + 12, d);
        w32(gpio + 16, 0);
        w32(gpio + 20, 0x400000);
        w32(gpio + 24, 0x11a00458u);
        w32(gpio + 28, d);
    } else {
        w32(gpio, 0);
        w32(gpio + 4, 0x8000);
        w32(gpio + 8, 0x889f6244u);
        w32(gpio + 12, d);
        w32(0x8804f6e0u, primary);
        w32(primary, 0);
        w32(primary + 4, 0);
    }
    if (which == 1) {
        w32(0x880734c0u, 0x11a03e04u);                   // stock CDC receive callback
        w8(0x88a35934u, 0);                              // stock USB not started
        // Boot-time key snapshot (PSoC reply type 0x42, 10-byte bitmap; KPlay = bit 51).
        const uint32_t frame = 0x8807ce7eu;
        memset(host(frame), 0, 16);
        w8(frame + 2, 0x42);
        w8(frame + 3, 0x0a);
        if (play) w8(frame + 4 + 51 / 8, uint8_t(1u << (51 % 8)));
        if (power_on && emmc_mode()) {
            const int held = shared->emmc_keys.exchange(0);
            if (held) w8(frame + 10, r8(frame + 10) | 0x10);
            if (held == 2) w8(frame + 7, 1); // extra COM
            if (held == 3) w8(frame + 5, 0x20); // other stock menu key
            if (held == 4) w8(frame + 10, r8(frame + 10) | 0x80); // extra SHIFT
        }
        if (power_on && emmc_mode() && shared->emmc_probe == 9) { // retained reboot marker and stock USB
            namespace menu = xy_forever::usb_menu;
            w32(menu::reboot_marker, menu::reboot_magic);
            w32(menu::reboot_marker + 4, ~menu::reboot_magic);
            w8(0x88a35934u, 1);
            w32(0x88a3593cu, 0x40);
        }
        if (shared->ble_task == 5) w8(frame + 4 + 55 / 8, r8(frame + 4 + 55 / 8) | 0x80);
        constexpr uint32_t h = 0x88a3e014u, u = h + 0x80f8;
        w32(h, 0x88a24220u);
        w32(h + 0x80f0, u);
        w32(u, 0x11b0122cu);
        w32(u + 0x18, 0x2000);
        w32(u + 0x1c, 0x88800000u);
        w32(u + 0x20, 0x1000);
        w32(u + 0x24, 0x88802000u);
        // The stock PSoC receive queue's indexes as the device showed them idle in the menu (25/25).
        w32(xy_forever::knob_input::read_index, 25);
        w32(xy_forever::knob_input::write_index, 25);
        // Display framebuffer (SCREEN reads it): a plain test pattern; the menu is not drawn.
        const uint32_t fb = 0x89c00000u;
        w32(0x8803dc58u, fb);
        uint16_t* px = static_cast<uint16_t*>(host(fb));
        for (uint32_t x = 0; x != 480; ++x)
            for (uint32_t y = 0; y != 256; ++y) px[x * 256 + y] = uint16_t(((x / 40 + y / 40) & 1) ? 0x2104 : 0x0000);
    }
    (void)power_on;
}
}

// cold.cpp: the cold LDR policy published for file boot's admission check (the same ranges:
// target/boot/cold_policy.inc).
namespace {
using xyf_core::Range;
#include "../../target/boot/cold_policy.inc"
const xyf_core::Policy sim_policy = {allowed, sizeof(allowed) / sizeof(allowed[0]), protected_ranges,
                                     sizeof(protected_ranges) / sizeof(protected_ranges[0])};
}
extern "C" {
const xyf_core::Policy* volatile xy_forever_cold_policy = &sim_policy;
}
