// Custom firmware and Open-XY builder ZIPs: a bare os.ldr added to the firmware library as kind `custom` (booted as it
// is: no content switch or mod build while it is the selected firmware), or an Open-XY `.zip` added as kind `open-xy`
// with its own content/ (manifest.json `content: "open-xy"`, switched automatically by the OP-XY whenever you switch
// to or from it: docs/storage/packages.md). Added under a new name, or replacing an entry added before (here or by
// `xyf dev --persist`, keeping its name, id and source), and renamed. The library keeps one Open-XY that loads mods from
// files (findOpenXy): a build of it that is added, newer or older, takes its place.
// One package transaction, as every library write (package-store.ts): staged in tmp/, checked, renamed into place.
// The rules are xyf's (clients/python/src/xy_forever/dev_entry.py, open_xy_zip.py): the same image check, size cap, library limit and
// entry files, byte for byte (test/firmware-parity.spec.ts).
import { INBOX, firmwareInboxSupported, firmwareTfw, inboxFiles } from './firmware-tfw.ts';
import { retryBusy, whenFree } from './busy.ts';
import { configGet, configWritten, sequenceReport, setStartup } from './config.ts';
import { reducedTfw, repairTfw, storedParts } from './tfw-parts.ts';
import { asideFolder, sendAside } from './aside.ts';
import type { FileSender } from './aside.ts';
import { RESEND_MS, hex, sameBytes, sha256 } from './client.ts';
import type { CallOptions, Client, TransferOptions } from './client.ts';
import { parseLdr, validateMemory } from './ldr.ts';
import type { Range } from './ldr.ts';
import { CONTENT_STATE, CONTENT_STATE_OLD, LIBRARY_ROOT, OPEN_XY_ROOT, TMP_ROOT } from './paths.ts';
import { infoValues, jobStatus, libraryBases, listPaths, makeDefault, pendingFirmware } from './library.ts';
import type { BaseEntry } from './library.ts';
import { contentStateHead, nativePackageDocument, nativePackageText } from './native-json.ts';
import { STOCK_SHA256, updatedOpenXyName } from './open-xy-zip.ts';
import type { OpenXyBundle } from './open-xy-zip.ts';
import { forgetStarts } from './open-xy-installed.ts';
import {
  SETTINGS_NEWER,
  checkMods,
  enableMods,
  keepNumbers,
  planMods,
  sendMods,
  startSettings,
} from './open-xy-mods.ts';
import type { ModPlan } from './open-xy-mods.ts';
import { packMarked, savePackChange } from './packs.ts';
import { parseFileList, parseManifest } from './package-manifest.ts';
import { libraryFolder, packageTransaction, userId, withFileSession } from './package-store.ts';
import { MAX_FIRMWARE, MAX_LIBRARY, TYPE, crc32, encodeMenuConvergeRequest, statusName } from './v1.ts';
import { isXyfError, orMissing } from './errors.ts';

/** The kind of a bare custom firmware entry added here. */
const CUSTOM_KIND = 'custom';
/** The kind and content marker of an Open-XY builder ZIP added here. */
const OPEN_XY_KIND = 'open-xy';
const OPEN_XY_CONTENT = 'open-xy';
/** The original stock OS 1.2.1 library id. */
export const STOCK_ID = 'opxy-121';
/** SHA-256 of the whole original opxy_firmware_1_2_1.tfw, whatever its file name and outer header say. */
export const STOCK_ARCHIVE_SHA256 = '23ef2b1ddd4e6aa1d7926d79f4c0b6df2583575959109d6f1293b5f92f787fbb';
/** SHA-256 of OS 1.2.1's content.sha256 with every factory file as shipped (the device's official_list_sha256). */
export const STOCK_LIST_SHA256 = '93cca07027e1f619fb00ed96475fd62b5ec0903663e4ae2c1b8c4a7e6cb548ff';
/** The largest os.ldr a tool adds to the OP-XY's library (protocol constant `max_firmware`). */
export const MAX_IMAGE = MAX_FIRMWARE;
/** Library entries (protocol constant `max_library`): a new one is refused at this many. */
export const LIBRARY_MAX = MAX_LIBRARY;
/** Where an image must start (dev_entry.ENTRY_POINT). */
export const ENTRY_POINT = 0x11a00000;
/** target/boot/cold.cpp's cold policy in the product build, as dev_entry.ALLOWED and dev_entry.PROTECTED hold it. */
export const ALLOWED: readonly Range[] = [
  [0x08000000, 0x08040000],
  [0x11800000, 0x11c00000],
  [0x80000000, 0x90000000],
];
export const PROTECTED: readonly Range[] = [
  [0x0803e0c0, 0x0803e142],
  [0x11803000, 0x11804000],
  [0x8803d000, 0x8803d02a],
  [0x88a346a6, 0x88a3481c],
  [0x88a34aec, 0x88a34d6c],
  [0x8a000000, 0x8a800000],
  [0x8ab00000, 0x8ab8c000],
  [0x8b000000, 0x8b800000],
];
/** The names `xyf dev --persist` gives its slots (dev_entry.slot_name): never a new firmware's. */
const RESERVED = ['development a', 'development b', 'development c'];
/** The one-shot `xyf dev` entry: tried once, never added. */
const DEV_ENTRY = 'xyf-dev';

