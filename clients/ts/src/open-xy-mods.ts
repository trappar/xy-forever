// The mod files of an Open-XY build with the loader (a ZIP's open-xy/ folder), put where the loader reads them:
// /yaffs2/open-xy/modules/<id>.xymod and settings.json. Open-XY owns both formats (its docs/loadable-standard.md):
// packages first, then the numbers of its machines in state.json (only those the OP-XY has none for), settings.json last,
// each written whole by one rename (stream.ts). A copy that an interrupted send of Open-XY's own site left of either file
// (*.previous.json) is gone on from when the file itself is missing or damaged. The same rules as
// clients/python/src/xy_forever/open_xy_mods.py (test/open-xy-mods.spec.ts).
import { hex, sha256 } from './client.ts';
import type { CallOptions, Client } from './client.ts';
import { configGet, configSend, modSwitchesSupported } from './config.ts';
import { isXyfError, orMissing } from './errors.ts';
import type { OpenXyBundle } from './open-xy-zip.ts';
import { OPEN_XY_ROOT } from './paths.ts';
import { crc32 } from './v1.ts';

export const MODULES = `${OPEN_XY_ROOT}/modules`;
const SETTINGS = `${OPEN_XY_ROOT}/settings.json`;
/** Where a newer Open-XY's settings.json goes when an older one takes its place (startSettings). */
export const SETTINGS_NEWER = `${OPEN_XY_ROOT}/settings.newer.json`;
const STATE = `${OPEN_XY_ROOT}/state.json`;
/** Where the loader puts a damaged state.json: until it is repaired, no number is given out. */
const STATE_DAMAGED = `${OPEN_XY_ROOT}/state.damaged.json`;
/** Where Open-XY's site keeps a file while it replaces it. */
const previousOf = (path: string): string => path.replace(/\.json$/, '.previous.json');
const SCHEMA = 'open-xy.settings';
export const FORMAT = 4;
export const HEADER = 32;
/** The largest package Open-XY loads. */
export const MAX_XYMOD = 4 * 1024 * 1024;
export const MAX_MANIFEST = 16 * 1024;
const MAX_SECTIONS = 32;
/** What the header's last word can be for each kind; a synth's has two forms. A kind not here is the loader's to judge. */
const KIND_WORDS: Readonly<Record<string, readonly number[]>> = {
  synth: [0, 16],
  drum: [1],
  sample: [2],
  effect: [3],
  player: [4],
  extension: [5],
};
/** What the loader reads of settings.json: bytes, JSON values (keys included), nesting, IDs turned on. */
const MAX_SETTINGS = 32 * 1024;
const MAX_VALUES = 2048;
const MAX_DEPTH = 16;
const MAX_ENABLED = 256;
const MAX_HELD = 256;
const MAX_SKIPPED = 32;
/** An ID in settings.json or state.json, a machine's or an extension's. */
const MOD_ID = /^[a-z][a-z0-9_]{0,18}$/;

export type Json = Record<string, unknown>;
export const isObject = (value: unknown): value is Json =>
  value !== null && typeof value === 'object' && !Array.isArray(value);
const order = (a: string, b: string): number => (a < b ? -1 : a > b ? 1 : 0);

/** data as a JSON object, or null. */
export function jsonObject(data: Uint8Array): Json | null {
  try {
    const value: unknown = JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(data));
    return isObject(value) ? value : null;
  } catch {
    return null;
  }
}

/** The mod ID a manifest states, or null when it is not one: at most 15 characters for a machine, 19 for an extension. */
export function manifestId(manifest: Json): string | null {
  const valid = manifest['kind'] === 'extension' ? /^[a-z][a-z0-9_]{0,18}$/ : /^[a-z][a-z0-9_]{0,14}$/;
  const id = manifest['id'];
  return typeof id === 'string' && valid.test(id) ? id : null;
}

