// The mods on the OP-XY as its files say, for the website's Mods page: each .xymod in open-xy/modules/ by its header and
// manifest (about 1 to 2 KB of it, never the whole package), settings.json, and why a mod did not load at Open-XY's
// last start (logs/status-audio.json and logs/status-gui.json). Reads only, but for letModsLoad and forgetStarts; Open-XY owns
// the formats (its docs/loadable-standard.md, docs/loadable.md for the reasons).
import type { CallOptions, Client } from './client.ts';
import { configGet, modSwitchesSupported } from './config.ts';
import { isXyfError, orMissing } from './errors.ts';
import {
  FORMAT,
  HEADER,
  MAX_MANIFEST,
  MODULES,
  isObject,
  jsonObject,
  manifestId,
  readSettings,
  readStored,
} from './open-xy-mods.ts';
import type { Json, ModSettings } from './open-xy-mods.ts';
import type { BaseEntry } from './library.ts';
import { OPEN_XY_ROOT } from './paths.ts';

/** One .xymod file. */
export interface ModFile {
  /** The file's name without .xymod: the mod's ID in settings.json. */
  readonly id: string;
  readonly name: string;
  /** The manifest's kind (synth, drum, sample, effect, player, extension); '' when it can't be read. */
  readonly kind: string;
  /** '' for none. */
  readonly version: string;
  /** @internal The Open-XY interface it needs, "0.6"; '' when it can't be read. */
  readonly needs: string;
  /** Its header's CRC-32 in 8 hex digits, to tell two files of one version apart; '' when it can't be read. */
  readonly crc32: string;
  /** What is wrong with the file itself, in plain words, or null. */
  readonly problem: string | null;
  /** The file's bytes. */
  readonly size: number;
  /** What it is, in the manifest's words on one line, cut when far too long; '' for none. */
  readonly description: string;
  /** How to use it (the manifest's how_to); '' for none, or one Open-XY's standard doesn't allow. */
  readonly guide: string;
}

interface StatusRow {
  readonly state: string;
  readonly reason: number;
  readonly why: string;
  /** Eight zeros when the loader never read the file's header. */
  readonly crc32: string;
}
/** What one processor wrote at Open-XY's last start. */
export interface ModStatus {
  /** The interface that Open-XY offers, "0.6". */
  readonly offers: string;
  readonly rows: ReadonlyMap<string, StatusRow>;
}

/** The mods on the OP-XY (installedMods); modProblems says why one of them did not load. */
export interface InstalledMods {
  /** One for each .xymod file, in the OP-XY's order. */
  readonly files: readonly ModFile[];
  /** With the switches in waiting made, and those in deleting as they are once they are kept. */
  readonly settings: ModSettings;
  /** The mods the OP-XY's next boot turns on (true) or off, by ID (switchMods); null: an XY Forever that keeps none, and
   * changes the settings at once. */
  readonly waiting: ReadonlyMap<string, boolean> | null;
  /** The mods (by ID) the next boot deletes, marked on the OP-XY, and whether each is on once it is kept; a
   * switch sent for one (switchMods) keeps it. */
  readonly deleting: ReadonlyMap<string, boolean>;
  /** @internal The audio and the GUI processor's status; null: not written yet, or unreadable. */
  readonly audio: ModStatus | null;
  /** @internal */
  readonly gui: ModStatus | null;
  /** @internal The packages skipped after a crash (state.json): their CRC-32s by mod. */
  readonly skipped: ReadonlyMap<string, string>;
  /** Why Open-XY's next start loads no mod; null: it does. Once a start without mods has finished, the one after tries
   * them again, but not after crashes: those hold until crash.json is deleted. */
  readonly held: ModsHeld | null;
}
/** starts: its last two starts with mods were not finished. marker: a record of those is damaged. crashes: two crashes
 * with mods on that it blames on no mod. letModsLoad ends each. */
export type ModsHeld = 'starts' | 'marker' | 'crashes';