/**
 * Why data is not an OP-XY firmware image, or null: what the OP-XY checks of a library image when it boots one
 * (dev_entry.check_image): an LDR stream of 32 to MAX_IMAGE bytes, every write inside the cold policy's allowed RAM and
 * outside its protected ranges, the entry ENTRY_POINT on a stored instruction. Nothing else is checked: what the
 * firmware does is the owner's choice.
 */
export function firmwareRefusal(data: Uint8Array): string | null {
  if (data.length < 32 || data.length > MAX_IMAGE)
    return `it is ${data.length.toLocaleString('en-US')} bytes: XY Forever starts one of 32 to ${MAX_IMAGE.toLocaleString('en-US')} bytes.`;
  let records;
  try {
    records = parseLdr(data);
  } catch (error) {
    return `it is not an OS image (${(error as Error).message}).`;
  }
  const entry = records.at(-1)!.target;
  if (entry !== ENTRY_POINT)
    return `it starts at 0x${entry.toString(16)}: XY Forever starts images that start at 0x${ENTRY_POINT.toString(16)}.`;
  try {
    validateMemory(records, ALLOWED, PROTECTED);
  } catch (error) {
    return `it writes where XY Forever never loads an image (${(error as Error).message}).`;
  }
  return null;
}

/** Why name cannot be a firmware's name, or null: as manifest.json holds it, 1 to 47 printable ASCII characters, no =,
 * and not a name `xyf dev --persist` gives its slots. */
export function nameRefusal(name: string): string | null {
  if (!name.trim()) return 'Give the firmware a name.';
  if (name.length > 47) return 'A name has at most 47 characters.';
  if (!/^[\x20-\x7e]+$/.test(name) || name.includes('=')) return 'A name holds plain letters, digits and signs (no =).';
  if (name !== name.trim()) return 'A name does not start or end with a space.';
  if (RESERVED.includes(name.toLowerCase())) return `${name} is kept for xyf dev --persist: choose another name.`;
  return null;
}

/** An entry added here or by `xyf dev --persist` (kind custom or open-xy, never the one-shot xyf-dev): one the website
 * can replace. */
export const replaceable = (entry: BaseEntry): boolean =>
  (entry.kind === CUSTOM_KIND || entry.kind === 'open-xy') && entry.id !== DEV_ENTRY;

/**
 * The Open-XY on the OP-XY that loads mods from files, which addOpenXyFirmware updates in place, or undefined: the
 * startup firmware when there are several, else the first. One whose record doesn't say (set up with XY Forever) counts
 * when none says so and a loader has left its status. Not a slot of `xyf dev`.
 */
export async function findOpenXy(client: Client, options: CallOptions = {}): Promise<BaseEntry | undefined> {
  return loaderEntry(client, await libraryBases(client, options), options);
}

async function loaderEntry(client: Client, bases: readonly BaseEntry[], options: CallOptions) {
  const all = bases.filter((e) => e.kind === OPEN_XY_KIND && replaceable(e) && !e.source && e.loader !== 'no');
  let found = all.filter((e) => e.loader === 'yes');
  if (!found.length && all.length) {
    const logs = await orMissing(client.listDir(`${OPEN_XY_ROOT}/logs`, options), []);
    if (logs.some(({ name }) => /^status-(audio|gui)\.json$/.test(name))) found = all;
  }
  if (found.length < 2) return found[0];
  const { base } = await configGet(client, options);
  return found.find(({ id }) => id === base) ?? found[0];
}

/** Whether replacing entry with a build that loads mods leaves the library with one such Open-XY, own being the one it has
 * now: own itself, another of several, or a slot of `xyf dev`. */
export const takesLoader = (entry: BaseEntry, own: BaseEntry | undefined): boolean =>
  !own || entry.id === own.id || entry.loader === 'yes' || entry.source !== '';

const order = (a: string, b: string): number => (a < b ? -1 : a > b ? 1 : 0);

/** files.sha256 listing every file in files in strict bytewise path order, checked against the device's list rules. */
async function fileList(files: ReadonlyMap<string, Uint8Array>): Promise<Uint8Array> {
  let list = '';
  for (const path of [...files.keys()].sort(order)) list += `${hex(await sha256(files.get(path)!))}  ${path}\n`;
  const bytes = new TextEncoder().encode(list);
  parseFileList(bytes);
  return bytes;
}