/** The ID of the mod in data (a .xymod file), checked whole, or why data is not a mod's package. */
export function readXymod(data: Uint8Array): { id: string } | { why: string } {
  if (data.length < HEADER || String.fromCharCode(...data.subarray(0, 4)) !== 'XYMD')
    return { why: 'it is not a mod package' };
  if (data.length > MAX_XYMOD) return { why: 'it is too large' };
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const format = view.getUint16(4, true);
  if (format !== FORMAT)
    return { why: `it was made for another version of Open-XY (package format ${format}, not ${FORMAT})` };
  if (view.getUint32(8, true) !== data.length) return { why: 'it is damaged (wrong size)' };
  const zeroed = data.slice();
  zeroed.fill(0, 12, 16); // the checksum's own word reads as zero
  if (crc32(zeroed) >>> 0 !== view.getUint32(12, true)) return { why: 'it is damaged (wrong checksum)' };
  const at = view.getUint32(20, true);
  const size = view.getUint32(24, true);
  const sections = view.getUint16(16, true);
  const head = view.getUint16(6, true) === HEADER && data.length % 4 === 0 && sections <= MAX_SECTIONS;
  const placed = at % 16 === 0 && at >= HEADER + 16 * sections && size <= MAX_MANIFEST && at + size <= data.length;
  const manifest = head && placed ? jsonObject(data.subarray(at, at + size)) : null;
  if (manifest?.['schema'] !== 'open-xy.module' || manifest['schema_version'] !== 1)
    return { why: 'it is damaged (unreadable manifest)' };
  if (manifest['device'] !== 'op-xy') return { why: 'it was not made for the OP-XY' };
  const words = KIND_WORDS[String(manifest['kind'])];
  if (words && !words.includes(view.getUint32(28, true)))
    return { why: 'it is damaged (its header names another kind)' };
  const id = manifestId(manifest);
  return id === null ? { why: 'its mod ID is not valid' } : { id };
}

/** Why data is not the .xymod package of mod id, or null. */
export function xymodRefusal(data: Uint8Array, id: string): string | null {
  const read = readXymod(data);
  if ('why' in read) return read.why;
  return read.id === id ? null : `it holds the mod ${read.id}`;
}

/** Why data is not a settings.json this client reads, or null. */
export function settingsRefusal(data: Uint8Array): string | null {
  const value = jsonObject(data);
  if (value?.['schema'] !== SCHEMA) return 'it is not Open-XY mod settings';
  return value['schema_version'] === 1 ? null : 'its version is not supported';
}

function withinLimits(value: unknown): boolean {
  let count = 0;
  const pending: [unknown, number][] = [[value, 0]];
  while (pending.length) {
    const [next, depth] = pending.pop()!;
    if (++count > MAX_VALUES || depth > MAX_DEPTH) return false;
    if (isObject(next)) count += Object.keys(next).length;
    if (next !== null && typeof next === 'object')
      for (const child of Object.values(next)) pending.push([child, depth + 1]);
  }
  return count <= MAX_VALUES;
}

/** Open-XY's mod settings (settings.json) as its loader takes them. */
export interface ModSettings {
  /** ok: read, or there are none yet; damaged: no mod is on; newer: from a newer Open-XY, not to be changed here. */
  readonly state: 'ok' | 'damaged' | 'newer';
  /** The IDs turned on, whether or not their files are there. */
  readonly on: ReadonlySet<string>;
}

/** existing parsed: its value (null: missing or damaged) and what readSettings says of it. */
function parseSettings(existing: Uint8Array | null): { value: Json | null; state: ModSettings['state'] } {
  if (!existing) return { value: null, state: 'ok' };
  const value = jsonObject(existing);
  const version = value?.['schema'] === SCHEMA ? value['schema_version'] : undefined;
  if (Number.isInteger(version) && (version as number) > 1) return { value, state: 'newer' };
  const usable = (part: unknown): boolean => part === undefined || isObject(part);
  if (!value || version !== 1 || !usable(value['modules']) || !usable(value['options']))
    return { value: null, state: 'damaged' };
  return { value, state: 'ok' };
}

export function readSettings(existing: Uint8Array | null): ModSettings {
  const { value, state } = parseSettings(existing);
  const modules = value?.['modules'];
  const on = Object.entries(isObject(modules) ? modules : {}).filter(
    ([, entry]) => isObject(entry) && entry['enabled'] === true,
  );
  return { state, on: new Set(on.map(([id]) => id)) };
}

