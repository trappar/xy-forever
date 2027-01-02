#include "link/emmc_sample.hpp"
#include "platform/smmr.hpp"

#if defined(XYF_EMMC_PROBE) || defined(XYF_SIM)
namespace xyf { namespace emmc_probe {
namespace {
struct Reader {
    uint32_t byte(uint32_t at) const { return *XYF_PTR(const volatile uint8_t*, at); }
    uint32_t half(uint32_t at) const { return *XYF_PTR(const volatile uint16_t*, at); }
    uint32_t word(uint32_t at) const { return *XYF_PTR(const volatile uint32_t*, at); }
    // Outside any hardware loop. The only system MMR accesses, always padded for anomaly 19000058.
    __attribute__((noinline)) uint32_t mmr(uint32_t at) const { return smmr::read32(at); }
};
}
Report observe(bool safe) {
    Reader reader;
    return inspect(reader, safe);
}
}}
#endif
