// App entry (`./app`): what only XY Forever's own web app (web/) uses, kept beside the client because the client's
// errors and connect flow use the same values. Workspace only: the published package leaves it out (package.json
// publishConfig.exports), so it promises nothing to other apps.
export { ASK_TEXT, INSTALL_AGAIN_TEXT, SERIAL_OFF_TEXT, UNINSTALL_AGAIN_TEXT } from './trust.ts';
export { CHOOSE_TEXT, RELEASE_FILTERS } from './serial-connect.ts';
export { orMissing } from './errors.ts';
export { FOUND_SCHEMA } from './native-json.ts';