/**
 * settings.json with each mod in changes turned on or off and everything else existing holds kept. null: existing is
 * a newer version, which stays as it is. A missing or unreadable one (the loader turns nothing on from it) starts
 * afresh.
 */
export function changeSettings(existing: Uint8Array | null, changes: ReadonlyMap<string, boolean>): Uint8Array | null {
  const { value, state } = parseSettings(existing);
  if (state === 'newer') return null;
  const { modules = {}, options = {} } = value ?? {};
  const merged: Json = { ...(modules as Json) };
  for (const [id, enabled] of [...changes].sort(([a], [b]) => order(a, b))) {
    const entry = merged[id];
    merged[id] = { ...(isObject(entry) ? entry : {}), enabled };
  }
  const result = { ...(value ?? { schema: SCHEMA, schema_version: 1 }), modules: merged, options };
  const data = new TextEncoder().encode(`${JSON.stringify(result, null, 1)}\n`);
  const on = Object.values(merged).filter((entry) => isObject(entry) && entry['enabled'] === true).length;
  // turning mods off always works: it is the way back under the limits
  const adds = [...changes.values()].includes(true);
  if (adds && (data.length > MAX_SETTINGS || on > MAX_ENABLED || !withinLimits(result)))
    throw new Error('Too many mods: open-xy/settings.json would hold more than Open-XY reads.');
  return data;
}

/** existing without the entries of these mods (which turns them off); the rest, their options too, is kept. null: it has
 * none of them. */
function dropEntries(existing: Uint8Array | null, ids: readonly string[]): Uint8Array | null {
  const { value } = parseSettings(existing);
  const modules = value?.['modules'];
  if (!isObject(modules) || !ids.some((id) => Object.hasOwn(modules, id))) return null;
  const left = Object.fromEntries(Object.entries(modules).filter(([id]) => !ids.includes(id)));
  return new TextEncoder().encode(`${JSON.stringify({ ...value, modules: left }, null, 1)}\n`);
}

const turnedOn = (ids: Iterable<string>): ReadonlyMap<string, boolean> => new Map([...ids].map((id) => [id, true]));
/** changeSettings with every mod in ids turned on. */
export const mergeSettings = (existing: Uint8Array | null, ids: Iterable<string>): Uint8Array | null =>
  changeSettings(existing, turnedOn(ids));

/** settings.json afresh for an Open-XY older than the one that wrote newer: each mod whose entry there says plainly that
 * it is on or off stays so, and ids are on. What else is in newer (its options too) may mean something else by now. */
export function olderSettings(newer: Uint8Array, ids: Iterable<string>): Uint8Array {
  const modules = jsonObject(newer)?.['modules'];
  const carried = new Map<string, boolean>();
  for (const [id, entry] of Object.entries(isObject(modules) ? modules : {}))
    if (MOD_ID.test(id) && isObject(entry) && typeof entry['enabled'] === 'boolean') carried.set(id, entry['enabled']);
  return changeSettings(null, new Map([...carried, ...turnedOn(ids)]))!;
}

/** A mod's numbers, which projects name it by: one of its kind's pool, and its page (null: none of its own yet). */
export interface ModNumbers {
  readonly pool: 'engine' | 'effect' | 'player';
  readonly number: number;
  readonly page: number | null;
}
const POOLS = ['engine', 'effect', 'player'] as const;
/** Pages the OS has of its own (2 and 7: samplers, 21: effects): a machine built into the firmware there has no page of
 * its own, which its file needs. */
const STOCK_PAGES = new Set([2, 7, 21]);
/** Pages to give such a machine: of those the loader gives mods (82 to 254), not 82 and 83, which 2op FM and Macro Osc
 * always have, nor those from 203, where Open-XY reserves some. One the firmware has itself, the loader changes. */
const FIRST_PAGE = 84;
const PAGES = 119;

