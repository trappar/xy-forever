// App entry (`./app`): what only XY Forever's own web app (web/) uses, kept beside the client because the client's
// errors and connect flow use the same values. Workspace only: the published package leaves it out (package.json
// publishConfig.exports), so it promises nothing to other apps.
export { ASK_TEXT, INSTALL_AGAIN_TEXT, SERIAL_OFF_TEXT, UNINSTALL_AGAIN_TEXT } from './trust.ts';
export { CHOOSE_TEXT, RELEASE_FILTERS } from './serial-connect.ts';
export { orMissing } from './errors.ts';
export { addCore, coreRefusal, installedCore, readCore } from './open-xy-core.ts';
export type { CoreFacts, OpenXyCore } from './open-xy-core.ts';
export { MAX_XYMOD, checkMods, enableMods, readXymod, sendMods, setMods } from './open-xy-mods.ts';
export { installedMods, letModsLoad, loaderMissing, modProblems, onAtLastStart } from './open-xy-installed.ts';
export type { InstalledMods, ModFile } from './open-xy-installed.ts';
export { OPEN_XY_ROOT } from './paths.ts';
export { findOldMods, removeOldMods } from './old-mods.ts';
export type { OldModList, OldMods } from './old-mods.ts';