/** An entry's files: os.ldr, content/..., manifest.json (a custom one's version from its hash) and files.sha256. */
async function entryFiles(
  osLdr: Uint8Array,
  entry: {
    name: string;
    kind: string;
    content?: string;
    source: string;
    version?: string | undefined;
    machines?: string | undefined;
    loader?: string;
    interface?: string | undefined;
  },
  content: ReadonlyMap<string, Uint8Array> = new Map(),
): Promise<Map<string, Uint8Array>> {
  const digest = hex(await sha256(osLdr));
  const manifest = nativePackageDocument({
    type: 'firmware',
    name: entry.name,
    version: entry.kind === CUSTOM_KIND ? digest.slice(0, 12) : entry.version,
    kind: entry.kind,
    bytes: String(osLdr.length),
    crc32: (crc32(osLdr) >>> 0).toString(16).padStart(8, '0'),
    sha256: digest,
    content: entry.content,
    source: entry.source || undefined,
    machines: entry.machines,
    loader: entry.loader,
    interface: entry.interface,
  });
  parseManifest(manifest, 'manifest.json');
  const files = new Map<string, Uint8Array>([
    ['manifest.json', manifest],
    ['os.ldr', osLdr],
  ]);
  for (const [rel, data] of content) files.set(`content/${rel}`, data);
  files.set('files.sha256', await fileList(files));
  return files;
}

/** The entry's files: os.ldr, its manifest.json (kind custom; source kept on a replace) and files.sha256 listing both:
 * what dev_entry.entry_files writes for the same image and name. */
export const firmwareFiles = (data: Uint8Array, name: string, source = ''): Promise<Map<string, Uint8Array>> =>
  entryFiles(data, { name, kind: CUSTOM_KIND, source });

/**
 * The entry's files for an Open-XY builder ZIP: os.ldr, content/..., manifest.json (kind open-xy, content open-xy;
 * source kept on a replace; version and interface when the build says them; loader: whether it loads mods from files;
 * machines from layout.json when present) and files.sha256 listing every file. Byte for byte
 * what clients/python/src/xy_forever/open_xy_zip.py writes for the same bundle and name.
 */
export async function openXyFirmwareFiles(
  bundle: Pick<OpenXyBundle, 'osLdr' | 'content' | 'machines' | 'loader' | 'version' | 'interface'>,
  name: string,
  source = '',
): Promise<Map<string, Uint8Array>> {
  const machines = bundle.machines.length ? String(bundle.machines.length) : undefined;
  const entry = {
    name,
    kind: OPEN_XY_KIND,
    content: OPEN_XY_CONTENT,
    source,
    version: bundle.version || undefined,
    machines,
    loader: bundle.loader ? 'yes' : 'no',
    interface: bundle.interface || undefined,
  };
  return entryFiles(bundle.osLdr, entry, bundle.content);
}

/** Every library folder's id and its manifest's name, '' without one: assembled mod sets included. */
async function libraryNames(client: Client, options: CallOptions): Promise<Map<string, string>> {
  const names = new Map<string, string>();
  for (const { name: id, kind } of (await libraryFolder(client, options)) ?? []) {
    if (kind !== 'folder') continue;
    const name = await client
      .readFile(`${LIBRARY_ROOT}/${id}/manifest.json`, options)
      .then((record) => infoValues(record)['name'] ?? '')
      .catch((error: unknown) => {
        if (isXyfError(error, 'not_found') || !isXyfError(error)) return ''; // no manifest, or one that is not one
        throw error;
      });
    names.set(id, name);
  }
  return names;
}

/**
 * The library's entry folders, once name is checked: refused when it is not a firmware's name, or another entry (but
 * the one with id self) has it, case aside: every entry's manifest name, assembled mod sets included, as xyf dev
 * --persist checks its slot's (dev_persist.spare).
 */
async function freeName(client: Client, name: string, self: string, options: CallOptions) {
  const instead = self ? 'choose another name' : 'replace it, or choose another name';
  const refused = nameRefusal(name);
  if (refused) throw new Error(refused);
  const library = await libraryNames(client, options);
  for (const [id, taken] of library)
    if (id !== self && taken.toLowerCase() === name.toLowerCase())
      throw new Error(`Your OP-XY has a firmware named ${taken} already: ${instead}.`);
  const names = [...library.keys()];
  for (const pending of await pendingFirmware(client, options)) {
    if (pending.name.toLowerCase() === name.toLowerCase()) throw new Error(`${pending.name} is queued already.`);
    if (!names.includes(pending.id)) names.push(pending.id);
  }
  return names;
}

/** manifest.json with its name changed, every other field as it was (in its order); checked as the device reads it. */
export function renamedManifest(manifest: Uint8Array, name: string): Uint8Array {
  const record = JSON.parse(new TextDecoder().decode(manifest)) as Record<string, unknown>;
  record['name'] = name;
  const data = new TextEncoder().encode(`${JSON.stringify(record)}\n`);
  nativePackageText(data);
  parseManifest(data, 'manifest.json');
  return data;
}

/** files.sha256 with path's line given digest (64 lowercase hex), every other line as it was: sorted by path, each
 * `<hex>  <path>` and LF. A list without path is refused. */
