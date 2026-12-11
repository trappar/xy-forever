// #393: XY Forever launches without mods; loadable mods are planned as an Open-XY feature, with XY Forever as their
// manager. With mods off the app has no Mods page or link and an install ends on Manage's Device page (the device's
// own switch: target/xyf_mods_switch.hpp XYF_MODS). The one line that turns mods back on: MODS = true. No imports:
// Node reads it too (routing.ts, staticPaths in vite.config.ts).
const MODS = false;

/** Mods are on: the switch, or (the Mods page's own tests) globalThis.xyfMods set before the app loads. */
export const modsOn = (): boolean => MODS || (globalThis as { xyfMods?: unknown }).xyfMods === true;