/** Each processor's record of its unfinished starts, the audio one's first: either keeps every mod off on both. */
const STARTING = ['starting', 'starting-gui'].map((name) => `${OPEN_XY_ROOT}/logs/${name}.json`);
const CRASH = `${OPEN_XY_ROOT}/crash.json`;
const NEXT_START = `${OPEN_XY_ROOT}/next-start.json`;
const DAMAGED = 'The file is damaged.';
const NO_CRC = '00000000';
const text = (value: unknown): string => (typeof value === 'string' ? value : '');
/** As much of a description as the menu keeps (about_bytes); Open-XY's site takes 160 characters. */
const MAX_DESCRIPTION = 255;
/** value on one line, without control characters. */
function describe(value: unknown): string {
  const line = [...text(value).replace(/\s+/g, ' ').replace(/\p{C}/gu, '').trim()];
  return line.length > MAX_DESCRIPTION ? `${line.slice(0, MAX_DESCRIPTION).join('').trimEnd()}…` : line.join('');
}
/** A how_to by Open-XY's standard, or '': never part of an instruction (as the menu). */
const guideOf = (value: unknown): string => (/^[ -~]{1,240}$/.test(text(value)) ? text(value).trim() : '');

/** A package's header fields, or null when head does not start one of size bytes. */
function headerOf(head: Uint8Array, size: number) {
  if (head.length < HEADER || String.fromCharCode(...head.subarray(0, 4)) !== 'XYMD') return null;
  const view = new DataView(head.buffer, head.byteOffset, head.byteLength);
  if (view.getUint32(8, true) !== size) return null;
  return {
    format: view.getUint16(4, true),
    crc32: view.getUint32(12, true).toString(16).padStart(8, '0'),
    at: view.getUint32(20, true),
    bytes: view.getUint32(24, true),
  };
}

/** The bytes of a package that the list needs: its header and manifest. The first read holds most manifests whole. */
async function readHead(client: Client, path: string, size: number, options: CallOptions): Promise<Uint8Array> {
  const step = client.info.limits.read;
  const first = await client.readRange(path, 0, Math.min(step, size), options);
  const header = headerOf(first, size);
  if (!header || header.format !== FORMAT || header.bytes > MAX_MANIFEST) return first;
  const end = Math.min(header.at + header.bytes, size);
  if (header.at < HEADER || header.at > size || end <= first.length) return first;
  const head = new Uint8Array(end);
  head.set(first);
  for (let done = first.length; done < end;) {
    const piece = await client.readRange(path, done, Math.min(step, end - done), options);
    if (!piece.length) return head.subarray(0, done);
    head.set(piece, done);
    done += piece.length;
  }
  return head;
}

/** What a package's first bytes say of it. */
export function modFile(id: string, size: number, head: Uint8Array): ModFile {
  const none = { kind: '', version: '', needs: '', crc32: '', description: '', guide: '' };
  const unread = { ...none, id, name: id, size, problem: DAMAGED };
  const header = headerOf(head, size);
  if (!header) return unread;
  // Another package format: a newer Open-XY may well read it, so only the loader can say.
  if (header.format !== FORMAT) return { ...unread, crc32: header.crc32, problem: null };
  const { at, bytes } = header;
  const manifest = at >= HEADER && at + bytes <= head.length ? jsonObject(head.subarray(at, at + bytes)) : null;
  const own = manifest?.['schema'] === 'open-xy.module' ? manifestId(manifest) : null;
  if (!manifest || own === null) return { ...unread, crc32: header.crc32 };
  const version = text(manifest['version']);
  const imports = manifest['imports'];
  return {
    id,
    name: text(manifest['title']) || text(manifest['name']) || id,
    kind: text(manifest['kind']),
    version: version === '0.0.0' ? '' : version, // what the builder writes for a mod without one
    needs: isObject(imports) ? text(imports['open-xy']) : '',
    crc32: header.crc32,
    problem: own === id ? null : `Its file has to be named ${own}.xymod.`,
    size,
    description: describe(manifest['description']),
    guide: guideOf(manifest['how_to']),
  };
}