/** An entry of state.json's or layout.json's numbers, or null. */
function modNumbers(entry: unknown): ModNumbers | null {
  if (!isObject(entry)) return null;
  const [pool, ...more] = POOLS.filter((name) => Object.hasOwn(entry, name));
  if (!pool || more.length) return null;
  const { [pool]: number, page } = entry;
  const valid = [number, page].every((n) => Number.isInteger(n) && (n as number) >= 1 && (n as number) <= 255);
  return valid ? { pool, number: number as number, page: page as number } : null;
}

/** The numbers a build's layout.json (its machines) has for the mods ids. */
export function layoutNumbers(machines: unknown, ids: Iterable<string>): Map<string, ModNumbers> {
  const out = new Map<string, ModNumbers>();
  if (!isObject(machines)) return out;
  for (const id of ids) {
    const numbers = Object.hasOwn(machines, id) ? modNumbers(machines[id]) : null;
    if (!numbers) continue;
    const stock = numbers.pool !== 'player' && STOCK_PAGES.has(numbers.page!);
    out.set(id, stock ? { ...numbers, page: null } : numbers);
  }
  return out;
}

/** What no two mods may both have. (The OS reads an effect's number as an engine's; a player's is apart.) */
const taken = ({ pool, number, page }: ModNumbers): string[] => [
  `${pool === 'player' ? 'player' : 'engine'} ${number}`,
  `page ${page}`,
];

/** The first page not in used, from the mod's own place on (as the loader looks: FNV-1a of its ID), or null. */
function freePage(id: string, used: ReadonlySet<string>): number | null {
  let hash = 0x811c9dc5;
  for (const char of id) hash = Math.imul(hash ^ char.charCodeAt(0), 0x01000193) >>> 0;
  for (let i = 0; i < PAGES; i++) {
    const page = FIRST_PAGE + (((hash % PAGES) + i) % PAGES);
    if (!used.has(`page ${page}`)) return page;
  }
  return null;
}

/** state.json, whole and of this version (a missing one: empty); null: damaged, or newer. */
function readState(data: Uint8Array | null): { numbers: Map<string, ModNumbers>; skipped: Map<string, Json> } | null {
  if (!data) return { numbers: new Map(), skipped: new Map() };
  const value = data.length <= MAX_SETTINGS ? jsonObject(data) : null;
  if (value?.['schema'] !== 'open-xy.state' || value['schema_version'] !== 1 || !withinLimits(value)) return null;
  const { numbers: held = {}, skipped = {} } = value;
  if (!isObject(held) || !isObject(skipped)) return null;
  const known = (id: string): boolean => MOD_ID.test(id);
  const numbers = new Map<string, ModNumbers>();
  for (const [id, entry] of Object.entries(held)) {
    const own = known(id) ? modNumbers(entry) : null;
    if (!own) return null;
    numbers.set(id, own);
  }
  const skips = new Map<string, Json>();
  for (const [id, skip] of Object.entries(skipped)) {
    const whole = known(id) && isObject(skip) && /^[0-9a-f]{8}$/.test(String(skip['crc32']));
    if (!whole || !/^[a-z0-9-]{1,23}$/.test(String(skip['reason']))) return null;
    skips.set(id, skip);
  }
  const all = [...numbers.values()].flatMap(taken);
  if (numbers.size > MAX_HELD || skips.size > MAX_SKIPPED || new Set(all).size !== all.length) return null;
  return { numbers, skipped: skips };
}

/**
 * state.json with each mod's numbers in it as well, as the loader writes it, or null: nothing to add, or existing is
 * damaged or a newer version. A mod that has numbers there keeps them. One without a page of its own, or whose page
 * another mod has, gets a free one; one whose number another mod has gets its own from the loader. unskip: the mods it
 * skips after a crash are no longer skipped.
 */
