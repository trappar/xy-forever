#ifndef XYF_MODS_SWITCH_HPP
#define XYF_MODS_SWITCH_HPP
#include <stdint.h>
// #393: XY Forever launches without mods. Loadable mods are planned as an Open-XY feature, with XY Forever as their
// manager; until that design exists the mod code stays and its tests run, and this switch keeps it away from users.
// Off: the menu has no Mods row, page, value or Mod memory setting, no safe boot, no mod changes; the boot plan
// (xyf_converge.hpp) boots the saved base with its official content and keeps config.json's mods for later; the
// fingerprint says mods=off, so turning mods on again converges at the next power-on. #414: off also compiles mod
// building out of the image (room for the polish pass): mods_on() is a constant there, so the page, the boot plan's
// build and mods.apply (it answers unsupported) are unreachable and the builder (native/mod_*) is not linked. Other
// USB commands stay (repo tools). xyf-build --xyf-mods-check builds with mods on (check and CI), so it keeps compiling.
// The one line that turns mods back on: XYF_MODS 1 (the web app's own switch: web/src/flags.ts MODS); the module must
// fit its 512 KiB window then (the mods check reports its size).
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
