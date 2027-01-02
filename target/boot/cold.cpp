#include "boot/cold_layout.hpp"
#include "platform/hw.hpp"
#include "platform/crc32.hpp"
#include "boot/cold.hpp"
#include "spans/span_check.hpp"
#include "platform/smmr.hpp"
#include "../../native/ldr.hpp"
#include "boot/file_boot.hpp"
#include "boot/hand_over.hpp"
// Set by file boot: 1 when an admitted, CRC-checked storage image (bytes below) sits
// in the boot buffer. cold.cpp re-admits it before use.
extern "C" volatile uint32_t xy_forever_storage_image_loaded;
extern "C" volatile uint32_t xy_forever_storage_image_bytes;
// No library image to boot (file_boot.cpp): B shows why; both then halt.
extern "C" void xy_forever_no_image();
// The cold LDR policy, published for file boot's admission check.
extern "C" {
const xyf_core::Policy* volatile xy_forever_cold_policy XYF_DATA = 0;
}

// the stock CPLB tables (docs/hardware/boot.md) describe the SPI2 memory-mapped window
// (0x40000000..0x48000000) as ordinary memory, for data and for instructions, and nothing answers an access there
// while XY Forever runs. The core also starts the accesses of a mispredicted path: a load through a value that
// lies in the window (the link's command items are 0x434dxxxx; so is much text), or a return or jump to one, is
// never executed, but its bus access stays pending, and from then on no SSYNC completes. A then stopped in the
// stock SD driver's next SSYNC, B's storage close got no answer and the menu showed "Internal link lost".
// Here, on both processors, once, before file boot's link starts: the window's data CPLBs become I/O device space
// (CPROPS, DCPLB_DATA bits 14..12, = 4: the core sends no speculative read there; a real access still works) and
// its instruction CPLBs become invalid (nothing runs from there). The image booted afterwards installs its own
// tables at its start. Each table as the Programming Reference asks: interrupts off, ENCPLB (bit 1 of
// L1DM_DCTL / L1IM_ICTL) off, CSYNC, the writes, CSYNC, the control word back, SSYNC. Registers only (the data
// cache holds dirty lines), and only the scratch ones.
extern "C" void xy_forever_guard_spi2_window() __asm__("xy_forever_guard_spi2_window");
__asm__(".text\n"
        ".align 2\n"
        ".global xy_forever_guard_spi2_window\n"
        ".type xy_forever_guard_spi2_window, STT_FUNC\n"
        "xy_forever_guard_spi2_window:\n"
        "    CLI R3;\n"
        "    P0.H = 0x1fc0;\n"                   // L1DM_DCTL
        "    P0.L = 0x0004;\n"
        "    P1.H = 0x1fc0;\n"                   // L1DM_DCPLB_ADDR0..15
        "    P1.L = 0x0100;\n"
        "    P2.H = 0x1fc0;\n"                   // L1DM_DCPLB_DATA0..15
        "    P2.L = 0x0200;\n"
        "    R2 = [P0];\n"
        "    R1 = R2;\n"
        "    BITCLR(R1, 1);\n"
        "    CSYNC;\n"
        "    [P0] = R1;\n"
        "    CSYNC;\n"
        "    P0 = 16;\n"
        "1:\n"
        "    R0 = [P1++];\n"
        "    R1 = [P2];\n"
        "    R0 >>= 27;\n"                       // 0x40000000..0x47ffffff: 8
        "    R0 += -8;\n"
        "    CC = R0 == 0;\n"
        "    IF !CC JUMP 2f;\n"
        "    CC = BITTST(R1, 0);\n"              // a valid entry only
        "    IF !CC JUMP 2f;\n"
        "    BITCLR(R1, 12);\n"
        "    BITCLR(R1, 13);\n"
        "    BITSET(R1, 14);\n"
        "    [P2] = R1;\n"
        "2:\n"
        "    P2 += 4;\n"
        "    P0 += -1;\n"
        "    CC = P0 == 0;\n"
        "    IF !CC JUMP 1b;\n"
        "    P0.H = 0x1fc0;\n"
        "    P0.L = 0x0004;\n"
        "    CSYNC;\n"
        "    [P0] = R2;\n"
        "    SSYNC;\n"
        "    P0.L = 0x1004;\n"                   // L1IM_ICTL, ICPLB_ADDR0..15, ICPLB_DATA0..15
        "    P1.L = 0x1100;\n"
        "    P2.L = 0x1200;\n"
        "    R2 = [P0];\n"
        "    R1 = R2;\n"
        "    BITCLR(R1, 1);\n"
        "    CSYNC;\n"
        "    [P0] = R1;\n"
        "    CSYNC;\n"
        "    P0 = 16;\n"
        "3:\n"
        "    R0 = [P1++];\n"
        "    R1 = [P2];\n"
        "    R0 >>= 27;\n"
        "    R0 += -8;\n"
        "    CC = R0 == 0;\n"
        "    IF !CC JUMP 4f;\n"
        "    BITCLR(R1, 0);\n"
        "    [P2] = R1;\n"
        "4:\n"
        "    P2 += 4;\n"
        "    P0 += -1;\n"
        "    CC = P0 == 0;\n"
        "    IF !CC JUMP 3b;\n"
        "    P0.H = 0x1fc0;\n"
        "    P0.L = 0x1004;\n"
        "    CSYNC;\n"
        "    [P0] = R2;\n"
        "    SSYNC;\n"
        "    STI R3;\n"
        "    RTS;\n"
        ".size xy_forever_guard_spi2_window, .-xy_forever_guard_spi2_window\n");