/** A version-1 record of schema, or null (missing, damaged or newer). */
function record(data: Uint8Array | null, schema: string): Json | null {
  const value = data && jsonObject(data);
  return value?.['schema'] === schema && value['schema_version'] === 1 ? value : null;
}

export function modStatus(data: Uint8Array | null): ModStatus | null {
  const value = record(data, 'open-xy.status');
  const modules = value?.['modules'];
  if (!isObject(modules)) return null;
  const imports = value?.['imports'];
  const rows = new Map<string, StatusRow>();
  for (const [id, row] of Object.entries(modules)) {
    if (!isObject(row) || typeof row['reason'] !== 'number') continue;
    rows.set(id, {
      state: text(row['state']),
      reason: row['reason'],
      why: text(row['why']),
      crc32: text(row['crc32']) || NO_CRC,
    });
  }
  return { offers: isObject(imports) ? text(imports['open-xy']) : '', rows };
}

/** Whether one processor's record of its unfinished starts keeps every mod off at the next start. */
function startsHeld(starting: Uint8Array | null): 'starts' | 'marker' | null {
  if (!starting) return null;
  const marker = jsonObject(starting);
  const ours = marker?.['schema'] === 'open-xy.starting';
  const version = marker?.['schema_version'];
  const attempts = marker?.['attempts'];
  if (ours && version === 1 && attempts === 2) return 'starts';
  // (a newer Open-XY's record is left alone)
  const newer = ours && typeof version === 'number' && version > 1;
  return newer || (ours && version === 1 && attempts === 1) ? null : 'marker';
}
/** Whether crash.json does. */
function crashesHeld(crash: Uint8Array | null): boolean {
  const crashes = record(crash, 'open-xy.crash')?.['unattributed_in_a_row'];
  return typeof crashes === 'number' && crashes >= 2;
}

/** What the loader makes of both processors' STARTING and of crash.json at its next start. One crash, or a start asked for without
 * mods (next-start.json), turns them off for that start alone: not held. */
export function modsHeld(starting: readonly (Uint8Array | null)[], crash: Uint8Array | null): ModsHeld | null {
  const starts = starting.map(startsHeld);
  return starts.find((held) => held === 'starts') ?? starts.find(Boolean) ?? (crashesHeld(crash) ? 'crashes' : null);
}

/** Ends what keeps every mod off (InstalledMods.held): deletes those records, as they are now, and nothing else, so mods
 * load again at the next start. Ask first: a mod that crashed is still on. For crash.json that is the contract's
 * acknowledgement of the crashes. */
export async function letModsLoad(client: Client, options: CallOptions = {}): Promise<void> {
  const read = (path: string) => orMissing(client.readFile(path, options), null);
  const remove = (path: string) => orMissing(client.deleteFile(path, options), undefined);
  for (const path of STARTING) if (startsHeld(await read(path))) await remove(path);
  if (crashesHeld(await read(CRASH))) await remove(CRASH);
}

/** Deletes what an Open-XY that was just replaced left of its crashes and unfinished starts: the new one would count them
 * as its own, or keep every mod off for a record from a newer version. So would a newer version's request for one start
 * without mods, which an older loader follows at every start. */
export async function forgetStarts(client: Client, options: CallOptions): Promise<void> {
  const remove = (path: string) => orMissing(client.deleteFile(path, options), undefined);
  for (const path of [...STARTING, CRASH]) await remove(path);
  const request = await orMissing(client.readFile(NEXT_START, options), null);
  if (request && Number(jsonObject(request)?.['schema_version']) > 1) await remove(NEXT_START);
}

/** The mods on the OP-XY, whether they are on, and what Open-XY's last start said of them. Quick: one short read or two a
 * package, and the small files beside them. */
