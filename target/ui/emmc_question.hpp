#ifndef XYF_EMMC_QUESTION_HPP
#define XYF_EMMC_QUESTION_HPP
#include "link/emmc_status.hpp"
#include "ui/frame.hpp"
#include "../../native/text.hpp"
namespace xyf { namespace emmc_status {
enum Phase : uint32_t { idle, clearing, asking, down, confirmed, cancelled };
struct Question {
    Phase phase;
    uint32_t held, since;
    void key(uint32_t k, uint32_t pressed, bool injected, uint32_t now) {
        if (injected || pressed > 1) phase = cancelled;
        else if (phase == clearing && (k == 51 || k == 52)) {
            const uint32_t bit = k == 51 ? 1 : 2;
            if (pressed) held |= bit;
            else held &= ~bit;
        } else if (k == 7 && pressed && phase == asking) {
            since = now;
            phase = down;
        } else if (k == 7 && !pressed && phase == down && now - since >= 150 && now - since < 2000) phase = confirmed;
        else phase = cancelled;
    }
};
static inline void draw(uint16_t* fb, uint32_t stage, const Report* r) {
    const char* restart = "Power off, then turn on holding PLAY.";
    if (!r) {
        if (stage == 4) {
            const char* lines[] = {"Use no other keys.", "Wait for the m2 question."};
            ui::draw_crash(fb, "eMMC status", "Release PLAY and STOP now.", lines, 2, nullptr);
        } else if (!stage) {
            const char* lines[] = {"One status request, no flush.", "Hold m2 briefly and release within 5 s.",
                                   "Wait to cancel."};
            ui::draw_crash(fb, "eMMC status", "Send CMD13 once?", lines, 3, nullptr);
        } else {
            const char* lines[] = {restart};
            ui::draw_crash(fb, "eMMC status",
                           stage == 2 ? "Cancelled without a request." : "No report, card state unknown.", lines, 1,
                           nullptr);
        }
        return;
    }
    char flags[] = "flags 00000000    R1   00000000";
    char cmd[] = "cmd   00000000    raw  00000000";
    char masks[] = "mask  00000000    irq  00000000";
    namespace text = xyf_core::text;
    text::hex32(flags + 6, r->flags);
    text::hex32(flags + 23, r->response);
    text::hex32(cmd + 6, r->command);
    text::hex32(cmd + 23, r->raw);
    text::hex32(masks + 6, r->mask);
    text::hex32(masks + 23, r->irq);
    const char* lines[] = {flags, cmd, masks, restart};
    ui::draw_crash(fb, "eMMC status",
                   r->flags ? "Stopped, no reliable ready status." : "Observed a ready reply to CMD13.", lines, 4,
                   nullptr);
}
}}
#endif