export function relisted(list: Uint8Array, path: string, digest: string): Uint8Array {
  const lines = listPaths(list);
  if (!lines.some(([, p]) => p === path)) throw new Error(`files.sha256 does not list ${path}`);
  return new TextEncoder().encode(lines.map(([sha, p]) => `${p === path ? digest : sha}  ${p}\n`).join(''));
}

/**
 * Renames a firmware added here or by `xyf dev --persist` (replaceable): its manifest.json's name, and files.sha256's
 * line for it, published together by one package transaction (the entry's other files copied on the device, then one
 * rename into place). Refused, before anything is written, for a name a firmware cannot have or another one has, or an
 * entry that is not one added before.
 */
export async function renameFirmware(
  client: Client,
  id: string,
  name: string,
  options: CallOptions = {},
): Promise<void> {
  const entry = (await libraryBases(client, options)).find((e) => e.id === id);
  if (!entry || !replaceable(entry)) throw new Error('Only a firmware added before can be renamed.');
  if (entry.name === name) return;
  await freeName(client, name, id, options);
  const root = `${LIBRARY_ROOT}/${id}`;
  const manifest = renamedManifest(await client.readFile(`${root}/manifest.json`, options), name);
  const list = relisted(
    await client.readFile(`${root}/files.sha256`, options),
    'manifest.json',
    hex(await sha256(manifest)),
  );
  // The entry's other files copied on the device first (file.copy waits while a package session is open), beside the
  // session's scratch folders so that its sweep leaves them (the OP-XY's own removes a tmp/rename-* cut short, and ends
  // when the folder is made: usb_menu_job_slot.cpp sweep_yield); then, in the session, the two records and one rename.
  const staged = `${TMP_ROOT}/rename-${hex(crypto.getRandomValues(new Uint8Array(8)))}`;
  try {
    await client.makeDir(staged, options);
    for (const file of await client.listDir(root, options))
      if (file.name !== 'manifest.json' && file.name !== 'files.sha256')
        await client.copyTree(`${root}/${file.name}`, `${staged}/${file.name}`, options);
    await packageTransaction(client, options, async (session) => {
      for (const [path, data] of [
        ['files.sha256', list],
        ['manifest.json', manifest],
      ] as const)
        await session.write(`${staged}/${path}`, data);
      await session.swap(staged, root);
    });
  } catch (error) {
    await withFileSession(client, options, (session) => session.erase(staged)).catch(() => {});
    throw error;
  }
}

export type FirmwareTarget = { name: string } | { replace: string };
export interface AddedFirmware {
  id: string;
  name: string;
  replaced: boolean;
}
export interface AddedOpenXyFirmware extends AddedFirmware {
  /** True when replacing the active firmware re-installed its content automatically. */
  switched: boolean;
  /** A loader build's mods are turned on, but those that stay off (addOpenXyFirmware). */
  mods?: 'on';
  /** The mod settings were a newer Open-XY's: kept in this file, and started afresh with the same mods on or off. */
  settingsKept?: string;
}
export type FirmwareStage =
  | { kind: 'restore-official'; fraction: number | null }
  | { kind: 'mods'; done: number; total: number }
  | { kind: 'upload'; done: number; total: number }
  | { kind: 'install-content'; fraction: number | null };

export interface AddFirmwareOptions extends TransferOptions {
  sender?: FileSender | undefined;
  onStage?: ((stage: FirmwareStage) => void) | undefined;
}
export interface AddOpenXyOptions extends AddFirmwareOptions {
  /** Mods of the build to turn on although the OP-XY's owner turned them off: those just chosen on a page. */
  turnOn?: Iterable<string> | undefined;
}

/** Refuses before upload when a bundle's content/ file would replace an official stock file (other than op1_factory.json). */
async function checkOfficialContent(
  client: Client,
  content: ReadonlyMap<string, Uint8Array>,
  options: CallOptions,
): Promise<void> {
  const list = await orMissing(client.readFile(`${LIBRARY_ROOT}/${STOCK_ID}/content.sha256`, options), null);
  if (!list) return;
  const official = new Set(listPaths(list).map(([, path]) => path));
  for (const rel of content.keys()) {
    if (rel !== 'op1_factory.json' && official.has(rel))
      throw new Error(`Cannot add Open-XY build: content/${rel} would replace an official OS file.`);
  }
}

interface SwitchPlan {
  /** The official firmware whose content goes on first. */
  restoreBefore: string | null;
  /** The firmware whose content was in place. */
  installed: boolean;
}

/**
 * When replacing an entry whose content is currently installed on the OP-XY, overwriting firmware/<id>/ alone would
 * leave stale files in /yaffs2/content/ (content-state.json still names <id>). Plan to switch back to official content
 * first, publish the replacement, then switch back to <id>. A switch that was cut (an earlier replace of it, perhaps) is
 * repaired the same way.
 */