export function seedState(
  existing: Uint8Array | null,
  numbers: ReadonlyMap<string, ModNumbers>,
  unskip = false,
): Uint8Array | null {
  const state = readState(existing);
  if (!state) return null;
  const held = state.numbers;
  const used = new Set([...held.values()].flatMap(taken));
  const before = held.size;
  // pages of their own first, so that none of them is given away
  const pageless = ({ page }: ModNumbers): number => Number(page === null);
  for (const [id, asked] of [...numbers].sort(([a, m], [b, n]) => pageless(m) - pageless(n) || order(a, b))) {
    const free = asked.page !== null && !used.has(`page ${asked.page}`);
    const own = free ? asked : { ...asked, page: freePage(id, used) };
    if (own.page === null || held.has(id) || held.size >= MAX_HELD || taken(own).some((slot) => used.has(slot)))
      continue;
    held.set(id, own);
    for (const slot of taken(own)) used.add(slot);
  }
  const skipped = unskip ? new Map<string, Json>() : state.skipped;
  if (held.size === before && skipped.size === state.skipped.size) return null;
  const rows = (lines: [string, string][]): string => {
    const sorted = lines.sort(([a], [b]) => order(a, b)).map(([id, text]) => `  "${id}": {${text}}`);
    return sorted.join(',\n') + (sorted.length ? '\n' : '');
  };
  const heldRows = [...held].map(([id, n]): [string, string] => [id, `"${n.pool}": ${n.number}, "page": ${n.page}`]);
  const skipRows = [...skipped].map(([id, skip]): [string, string] => [
    id,
    `"crc32": "${String(skip['crc32'])}", "reason": "${String(skip['reason'])}"`,
  ]);
  return new TextEncoder().encode(
    `{"schema": "open-xy.state", "schema_version": 1,\n"numbers": {\n${rows(heldRows)}},\n"skipped": {\n${rows(skipRows)}}}\n`,
  );
}

const readOr = (client: Client, path: string, options: CallOptions): Promise<Uint8Array | null> =>
  orMissing(client.readFile(path, options), null);

/** The file at path, and what to go on from: itself, or the copy left of it (`copied`) when it is missing or damaged. */
async function readContract(
  client: Client,
  path: string,
  whole: (data: Uint8Array | null) => boolean,
  options: CallOptions,
) {
  const stored = await readOr(client, path, options);
  if (stored && whole(stored)) return { stored, from: stored, copied: false };
  const copy = await readOr(client, previousOf(path), options);
  return copy && whole(copy) ? { stored, from: copy, copied: true } : { stored, from: stored, copied: false };
}

/** Writes the file at path; a copy it was made from has done its work. */
async function writeContract(client: Client, path: string, data: Uint8Array, copied: boolean, options: CallOptions) {
  await client.writeFile(path, data, options);
  if (copied) await orMissing(client.deleteFile(previousOf(path), options), undefined);
}

/** Gives each mod in numbers its numbers from the build's layout, so projects made with it find it: before Open-XY first
 * starts with it, and only where state.json has none. unskip: as seedState's. No number in state.json is ever changed or
 * dropped (a project whose machine has none loses that track's sound when it is next saved), and a newer version's file
 * stays as it is: the loader reads the numbers in it. */
export async function keepNumbers(
  client: Client,
  numbers: ReadonlyMap<string, ModNumbers>,
  options: CallOptions,
  unskip = false,
): Promise<void> {
  if (!numbers.size && !unskip) return;
  const { stored, from, copied } = await readContract(client, STATE, (data) => readState(data) !== null, options);
  if (!stored && (await readOr(client, STATE_DAMAGED, options))) return;
  const seeded = seedState(from, numbers, unskip);
  if (seeded) await writeContract(client, STATE, seeded, copied, options);
}

/** settings.json as readContract gives it. */
export const readStored = (client: Client, options: CallOptions) =>
  readContract(client, SETTINGS, (data) => parseSettings(data).state !== 'damaged', options);

/** Throws, with nothing written, when Open-XY's mod settings have no room for these mods (IDs) too. sendMods doesn't
 * look: call this first. */
export async function checkMods(client: Client, ids: Iterable<string>, options: CallOptions = {}): Promise<void> {
  const on = [...ids];
  const { from } = await readStored(client, options);
  if (!mergeSettings(from, on)) olderSettings(from!, on); // a newer Open-XY's: what startSettings would write
}