namespace {
using xyf_core::Byte;
using xyf_core::Range;
using xyf_core::U32;

static_assert(sizeof(void*) == 4, "Blackfin-only cold adapter");

__attribute__((noreturn)) void stop() {
    // Stay on the reversible OS layer. A power-cycle with COM remains the
    // operator recovery entry. No SPI, NAND, USB or companion call occurs here.
    for (;;) __asm__ volatile("IDLE;");
}

#include "cold_policy.inc"
}

// Linker bounds checked against the zero initializers in the ELF. A warm start still has the old
// module's bytes here. Clear on every entry, before either processor starts a service.
extern "C" uint32_t boot_zero_start[] __asm__("__boot_zero_start");
extern "C" uint32_t boot_zero_end[] __asm__("__boot_zero_end");
extern "C" const xyf::BootHead boot_heads_start[] __asm__("__boot_heads_start");
extern "C" const xyf::BootHead boot_heads_end[] __asm__("__boot_heads_end");
void xy_forever_cold_run() {
    for (uintptr_t p = uintptr_t(boot_zero_start); p < uintptr_t(boot_zero_end); p += sizeof(uint32_t))
        *reinterpret_cast<volatile uint32_t*>(p) = 0;
    for (const xyf::BootHead* head = boot_heads_start; head != boot_heads_end; ++head) {
        static_cast<volatile uint32_t*>(head->at)[0] = head->first;
        static_cast<volatile uint32_t*>(head->at)[1] = head->second;
    }
    xyf::crc::make_tables(); // before anything takes a CRC; with wrong tables the three checks below stop here
    using namespace xy_forever::cold;
    const Descriptor& descriptor = xy_forever_cold_descriptor;
    // No embedded OS: the descriptor carries only the stock helper CRCs.
    if (descriptor.magic != descriptor_magic || descriptor.version != 1 || descriptor.payload_bytes != 0) stop();
    if (xyf::smmr::read32(0x20000020u) != 0x11a00000u) stop();
    using xyf::spans::crc_at;
    if (crc_at(0x88a346a6u, 0x176) != descriptor.loader_crc32 || crc_at(0x8803d000u, 0x2a) != descriptor.cache_crc32 ||
        crc_at(0x0803e0c0u, 0x82) != descriptor.l1_copy_crc32)
        stop();
    const xyf_core::Policy policy = {allowed, sizeof(allowed) / sizeof(allowed[0]), protected_ranges,
                                     sizeof(protected_ranges) / sizeof(protected_ranges[0])};
    xy_forever_cold_policy = &policy;
    xy_forever_guard_spi2_window();   // before any link traffic
    // XY Forever: both processors, every boot; a reads the firmware
    // file and serves it to b; each boots it only after a commit. Always
    // returns.
    xy_forever_file_boot();
    if (xy_forever::hand_over::decided()) { // both agreed: the version just installed, over this one
        xy_forever::hand_over::go();
        stop();
    }

    // The outer stream initially occupied 0x8a000000. It is now fully consumed.
    // re-admit file boot's storage image by structure (same policy
    // and entry; hand_off has CRC-checked this exact copy).
    const U32 n = xy_forever_storage_image_bytes;
    xyf_core::Summary loaded;
    // Nothing to fall back to: B says so on screen; both wait for a power cycle.
    if (xy_forever_storage_image_loaded != 1u || n < 32 || n > source_capacity ||
        xyf_core::inspect(reinterpret_cast<const Byte*>(0x8a000000u), n, policy, loaded) != xyf_core::Error::ok ||
        loaded.entry != 0x11a00000u) {
        xy_forever_no_image();
        stop();
    }
    // Reuse only the retained cold boot environment; this is never called from
    // a running stock OS. Its valid branch uses only ROM and protected routines.
    // Physical address independence and processor handoff remain qualification
    // gates; building this experimental adapter does not establish either.
    typedef U32 RamBoot(U32);
    reinterpret_cast<RamBoot*>(0x88a3477au)(0x8a000000u);
    stop();
}