async function activeSwitchPlan(
  client: Client,
  id: string,
  bases: readonly BaseEntry[],
  options: CallOptions,
): Promise<SwitchPlan> {
  const record = await orMissing(client.readFile(CONTENT_STATE, options), null);
  const head = record && contentStateHead(record);
  if (record && !head) throw new Error('Content needs repair on your OP-XY: repair it before replacing a firmware.');
  const cut = head
    ? head['state'] === 'switching'
    : (await orMissing(client.readFile(CONTENT_STATE_OLD, options), null)) !== null;
  const installed = head?.['state'] === 'installed' && head['entry'] === id;
  let restoreBefore: string | null = null;
  if (installed || cut) {
    const official =
      bases.find((e) => !e.pending && e.id === STOCK_ID) ?? bases.find((e) => !e.pending && e.kind === 'official');
    if (!official) throw new Error('Switch to another firmware before replacing this one.');
    restoreBefore = official.id;
  }
  return { restoreBefore, installed };
}

/** Uploads and atomically publishes a firmware entry's files (os.ldr via sender when available, else serial). */
async function publishEntry(
  client: Client,
  id: string,
  files: ReadonlyMap<string, Uint8Array>,
  osLdr: Uint8Array,
  { sender, onProgress, onStage, reportAllBytes, ...call }: AddFirmwareOptions & { reportAllBytes: boolean },
): Promise<void> {
  const totalBytes = reportAllBytes ? [...files.values()].reduce((sum, bytes) => sum + bytes.length, 0) : osLdr.length;
  const sentByFile = new Map<string, number>();
  const report = (path: string, done: number): void => {
    if (!reportAllBytes && path !== 'os.ldr') return;
    sentByFile.set(path, done);
    const sum = reportAllBytes ? [...sentByFile.values()].reduce((a, b) => a + b, 0) : done;
    onProgress?.(sum, totalBytes);
    onStage?.({ kind: 'upload', done: sum, total: totalBytes });
  };
  const aside = sender && asideFolder();
  const moved =
    aside &&
    (await sendAside(client, sender, `${aside}/os.ldr`, osLdr, {
      ...call,
      onProgress: (done) => report('os.ldr', done),
    }))
      ? new Map([['os.ldr', `${aside}/os.ldr`]])
      : undefined;
  if (moved) report('os.ldr', osLdr.length);
  else sentByFile.delete('os.ldr');
  await packageTransaction(client, call, async (session) => {
    if (session.recovered) throw new Error('Your OP-XY just finished an earlier update that was cut short. Try again.');
    await session.publish(`${LIBRARY_ROOT}/${id}`, files, moved, (path, done) => report(path, done));
    if (aside) await client.removeDir(aside, call).catch(() => {}); // after a failure the OP-XY removes it
  });
}

/** What differs between the kinds of entry addEntry adds. */
interface EntrySource {
  readonly files: (name: string, source: string) => Promise<ReadonlyMap<string, Uint8Array>>;
  /** A refusal of its own, before anything is written. */
  readonly check?: (call: CallOptions) => Promise<void>;
  /** What goes on the OP-XY before the entry, after every refusal. */
  readonly first?: (call: CallOptions) => Promise<void>;
  /** Progress counts every file's bytes, not the os.ldr's alone. */
  readonly reportAllBytes: boolean;
  /** An Open-XY build, whose version is shown after the name. */
  readonly openXy?: boolean;
  /** It loads mods from files: it takes the place of the one in the library that does. */
  readonly loader?: boolean;
}