/** What a build's mods get (planMods). */
export interface ModPlan {
  /** The IDs to turn on. */
  readonly on: ReadonlySet<string>;
  /** Their files: those to send before they are turned on, and those to send after. */
  readonly first: ReadonlyMap<string, Uint8Array>;
  readonly last: ReadonlyMap<string, Uint8Array>;
}

/** Which of a build's mods to turn on, asked before any is sent: all but those that are on the OP-XY and off there (a
 * switch that waits for the next boot counted), which stay off unless turnOn names them. A mod that is off without its
 * file was deleted, and is turned on. Its file goes last: a cut after it would leave a mod that is there and off. */
export async function planMods(
  client: Client,
  mods: ReadonlyMap<string, Uint8Array>,
  turnOn: Iterable<string>,
  options: CallOptions,
): Promise<ModPlan> {
  const files = new Set((await orMissing(client.listDir(MODULES, options), [])).map(({ name }) => name));
  const { value } = parseSettings((await readStored(client, options)).from);
  const modules = isObject(value?.['modules']) ? value['modules'] : {};
  const { mods: waiting } = await configGet(client, options);
  const chosen = new Set(turnOn);
  const isOff = (id: string): boolean => {
    const entry = Object.hasOwn(modules, id) ? modules[id] : null;
    return !(waiting.get(id) ?? !(isObject(entry) && entry['enabled'] === false));
  };
  const off = new Set([...mods.keys()].filter(isOff));
  const there = (id: string): boolean => files.has(`${id}.xymod`);
  const pick = (test: (id: string) => boolean) => new Map([...mods].filter(([id]) => test(id)));
  const late = (id: string): boolean => off.has(id) && !there(id);
  return {
    on: new Set([...mods.keys()].filter((id) => chosen.has(id) || !off.has(id) || !there(id))),
    first: pick((id) => !late(id)),
    last: pick(late),
  };
}

/** Before enableMods, for a build that was just put in place: settings.json from a newer Open-XY, from which this one would
 * turn on nothing, is copied to SETTINGS_NEWER (whole before anything else changes), then replaced by olderSettings.
 * Whether it was. */
export async function startSettings(client: Client, ids: Iterable<string>, options: CallOptions): Promise<boolean> {
  const { from, copied } = await readStored(client, options);
  if (!from || parseSettings(from).state !== 'newer') return false;
  const fresh = olderSettings(from, ids);
  await client.writeFile(SETTINGS_NEWER, from, options);
  await writeContract(client, SETTINGS, fresh, copied, options);
  return true;
}

export interface SendModsOptions extends CallOptions {
  /** Bytes done, of every package's together. */
  onProgress?: ((done: number, total: number) => void) | undefined;
  /** A package that can't be written goes here and the rest are still sent (a lost link or a cancel ends it all).
   * Without it the first failure is thrown. */
  onFailed?: ((id: string, error: unknown) => void) | undefined;
}

/** Writes each package (by the ID readXymod gives) that the OP-XY doesn't hold already, whole or not at all. A new mod
 * stays off until setMods turns it on. */
export async function sendMods(
  client: Client,
  mods: ReadonlyMap<string, Uint8Array>,
  { onProgress, onFailed, ...options }: SendModsOptions = {},
): Promise<void> {
  const held = new Map(
    (await orMissing(client.listDir(MODULES, options), []))
      .filter((entry) => entry.kind === 'file')
      .map((entry) => [entry.name, entry.size]),
  );
  const total = [...mods.values()].reduce((sum, data) => sum + data.length, 0);
  let before = 0;
  for (const [id, data] of mods) {
    const path = `${MODULES}/${id}.xymod`;
    try {
      const same =
        held.get(`${id}.xymod`) === data.length &&
        hex(await client.fileSha256(path, data.length, options)) === hex(await sha256(data));
      if (!same)
        await client.writeFile(path, data, { ...options, onProgress: (done) => onProgress?.(before + done, total) });
    } catch (error) {
      if (!onFailed || !client.connected || isXyfError(error, 'disconnected', 'aborted')) throw error;
      onFailed(id, error);
    }
    before += data.length;
    onProgress?.(before, total);
  }
}