export async function installedMods(client: Client, options: CallOptions = {}): Promise<InstalledMods> {
  const read = (path: string) => orMissing(client.readFile(path, options), null);
  const files: ModFile[] = [];
  for (const { name, kind, size } of await orMissing(client.listDir(MODULES, options), [])) {
    // a computer's own hidden files (._karplus.xymod) are not packages
    if (kind !== 'file' || name.startsWith('.') || !name.endsWith('.xymod')) continue;
    const id = name.slice(0, -'.xymod'.length);
    try {
      const head = size < HEADER ? new Uint8Array() : await readHead(client, `${MODULES}/${name}`, size, options);
      files.push(modFile(id, size, head));
    } catch (error) {
      if (isXyfError(error, 'not_found')) continue; // gone since the listing
      if (!isXyfError(error, 'storage', 'refused')) throw error;
      files.push({ ...modFile(id, size, new Uint8Array()), problem: "The file can't be read." });
    }
  }
  const saved = await configGet(client, options);
  const waiting = modSwitchesSupported(client) ? saved.mods : null;
  const stored = readSettings((await readStored(client, options)).from);
  const turned = new Set(stored.on);
  for (const [id, on] of stored.state !== 'newer' && waiting ? [...waiting, ...saved.deleting] : [])
    if (on) turned.add(id);
    else turned.delete(id);
  const settings = { ...stored, on: turned };
  const audio = modStatus(await read(`${OPEN_XY_ROOT}/logs/status-audio.json`));
  const gui = modStatus(await read(`${OPEN_XY_ROOT}/logs/status-gui.json`));
  const crashed = [audio, gui].some((status) => [...(status?.rows.values() ?? [])].some((row) => row.reason === 24));
  const skips = crashed ? record(await read(`${OPEN_XY_ROOT}/state.json`), 'open-xy.state')?.['skipped'] : null;
  const skipped = new Map(
    Object.entries(isObject(skips) ? skips : {}).map(([id, skip]) => [id, isObject(skip) ? text(skip['crc32']) : '']),
  );
  const starting: (Uint8Array | null)[] = [];
  for (const path of STARTING) starting.push(await read(path));
  const held = modsHeld(starting, await read(CRASH));
  return { files, settings, waiting, deleting: saved.deleting, audio, gui, skipped, held };
}

/** @internal The mods turned on at Open-XY's last start; null: it has not started yet, or left no readable status. */
export function onAtLastStart({ audio, gui }: Pick<InstalledMods, 'audio' | 'gui'>): ReadonlySet<string> | null {
  const rows = (audio ?? gui)?.rows;
  if (!rows) return null;
  const on = new Set<string>();
  for (const [id, row] of rows) if (row.reason !== 22) on.add(id);
  return on;
}

/** Whether firmware loads mods from files, by the menu's rule (target/ui/menu.hpp loads_mods): an Open-XY whose record
 * says so; one whose record doesn't say (added before it could, or by xyf dev) while there are mod files. files: how
 * many; undefined, not read yet, leaves that one undefined. */
export function loadsMods(
  firmware: Pick<BaseEntry, 'kind' | 'loader'> | undefined,
  files: number | undefined,
): boolean | undefined {
  if (firmware?.kind !== 'open-xy' || firmware.loader === 'no') return false;
  return firmware.loader === 'yes' || (files === undefined ? undefined : files > 0);
}

/** The loader's reasons for a damaged file. */
const DAMAGE = new Set([2, 3, 4, 12, 13, 14, 15, 16]);
/** The start's own reasons, which the status files give as off: no mod was loaded, or none that has a number. */
const NOT_LOADED = new Set([25, 26]);
/** Reasons that also depend on the other mods: no longer known once one of those was switched or replaced. */
const SHARED = new Set([17, 18, 19, 23, 28, 29]);

/** Below 0, 0 or above 0 as interface a ("0.6") is older than, the same as or newer than b. */
function compareInterface(a: string, b: string): number {
  const [major = 0, minor = 0] = a.split('.').map(Number);
  const [otherMajor = 0, otherMinor = 0] = b.split('.').map(Number);
  return major - otherMajor || minor - otherMinor;
}