/** addFirmware and addOpenXyFirmware: every refusal comes before the first write. */
async function addEntry(
  client: Client,
  osLdr: Uint8Array,
  target: FirmwareTarget,
  { sender, onProgress, onStage, ...call }: AddFirmwareOptions,
  { files: filesOf, check, first, reportAllBytes, openXy = false, loader = false }: EntrySource,
): Promise<AddedOpenXyFirmware> {
  const why = firmwareRefusal(osLdr);
  if (why) throw new Error(`Not an OP-XY firmware: ${why}`);
  let id: string,
    name: string,
    source = '';
  let plan: SwitchPlan = { restoreBefore: null, installed: false };
  const bases = loader || 'replace' in target ? await libraryBases(client, call) : [];
  let entry = 'replace' in target ? bases.find((e) => e.id === target.replace) : undefined;
  if ('replace' in target && (!entry || !replaceable(entry)))
    throw new Error('Only a firmware added before can be replaced.');
  if (loader) {
    const own = await loaderEntry(client, bases, call);
    if (entry && !takesLoader(entry, own))
      throw new Error(`Your OP-XY has an Open-XY that loads mods already, ${own!.name}: replace that one.`);
    entry ??= own;
  }
  if ('replace' in target || entry) {
    ({ id, name, source } = entry!);
    if (openXy) {
      const others = await libraryNames(client, call);
      others.delete(id);
      name = updatedOpenXyName(name, others.values());
    }
    await check?.(call);
    plan = await activeSwitchPlan(client, id, bases, call);
  } else {
    name = target.name;
    const folders = await freeName(client, name, '', call);
    if (folders.length >= LIBRARY_MAX)
      throw new Error(
        `Your OP-XY has ${LIBRARY_MAX} firmwares, as many as it holds: delete one on its Firmware page, or replace one.`,
      );
    await check?.(call);
    id = userId(name, folders);
  }
  const files = await filesOf(name, source);
  const saved = entry && (await configGet(client, call));
  // none saved: what is in place is what starts
  const startup = saved?.base || (plan.installed ? id : '');
  await first?.(call);
  // the next start would delete the new one
  if (saved && packMarked({ id, source: '' }, saved.packs))
    await savePackChange(client, { id, source: '', where: 'retained' }, 'keep', [], call);
  const switchTo = (kind: 'restore-official' | 'install-content', entry: string) => {
    onStage?.({ kind, fraction: null });
    return makeDefault(client, entry, {
      onProgress: (s) => onStage?.({ kind, fraction: s.total ? s.done / s.total : null }),
    });
  };
  if (plan.restoreBefore) {
    await switchTo('restore-official', plan.restoreBefore);
    // It is the startup firmware now. The choice goes back at once, so that a cut from here on doesn't lose it; one that
    // can't be chosen any more (marked for deletion, or gone) doesn't.
    if (startup && startup !== plan.restoreBefore)
      await setStartup(client, startup, call).catch((error: unknown) => {
        if (!isXyfError(error, 'state', 'not_found')) throw error;
      });
  }
  // Both choices (the startup firmware, no delete mark) are stored before the upload, which would hold their write back.
  if (saved && (await configWritten(client, call))?.write !== 'saved')
    throw new Error(
      "Your OP-XY couldn't save its startup firmware, so nothing was replaced. Restart it, then try again.",
    );
  await publishEntry(client, id, files, osLdr, { sender, onProgress, onStage, reportAllBytes, ...call });
  // Otherwise it gets its content when it next starts, as a pick saves it
  const switched = !!plan.restoreBefore && startup === id && (await switchTo('install-content', id)).switched;
  return { id, name, replaced: !!entry, switched };
}

/**
 * Adds data (an os.ldr) to the library: under a new name, or replacing an entry added before (`replace`: its id; its
 * name and source kept). Refused, before anything is written, for an image that is not one, a name already in the
 * library (case aside: every entry's manifest name, as dev_persist.spare checks) or kept for xyf, a full library, or a
 * replace of an entry that is not replaceable. When replacing an entry whose own content is currently installed,
 * restores official content first and re-selects the entry afterward so no stale files stay in /yaffs2/content/. The
 * startup firmware stays the one chosen.
 * onProgress: the os.ldr's bytes sent. sender: the os.ldr goes that way (MTP), checked by hash, then moved into the
 * package; serial when it fails.
 */
export async function addFirmware(
  client: Client,
  data: Uint8Array,
  target: FirmwareTarget,
  options: AddFirmwareOptions = {},
): Promise<AddedFirmware> {
  // `switched` is left out: the website tells an Open-XY build's result by it.
  const { id, name, replaced } = await addEntry(client, data, target, options, {
    files: (name, source) => firmwareFiles(data, name, source),
    reportAllBytes: false,
  });
  return { id, name, replaced };
}

/**
 * Adds a checked Open-XY builder ZIP (parseOpenXyZip) to the library with its own content/: under a new name, or
 * replacing an entry added before (`replace`: its id; its source kept, and its name, but for updatedOpenXyName). A loader
 * build always updates the loader build that is there (findOpenXy), newer or older, and `name` is only for the first one;
 * `replaced` says which it was. The startup firmware stays the one chosen. When replacing an entry whose content is
 * currently installed, restores official content first, publishes the new package, and, when it is the startup firmware,
 * switches back to it so its new content is immediately in place; any other entry gets its content when it next starts.
 *
 * A loader build's mod packages go to /yaffs2/open-xy/ before the entry. Once it is in place, what would keep its mods off
 * goes (crash records, mods skipped after a crash, settings only a newer Open-XY reads), and its mods are turned on last.
 * A mod that is on the OP-XY and off there gets its new file and stays off, unless `turnOn` names it.
 * After a cut anywhere the OP-XY starts, and the same call again finishes it.
 */
