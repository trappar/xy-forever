#ifndef XYF_SCREEN_HPP
#define XYF_SCREEN_HPP
#include <stdint.h>
// which screen B's menu draws (key_ui draw_screen; the simulator's frame log, host/sim/key_ui.cpp, from the same
// facts). held: no frame at all, the screen stays as it is: a boot plan that is still being worked out (its progress
// screen shows only once the plan is known and has work worth showing: mods_io progress_shown; the start's picture stays
// from power-on until then), and the menu leaving
// for a boot (from then on only the starting screen is drawn, and none after a progress screen). So a boot goes from
// home, or from its progress screen, straight to the OS. And kept: Home as the version before left it on the display, until
// this one knows its values.
// Pure and header-only: static functions (an inline, weak function is a register call on Blackfin).
namespace xyf { namespace screen {
enum Kind : uint32_t {
    held = 0,
    menu,
    starting,
    crash,
    ask,
    uninstall,
    saver,
    fault,
    progress,
    checking,
    waiting,
    tutorial
};
static const char* const names[] = {"held",  "menu",  "starting", "crash",    "ask",     "uninstall",
                                    "saver", "fault", "progress", "checking", "waiting", "tutorial"};
struct Facts {
    bool crash, starting, leaving;       // the crash screen; the starting screen; the menu left for a boot
    bool checking;                       // before the menu: a start waits on a long storage check
    bool ask, uninstall, saver, fault;   // the trust question; the uninstall; the screen saver; "can't start"
    bool waiting;                        // a first start waits for the install page to connect
    bool converging, progress;           // a plan runs; its progress screen shows
    bool kept;                           // after a start without a restart
    bool tutorial;                       // over the menu's pages (tutorial.hpp): anything above covers it
};
static inline Kind kind(const Facts& f) {
    if (f.crash) return crash;
    if (f.starting) return starting;
    if (f.checking) return checking;
    if (f.leaving) return held;
    if (f.ask) return ask;
    if (f.uninstall) return uninstall;
    if (f.saver) return saver;
    if (f.fault) return fault;
    if (f.waiting) return waiting;
    if (f.converging) return f.progress ? progress : held;
    return f.tutorial ? tutorial : f.kept ? held : menu;
}
}}
#endif
