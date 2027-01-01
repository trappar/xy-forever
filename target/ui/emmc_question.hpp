#ifndef XYF_EMMC_QUESTION_HPP
#define XYF_EMMC_QUESTION_HPP
#include "link/emmc_status.hpp"
#include "ui/frame.hpp"
#include "../../native/text.hpp"
namespace xyf { namespace emmc_status {
enum Phase : uint32_t { idle, clearing, asking, down, confirmed, cancelled };
struct Question {
    Phase phase;
    bool stale;
    void key(uint32_t k, uint32_t pressed, bool injected) {
        if (injected || pressed > 1) phase = cancelled;
        else if (phase == clearing) {
            // Inputs that predate the displayed question cannot answer it. A queued press
            // still down at the end of the drain must be released before another can count.
            if (k == 7) stale = pressed != 0;
        } else if (!pressed && (k == 51 || k == 52)) {
            // PLAY and STOP may have been released before the key link even opened.
        } else if (phase == asking && k == 7 && !pressed) stale = false;
        else if (phase == asking && k == 7 && !stale) phase = down;
        else if (phase == down && k == 7 && !pressed) phase = confirmed;
        else phase = cancelled;
    }
};
static inline void draw(uint16_t* fb, uint32_t stage, const Report* r) {
    const char* restart = "Power off, then turn on holding PLAY.";
    if (!r) {
        if (!stage) {
            const char* lines[] = {"No data will be written.", "Use the buttons below the screen.",
                                   "Press button 2 to read.", "Press button 1 to cancel.", "Cancels after 2 minutes."};
            ui::draw_crash(fb, "eMMC status", "Read card status once?", lines, 5, nullptr);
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