/** Turns mods (by ID) on or off in Open-XY's settings now, after their packages are there; every other mod and option
 * stays as it is. A switch of theirs that waits for the next boot (switchMods) goes. False: the settings are from a newer
 * Open-XY and were left alone. */
export async function setMods(
  client: Client,
  changes: ReadonlyMap<string, boolean>,
  options: CallOptions = {},
): Promise<boolean> {
  const { stored, from, copied } = await readStored(client, options);
  const changed = changeSettings(from, changes);
  if (!changed) return false;
  if (!stored || hex(stored) !== hex(changed)) await writeContract(client, SETTINGS, changed, copied, options);
  const { mods: waiting } = await configGet(client, options);
  const older = [...changes].filter(([id, on]) => waiting.has(id) && waiting.get(id) !== on);
  if (older.length) await configSend(client, { mods: new Map(older) }, options);
  return true;
}

/** Turns mods (by ID) on or off at the OP-XY's next boot, as its own Mods page does: until then the switch waits with
 * the menu's changes, where it can be undone. An XY Forever before protocol 1.58 changes the settings now (setMods).
 * False: the settings are from a newer Open-XY and were left alone. */
export async function switchMods(
  client: Client,
  changes: ReadonlyMap<string, boolean>,
  options: CallOptions = {},
): Promise<boolean> {
  if (!modSwitchesSupported(client)) return setMods(client, changes, options);
  const all = [...changes];
  for (let at = 0; at < all.length; at += SWITCHES)
    await configSend(client, { mods: new Map(all.slice(at, at + SWITCHES)) }, options);
  return true;
}
/** Switches in one request: an ID is at most 31 characters, the text 2047. */
const SWITCHES = 60;

/** Turns ids on in settings.json, after their packages (setMods). */
export const enableMods = (client: Client, ids: Iterable<string>, options: CallOptions = {}): Promise<boolean> =>
  setMods(client, turnedOn(ids), options);

export interface UpdateModsOptions extends CallOptions {
  /** Mods to turn on although the OP-XY's owner turned them off: those just chosen on a page. */
  turnOn?: Iterable<string> | undefined;
  /** Bytes done, of the packages being sent together. */
  onProgress?: ((done: number, total: number) => void) | undefined;
}

/** The mods of a build whose firmware is on the OP-XY already, sent and turned on as addOpenXyFirmware does: one without
 * machine numbers gets the build's, and one that is there and off stays off, unless turnOn names it. False: as setMods. */
export async function updateMods(
  client: Client,
  bundle: OpenXyBundle,
  { turnOn = [], onProgress, ...options }: UpdateModsOptions = {},
): Promise<boolean> {
  const { on, first, last } = await planMods(client, bundle.mods, turnOn, options);
  await checkMods(client, on, options);
  await sendMods(client, first, { ...options, onProgress });
  await keepNumbers(client, bundle.numbers, options);
  if (!(await enableMods(client, on, options))) return false;
  if (last.size) await sendMods(client, last, { ...options, onProgress });
  return true;
}

/** Destructive: turns mods (by ID) off now, then deletes their files; one without a file is fine. A cut in between leaves
 * mods that are off: call it again. Their options and the numbers in state.json stay, so old projects find a mod that
 * comes back. Damaged settings turn no mod on and stay as they are. False: the settings are from a newer Open-XY and
 * nothing was changed. */
export async function removeMods(client: Client, ids: Iterable<string>, options: CallOptions = {}): Promise<boolean> {
  const gone = [...ids];
  const { from, copied } = await readStored(client, options);
  if (parseSettings(from).state === 'newer') return false;
  // a switch that waits to turn one on goes first: a file that comes back before the next boot would find it
  const { mods: waiting } = await configGet(client, options);
  const switched = gone.filter((id) => waiting.get(id));
  if (switched.length) await switchMods(client, new Map(switched.map((id) => [id, false])), options);
  const left = dropEntries(from, gone);
  if (left) await writeContract(client, SETTINGS, left, copied, options);
  for (const id of gone) await orMissing(client.deleteFile(`${MODULES}/${id}.xymod`, options), undefined);
  return true;
}