export async function addOpenXyFirmware(
  client: Client,
  bundle: OpenXyBundle,
  target: FirmwareTarget,
  { turnOn = [], ...options }: AddOpenXyOptions = {},
): Promise<AddedOpenXyFirmware> {
  let plan: ModPlan = { on: new Set(), first: new Map(), last: new Map() };
  const send = async (mods: ModPlan['first'], call: CallOptions): Promise<void> => {
    if (mods.size)
      await sendMods(client, mods, {
        ...call,
        onProgress: (done, total) => options.onStage?.({ kind: 'mods', done, total }),
      });
  };
  const added = await addEntry(client, bundle.osLdr, target, options, {
    files: (name, source) => openXyFirmwareFiles(bundle, name, source),
    check: async (call) => {
      await checkOfficialContent(client, bundle.content, call);
      if (!bundle.loader) return;
      plan = await planMods(client, bundle.mods, turnOn, call);
      await checkMods(client, plan.on, { ...call, offers: bundle.interface });
    },
    first: (call) => send(plan.first, call),
    reportAllBytes: true,
    openXy: true,
    loader: bundle.loader,
  });
  if (!bundle.loader) return added;
  const { signal, timeoutMs } = options;
  const call = { signal, timeoutMs };
  const room = { ...call, offers: bundle.interface };
  await keepNumbers(client, bundle.numbers, call, true);
  await forgetStarts(client, bundle.interface, call);
  const kept = await startSettings(client, plan.on, room);
  await enableMods(client, plan.on, room);
  await send(plan.last, call);
  return { ...added, mods: 'on', ...(kept && { settingsKept: SETTINGS_NEWER }) };
}

/** Whether the library's OP-XY 1.2.1 still holds the original OS and content list, hashed on the OP-XY. */
async function stockIntact(client: Client, options: CallOptions): Promise<boolean> {
  for (const [file, size, expected] of [
    ['os.ldr', MAX_IMAGE, STOCK_SHA256],
    ['content.sha256', 1 << 20, STOCK_LIST_SHA256],
  ] as const) {
    const stored = await orMissing(client.fileSha256(`${LIBRARY_ROOT}/${STOCK_ID}/${file}`, size, options), null);
    if (!stored || hex(stored) !== expected) return false;
  }
  return true;
}

/** job.status's code of an import whose file is wrong (target/boot/mods_save.ipp unusable). */
const UNUSABLE: ReadonlySet<string> = new Set(['image', 'crc', 'sha', 'refused', 'bad_request']);

/** Unpacks a queued firmware at the menu, as the next start would (protocol 1.54). Not ready: it
 * stays queued, and reason is the OP-XY's when it tried and stopped; queued is false when the file can never be
 * imported. The OP-XY sets it aside then (NAME.tfw.failed), but not the startup firmware's own: remove names the file to
 * delete before another is added. The first one saves the factory files before it (about 20 s).
 * onProgress: 0-1 of the whole, null while unknown. */