function reasonText(row: StatusRow, file: ModFile, offers: string, nameOf: (id: string) => string): string {
  const { reason } = row;
  if (DAMAGE.has(reason)) return DAMAGED;
  switch (reason) {
    case 5:
    case 20:
    case 21:
    case 27:
      return 'It needs a newer Open-XY.';
    case 6:
    case 7:
      if (!file.needs || !offers) return 'It was made for another version of Open-XY.';
      return compareInterface(file.needs, offers) > 0
        ? 'It needs a newer Open-XY.'
        : 'It was made for an older Open-XY.';
    case 8:
      return 'It was not made for the OP-XY.';
    case 9:
      return 'It was made for another OS version.';
    case 10:
      return "Open-XY can't load this kind of mod.";
    case 17:
      return 'There was no memory left for it.';
    case 18:
      return 'Another mod had taken its number.';
    case 19:
      return 'Too many mods were on.';
    case 23:
      return 'It loaded on only one of the two processors.';
    case 24:
      return 'It was skipped after a crash.';
    case 25:
      return 'Open-XY started without mods.';
    case 26:
      return 'Open-XY had no number for it.';
    case 28:
      return 'The other mods left it too little memory.';
    case 29:
      return `It can't run together with ${nameOf(row.why.slice(row.why.indexOf(':') + 1)) || 'another mod'}.`;
    case 30:
      return "It doesn't fit this Open-XY build.";
    default:
      return "It didn't load.";
  }
}

/**
 * What to say of each mod that has a problem, by ID: its file's own, or, for one that is on, why it did not load at
 * Open-XY's last start. A reason from before a change is left out: the file was replaced since (its CRC-32 differs), or,
 * for a reason that depends on the other mods too, any mod was switched or replaced since.
 */
export function modProblems(mods: InstalledMods): ReadonlyMap<string, string> {
  const byId = new Map(mods.files.map((file) => [file.id, file]));
  const nameOf = (id: string): string => byId.get(id)?.name ?? id;
  /** Whether row is about the file that is there now. A row without a CRC-32 tells less: the loader found no file, or no
   * package in it, and now there is one. */
  const current = (id: string, row: StatusRow): boolean => {
    const crc = row.crc32 !== NO_CRC ? row.crc32 : row.reason === 24 ? mods.skipped.get(id) : undefined;
    const file = byId.get(id);
    if (crc) return file?.crc32 === crc;
    return row.reason === 1 ? !file : !DAMAGE.has(row.reason) || !file || file.problem !== null;
  };
  const { on } = mods.settings;
  const before = onAtLastStart(mods);
  const statuses = [mods.audio, mods.gui];
  const unchanged =
    before?.size === on.size &&
    [...on].every((id) => before.has(id)) &&
    statuses.every((status) => [...(status?.rows ?? [])].every(([id, row]) => row.reason === 22 || current(id, row)));
  const problems = new Map<string, string>();
  for (const file of mods.files) {
    if (file.problem) {
      problems.set(file.id, file.problem);
      continue;
    }
    if (!on.has(file.id)) continue;
    let told: { row: StatusRow; offers: string } | undefined;
    for (const status of statuses) {
      if (!status) continue;
      const row = status.rows.get(file.id);
      if (!row || !current(file.id, row)) continue;
      if (row.state !== 'refused' && row.state !== 'skipped' && !NOT_LOADED.has(row.reason)) continue;
      if (SHARED.has(row.reason) && !unchanged) continue;
      // Keep "the other refused it" (23) only when neither processor has a more specific reason.
      if (!told || row.reason !== 23) told = { row, offers: status.offers };
      if (row.reason !== 23) break;
    }
    if (told) problems.set(file.id, reasonText(told.row, file, told.offers, nameOf));
  }
  return problems;
}
