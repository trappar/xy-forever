#if defined(XYF_EMMC_STATUS) &&                                                                                        \
    (defined(XYF_EMMC_PROBE) || defined(XYF_BLE_PROBE) || defined(XYF_EMMC_OFFLINE_TEST) || defined(XYF_SIM))
#error The terminal CMD13 diagnostic is a separate build.
#endif
#if defined(XYF_EMMC_STATUS) || defined(XYF_SIM)
#include "link/emmc_query.hpp"
#include "platform/clock.hpp"
#include "platform/smmr.hpp"
namespace xyf { namespace emmc_status {
namespace {
volatile uint32_t used XYF_DATA = 0;
struct Reader {
    uint32_t now_ms() const {
        uint32_t low, high;
        XYF_CYCLES(low, high);
        return clock::ms_from_cycles(low, high);
    }
    uint32_t byte(uint32_t at) const { return *XYF_PTR(const volatile uint8_t*, at); }
    uint32_t half(uint32_t at) const { return *XYF_PTR(const volatile uint16_t*, at); }
    uint32_t word(uint32_t at) const { return *XYF_PTR(const volatile uint32_t*, at); }
    __attribute__((noinline)) uint32_t mmr(uint32_t at) const {
#if defined(XYF_SIM)
        return xyf_sim::emmc_read(at);
#else
        return smmr::read32(at);
#endif
    }
    // Fixed stores only. Each accessor has a separate linked instruction check.
    __attribute__((noinline)) void mask_irq() const {
#if defined(XYF_SIM)
        xyf_sim::emmc_write(0x20076024u, 0);
#else
        *XYF_PTR(volatile uint32_t*, ep::controller_base + 0x24) = 0;
        XYF_SSYNC();
#endif
    }
    __attribute__((noinline)) void set_rca() const {
#if defined(XYF_SIM)
        xyf_sim::emmc_write(0x20076028u, address);
#else
        *XYF_PTR(volatile uint32_t*, ep::controller_base + 0x28) = address;
        XYF_SSYNC();
#endif
    }
    __attribute__((noinline)) void send_status() const {
#if defined(XYF_SIM)
        xyf_sim::emmc_write(0x2007602cu, request);
#else
        *XYF_PTR(volatile uint32_t*, ep::controller_base + 0x2c) = request;
        XYF_SSYNC();
#endif
    }
};
}
Report query(bool safe) {
    Reader reader;
    Report report;
    for (uint32_t i = 0; i != sizeof(report); ++i) reinterpret_cast<volatile uint8_t*>(&report)[i] = 0;
    report.flags = once(reader, report, safe, used);
    return report;
}
}}
#endif
