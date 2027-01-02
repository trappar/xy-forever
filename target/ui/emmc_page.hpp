#ifndef XYF_EMMC_PAGE_HPP
#define XYF_EMMC_PAGE_HPP
#include "link/emmc_probe.hpp"
#include "ui/frame.hpp"
#include "platform/decimal.hpp"
#include "../../native/text.hpp"

namespace xyf { namespace emmc_probe {
static inline void draw(uint16_t* fb, const Report& r) {
    char flags[] = "flags 00000000    card 00000000";
    char cmd[] = "cmd   00000000    raw  00000000";
    char masks[] = "mask  00000000    irq  00000000";
    namespace text = xyf_core::text;
    text::hex32(flags + 6, r.flags);
    text::hex32(flags + 23, r.card);
    text::hex32(cmd + 6, r.command);
    text::hex32(cmd + 23, r.raw);
    text::hex32(masks + 6, r.mask);
    text::hex32(masks + 23, r.irq);
    char size[40] = "cache size (Kbit)  ";
    xyf::decimal_text(size + 19, r.cache_kbit);
    const char* lines[] = {flags, cmd, masks, r.cache_kbit ? size : "cache size unknown",
                           "Power off, then turn on holding PLAY."};
    ui::draw_crash(fb, "eMMC snapshot", r.flags ? "Check stopped with warnings." : "Read-only snapshot complete.",
                   lines, 5, nullptr);
}
}}
#endif
