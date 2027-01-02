// Public entry (browser and Node): connecting (Web Serial), the call layer, typed errors, files, firmware, Open-XY's
// mods, packs, settings, free space, the device's jobs, and the generated protocol module. Node's TCP transport: the
// `./node` entry.
// Developer commands and the raw link: the `./dev` entry (unstable). Test-only commands exist in none (src/v1.ts leaves them out). Only what another
// app needs is here; strings and values only XY Forever's own web app uses: `./app` (workspace only, unpublished).
export { Client, OLDEST_PROTOCOL, RESEND_MS, UPDATE_COMMANDS, hex, sha256 } from './client.ts';
export { fileReason } from './file-reason.ts';
export { PROTECTED_NAMES, WRITE_ROOTS, inWriteArea } from './write-area.ts';
export { SCREEN, decodeScreen } from './screen.ts';
export type { Trust } from './trust.ts';
export { MAX_FOLDERS, depthRefusal, foldersOf } from './depth.ts';
export type {
  CallOptions,
  ConnectOptions,
  DeviceInfo,
  DirEntry,
  EntryKind,
  InstallProgress,
  ProductCommand,
  ReplyOf,
  RequestOf,
  Staged,
  TransferOptions,
} from './client.ts';
export { XyfError, isXyfError } from './errors.ts';
export {
  JOB_ERRORS,
  JOB_PHASES,
  JobError,
  LIBRARY_ROOT,
  TMP_ROOT,
  jobFolder,
  jobStatus,
  firmwareName,
  libraryBases,
} from './library.ts';
export type { BaseEntry, JobPhase, JobStatus } from './library.ts';
export { contentStateHead, nativeRecord, parseRecord } from './native-json.ts';
export { packInputs, readModsConfig } from './mods-config.ts';
export type { PackInputs } from './mods-config.ts';
export type { FileSender } from './aside.ts';
export { CONTENT_STATE, CONTENT_STATE_OLD, XYF_ROOT } from './paths.ts';
export {
  STOCK_ID,
  addFirmware,
  addFirmwareTfw,
  addOpenXyFirmware,
  findOpenXy,
  firmwareRefusal,
  importQueuedFirmware,
  nameRefusal,
  openXyFirmwareFiles,
  renameFirmware,
  replaceable,
} from './firmware.ts';
export type {
  AddFirmwareOptions,
  AddOpenXyOptions,
  AddedFirmware,
  AddedOpenXyFirmware,
  FirmwareStage,
  FirmwareTarget,
} from './firmware.ts';
export { firmwareInboxSupported, firmwareTfw } from './firmware-tfw.ts';
export {
  RestoreUnavailable,
  backupStockOs,
  checkRecovery,
  previewRestore,
  readStockOs,
  recoverySupported,
  supplyRecovery,
} from './recovery.ts';
export type { RecoveryStatus, RestoreChoice } from './recovery.ts';
export { STOCK_SHA256, defaultOpenXyName, isZipData, parseOpenXyZip, updatedOpenXyName } from './open-xy-zip.ts';
export type { OpenXyBundle } from './open-xy-zip.ts';
export { checkMods, readXymod, removeMods, sendMods, setMods, switchMods, updateMods } from './open-xy-mods.ts';
export type { ModSettings, SendModsOptions, UpdateModsOptions } from './open-xy-mods.ts';
export { installedMods, letModsLoad, modProblems } from './open-xy-installed.ts';
export type { InstalledMods, ModFile, ModsHeld } from './open-xy-installed.ts';
export { startFirmware } from './start.ts';
export {
  TFW_HEAD,
  changedInputs,
  CONTENT_DLC,
  foundPackBytes,
  listPacks,
  packMarked,
  packNameRefusal,
  packOn,
  packRefusal,
  packsFullText,
  readPacks,
  savePackChange,
  savePackChanges,
  sendPack,
  sentPack,
} from './packs.ts';
export type { ContentPack, PackChange, PackList, PackWhere, SentPack } from './packs.ts';
export {
  CONFIG_FLAGS,
  configGet,
  configSend,
  configSet,
  longPackLists,
  modSwitchesSupported,
  sequenceReport,
  setStartup,
} from './config.ts';
export type { InputsRequest, SavedInputs } from './config.ts';
export { SERIAL_OFF_VALUE, SETTINGS, settingsGet, settingsSet } from './settings.ts';
export { batterySupported, readBattery } from './battery.ts';
export type { Battery } from './battery.ts';
export {
  TUTORIAL_STEP,
  beginTutorial,
  endTutorial,
  followTutorial,
  lookTutorial,
  tutorialSupported,
} from './tutorial.ts';
export type { Tutorial, TutorialChange, TutorialControl, TutorialLine, TutorialStep } from './tutorial.ts';
export { freeSpace } from './space.ts';
export type { StorageName } from './space.ts';
export type { DeviceSettings, SettingName, SettingSpec, SettingValue } from './settings.ts';
export type { ErrorCode } from './errors.ts';
export type { Opener, Transport, TransportSink } from './transport.ts';
export { WebSerialTransport, grantedPorts, requestPort, webSerial, webSerialOpener } from './webserial.ts';
export { connectWebSerial } from './serial-connect.ts';
export type { SerialConnectOptions } from './serial-connect.ts';
export type { SerialLike, SerialPortLike } from './webserial.ts';
export { STATUS, TYPE, USB_FILTERS, VERSION, crc32, statusName } from './v1.ts';
export type { CommandName, LogEvent, StatusName } from './v1.ts';
export * as protocol from './v1.ts';