export async function importQueuedFirmware(
  client: Client,
  id: string,
  options: CallOptions & { onProgress?: ((fraction: number | null) => void) | undefined } = {},
): Promise<{ readonly ready: boolean; readonly queued: boolean; readonly reason: string; readonly remove?: string }> {
  const { onProgress, ...call } = options;
  const { proto } = client.info;
  if (!proto.startsWith('1.') || Number(proto.slice(2)) < 54) return { ready: false, queued: true, reason: '' };
  onProgress?.(null);
  const fields = { version: 1, mode: 4, id };
  const body = encodeMenuConvergeRequest({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
  const request = { ...fields, sha256: await sha256(body) };
  const start = (timeoutMs = call.timeoutMs): Promise<unknown> =>
    whenFree(client, () => client.call('menu.converge', request, { ...call, timeoutMs }), call);
  try {
    await start(RESEND_MS).catch(async (error: unknown) => {
      if (!isXyfError(error, 'timeout')) throw error;
      // the question or its answer was lost: started again only if the OP-XY has not begun
      if ((await sequenceReport(client, call)).state === 'running') return;
      const left = await retryBusy(client, () => pendingFirmware(client, call), call);
      if (left.some((e) => e.id === id)) await start();
    });
  } catch (error) {
    if (isXyfError(error) && error.status !== null) return { ready: false, queued: true, reason: '' };
    throw error;
  }
  for (;;) {
    await client.pause(250, call.signal);
    try {
      const { state, reason, job } = await sequenceReport(client, call);
      if (state === 'idle') return { ready: true, queued: false, reason: '' };
      if (state !== 'running') {
        const why = reason || 'It did not finish.';
        // the import's own job: a startup choice's save may have run since
        const failed = job ? await jobStatus(client, job, call).catch(() => null) : null;
        if (!failed || !UNUSABLE.has(statusName(failed.code))) return { ready: false, queued: true, reason: why };
        const left = await retryBusy(client, () => pendingFirmware(client, call), call);
        const file = left.find((e) => e.id === id)?.source;
        return { ready: false, queued: false, reason: why, ...(file === undefined ? {} : { remove: file }) };
      }
      const { done, total, planStep, planSteps } = await jobStatus(client, 0, call);
      onProgress?.(total && planStep ? (planStep - 1 + done / total) / planSteps : null);
    } catch (error) {
      if (!isXyfError(error, 'busy') && !isXyfError(error, 'not_found')) throw error;
    }
  }
}

/** Sends an OP-XY firmware .tfw, leaving the startup pick alone; importQueuedFirmware then unpacks it, or the next
 * start does. An installed or queued version is returned without writing, except that the original 1.2.1 .tfw is sent again when the OP-XY's 1.2.1 is
 * damaged or changed: the next start replaces it. For an installed one with missing or damaged stored files, what brings
 * them back is sent (`repair`): the next start does it. Call setStartup with the returned id to pick it for that start. */
export async function addFirmwareTfw(
  client: Client,
  data: Uint8Array,
  options: TransferOptions & { sender?: FileSender | undefined } = {},
) {
  const entry = firmwareTfw(data);
  if (!entry) throw new Error('Choose an OP-XY firmware .tfw file. Add sound packs on the Content page.');
  if (!firmwareInboxSupported(client)) throw new Error('Update XY Forever to add firmware .tfw files.');
  const { sender, ...transfer } = options;
  const { onProgress: _progress, onCheck: _check, ...call } = transfer;
  const bases = await libraryBases(client, call);
  const existing = bases.find((e) => e.id === entry.id);
  // OP-XY 1.2.1 can't be deleted where it is kept for recovery, so its original .tfw replaces it instead.
  const replaces =
    existing?.id === STOCK_ID &&
    !existing.pending &&
    client.info.hello.answers(TYPE['boot.recovery']) &&
    hex(await sha256(data)) === STOCK_ARCHIVE_SHA256 &&
    (existing.kind !== 'official' || !(await stockIntact(client, call)));
  let mended: Uint8Array | null = null; // what brings back its missing or damaged stored files
  if (existing && existing.kind === 'official' && !existing.pending && !replaces) {
    transfer.onCheck?.();
    mended = await repairTfw(client, data, call);
    if (mended && existing.id === STOCK_ID) mended = data; // 1.2.1's import checks every file of it
  }
  const repair = replaces || !!mended;
  if (existing && !repair) {
    if (existing.kind !== 'official') throw new Error(`${entry.id} is in use. Remove it before adding ${entry.name}.`);
    if (!existing.pending) return { ...entry, outcome: 'installed' as const };
    transfer.onCheck?.();
    const path = `${INBOX}/${existing.source}`;
    const size = (await inboxFiles(client, call)).find((f) => f.name === existing.source)?.size ?? 0;
    const parts = await storedParts(client, path, size, data, call);
    const [stored, expected] = await Promise.all([
      client.fileSha256(path, parts?.length ?? data.length, call),
      sha256(parts ?? data),
    ]);
    if (!sameBytes(stored, expected))
      throw new Error(
        `A different file is queued for ${entry.name}. To replace it, remove ${existing.source} from system/xy-forever/inbox in Files, then add this file again.`,
      );
    if (parts) {
      // Sent again when this OP-XY needs other parts by now.
      const now = (await reducedTfw(client, data, call)) ?? data;
      if (!sameBytes(await sha256(now), expected)) await sendFirmwareFile(client, path, now, transfer, sender);
    }
    return { ...entry, outcome: 'pending' as const };
  }
  if (!repair && bases.length >= LIBRARY_MAX) throw new Error('The firmware library is full. Delete a firmware first.');
  const file = `${entry.id}.tfw`;
  const queued = (await inboxFiles(client, call)).find((f) => f.name.toLowerCase() === file);
  const path = `${INBOX}/${file}`;
  const sent = mended ?? (repair ? data : ((await reducedTfw(client, data, call)) ?? data));
  if (
    repair &&
    queued &&
    sameBytes(await client.fileSha256(`${INBOX}/${queued.name}`, data.length, call), await sha256(sent))
  )
    return { ...entry, outcome: 'pending' as const };
  if (queued)
    throw new Error(`${file} is in use. Move it out of system/xy-forever/inbox in Files before adding ${entry.name}.`);
  await sendFirmwareFile(client, path, sent, transfer, sender);
  return { ...entry, outcome: mended ? ('repair' as const) : ('queued' as const) };
}

/** Publish a verified upload in a package session, so catalog refresh only sees the complete file. */
export async function sendFirmwareFile(
  client: Client,
  path: string,
  data: Uint8Array,
  transfer: TransferOptions,
  sender?: FileSender,
) {
  const { onProgress: _progress, onCheck: _check, ...call } = transfer;
  // MTP writes directly, so keep the upload out of the inbox scan until read-back succeeds.
  const folder = asideFolder();
  const aside = `${folder}/upload.tfw`;
  const moved = sender && (await sendAside(client, sender, aside, data, transfer));
  // Closing a package session refreshes the device catalog. The new id is selectable as soon as this returns.
  await withFileSession(client, call, async (session) => {
    if (moved) {
      await session.mkdir(path.slice(0, path.lastIndexOf('/')));
      await client.renamePath(aside, path, call);
    } else await client.writeFile(path, data, transfer);
    if (sender) await client.removeDir(folder, call).catch(() => {}); // after a failure the OP-XY removes it
  });
}
