#ifndef XYF_MODS_SWITCH_HPP
#define XYF_MODS_SWITCH_HPP
#include <stdint.h>
// #393: XY Forever launches without mods. Loadable mods are planned as an Open-XY feature, with XY Forever as their
// manager; until that design exists the mod code stays and its tests run, and this switch keeps it away from users.
// Off: the menu has no Mods row, page, value or Mod memory setting, no safe boot, no mod changes; the boot plan
// (xyf_converge.hpp) boots the saved base with its official content and keeps config.json's mods for later; the
// fingerprint says mods=off, so turning mods on again converges at the next power-on. USB commands stay (repo tools).
// The one line that turns mods back on: XYF_MODS 1 (the web app's own switch: web/src/flags.ts MODS).
#ifndef XYF_MODS
#define XYF_MODS 0
#endif
namespace xyf {
#if defined(XYF_SIM)
// The simulator: --mods on|off (sim/runtime.cpp; tests of the mod code run with it on), else the build's.
static inline bool mods_on() { return ::xyf_sim::mods(XYF_MODS) != 0; }
#else
static inline bool mods_on() { return XYF_MODS != 0; }
#endif
}
#endif
