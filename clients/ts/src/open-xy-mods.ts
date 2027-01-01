// The mod files of an Open-XY build with the loader (a ZIP's open-xy/ folder), put where the loader reads them:
// /yaffs2/open-xy/modules/<id>.xymod and settings.json. Open-XY owns both formats (its docs/loadable-standard.md):
// packages first, then the numbers of its machines in state.json (only those the OP-XY has none for), settings.json last,
// each written whole by one rename (stream.ts). A copy that an interrupted send of Open-XY's own site left of either file
// (*.previous.json) is gone on from when the file itself is missing or damaged. The same rules as
// clients/python/src/xy_forever/open_xy_mods.py (test/open-xy-mods.spec.ts).
import { sameBytes, sha256 } from './client.ts';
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
/** What each processor's last start said, the audio one's first. */
export const STATUS = ['audio', 'gui'].map((name) => `${OPEN_XY_ROOT}/logs/status-${name}.json`);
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
/** The nesting every loader reads. */
const MAX_DEPTH = 16;
/** The first Open-XY interface that takes any number of mods. */
export const UNLIMITED = '1.9';
/** What a loader before it reads of settings.json and state.json: bytes, JSON values (keys included), IDs turned on. */
const MAX_SETTINGS = 32 * 1024;
const MAX_VALUES = 2048;
const MAX_ENABLED = 256;
const MAX_HELD = 256;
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
  // The checksum's own word reads as zero. Buffer.slice() would share the caller's bytes.
  const prefixCrc = crc32(new Uint8Array(4), crc32(data.subarray(0, 12)));
  if (crc32(data.subarray(16), prefixCrc) !== view.getUint32(12, true))
    return { why: 'it is damaged (wrong checksum)' };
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

/** Whether an Open-XY that offers this interface ('1.6'; '' when not known) takes any number of mods. */
export function unlimited(offers: string): boolean {
  if (!/^\d+\.\d+$/.test(offers)) return false;
  const [major, minor] = offers.split('.').map(Number);
  const [first, from] = UNLIMITED.split('.').map(Number);
  return major! > first! || (major === first && minor! >= from!);
}

/** Whether Open-XY's last start says so of itself, on both processors. */
async function startedUnlimited(client: Client, options: CallOptions): Promise<boolean> {
  for (const path of STATUS) {
    const data = await readOr(client, path, options);
    const imports = data && jsonObject(data)?.['imports'];
    const offers = isObject(imports) ? imports['open-xy'] : null;
    if (typeof offers !== 'string' || !unlimited(offers)) return false;
  }
  return true;
}

function withinLimits(value: unknown, most = MAX_VALUES): boolean {
  let count = 0;
  const pending: [unknown, number][] = [[value, 0]];
  while (pending.length) {
    const [next, depth] = pending.pop()!;
    if (++count > most || depth > MAX_DEPTH) return false;
    if (isObject(next)) count += Object.keys(next).length;
    if (next !== null && typeof next === 'object')
      for (const child of Object.values(next)) pending.push([child, depth + 1]);
  }
  return count <= most;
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
 * afresh. anyNumber: the Open-XY that reads it is unlimited; for one that is not, the entries that only say off go when
 * there is no room for them (its loader takes a mod without an entry as off). checked: throws when it would read none of the result; not
 * when mods are only turned off, the way back under the limits.
 */
export function changeSettings(
  existing: Uint8Array | null,
  changes: ReadonlyMap<string, boolean>,
  anyNumber = false,
  checked = [...changes.values()].includes(true),
): Uint8Array | null {
  const { value, state } = parseSettings(existing);
  if (state === 'newer') return null;
  const { modules = {}, options = {} } = value ?? {};
  const merged: Json = { ...(modules as Json) };
  for (const [id, enabled] of [...changes].sort(([a], [b]) => order(a, b))) {
    const entry = merged[id];
    merged[id] = { ...(isObject(entry) ? entry : {}), enabled };
  }
  const written = (entries: Json): { data: Uint8Array; fits: boolean } => {
    const result = { ...(value ?? { schema: SCHEMA, schema_version: 1 }), modules: entries, options };
    const data = new TextEncoder().encode(`${JSON.stringify(result, null, 1)}\n`);
    const on = Object.values(entries).filter((entry) => isObject(entry) && entry['enabled'] === true).length;
    const fits = anyNumber
      ? withinLimits(result, Infinity)
      : data.length <= MAX_SETTINGS && on <= MAX_ENABLED && withinLimits(result);
    return { data, fits };
  };
  const onlyOff = (entry: unknown): boolean =>
    isObject(entry) && entry['enabled'] === false && Object.keys(entry).length === 1;
  let { data, fits } = written(merged);
  if (!fits && !anyNumber)
    ({ data, fits } = written(Object.fromEntries(Object.entries(merged).filter(([, entry]) => !onlyOff(entry)))));
  if (checked && !fits)
    throw new Error('Too many mods: open-xy/settings.json would hold more than this Open-XY reads.');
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
/** changeSettings with every mod in ids turned on, always checked: an Open-XY that takes the place of another reads what
 * is there, also when nothing is turned on. */
export const mergeSettings = (
  existing: Uint8Array | null,
  ids: Iterable<string>,
  anyNumber = false,
): Uint8Array | null => changeSettings(existing, turnedOn(ids), anyNumber, true);

/** settings.json afresh for an Open-XY older than the one that wrote newer: each mod whose entry there says plainly that
 * it is on or off stays so, and ids are on. What else is in newer (its options too) may mean something else by now. */
export function olderSettings(newer: Uint8Array, ids: Iterable<string>, anyNumber = false): Uint8Array {
  const modules = jsonObject(newer)?.['modules'];
  const carried = new Map<string, boolean>();
  for (const [id, entry] of Object.entries(isObject(modules) ? modules : {}))
    if (MOD_ID.test(id) && isObject(entry) && typeof entry['enabled'] === 'boolean') carried.set(id, entry['enabled']);
  return changeSettings(null, new Map([...carried, ...turnedOn(ids)]), anyNumber, true)!;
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

type Fields = Readonly<Record<string, (value: unknown) => boolean>>;
const isHeld = (n: unknown): boolean => Number.isInteger(n) && (n as number) >= 1 && (n as number) <= 255;
const NUMBER_FIELDS: Fields = { engine: isHeld, effect: isHeld, player: isHeld, page: isHeld };
const SKIP_FIELDS: Fields = {
  crc32: (value) => typeof value === 'string' && /^[0-9a-f]{8}$/.test(value),
  reason: (value) => typeof value === 'string' && /^[a-z0-9-]{1,23}$/.test(value),
};
/** The names of an entry's fields that this client knows; null: one has a value it can't have. */
function knownFields(entry: unknown, fields: Fields): string[] | null {
  const names = isObject(entry) ? Object.keys(fields).filter((name) => Object.hasOwn(entry, name)) : [];
  return names.every((name) => fields[name]!((entry as Json)[name])) ? names : null;
}

/** An entry of state.json's or layout.json's numbers, or null. */
function modNumbers(entry: unknown): ModNumbers | null {
  const names = knownFields(entry, NUMBER_FIELDS);
  const pool = POOLS.find((name) => name === names?.[0]);
  if (!pool || names?.length !== 2 || names[1] !== 'page') return null;
  const { [pool]: number, page } = entry as Record<string, number>;
  return { pool, number: number!, page: page! };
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

/** A field of an object in a JSON text: its name, where it starts, where its value does, and its end. */
interface TextRow {
  readonly name: string;
  readonly at: number;
  readonly from: number;
  readonly end: number;
}
/** The fields of the object at text[at] (text is JSON). */
function textRows(text: string, at: number): TextRow[] {
  const token = /"(?:[^"\\]|\\.)*"|[[\]{},:]|[^[\]{},:"\s]+/g;
  token.lastIndex = at;
  const rows: TextRow[] = [];
  let row: { name: string; at: number; from: number; end: number } | null = null;
  let depth = 0;
  for (let found = token.exec(text); found; found = token.exec(text)) {
    const [word] = found;
    if (word === '}' || word === ']') depth--;
    if ((depth === 0 && word === '}') || (depth === 1 && word === ',')) {
      if (row) rows.push(row);
      row = null;
      if (depth === 0) break;
    } else if (depth && row && word !== ':') {
      row.from ||= found.index;
      row.end = token.lastIndex;
    } else if (depth && !row) {
      row = { name: JSON.parse(word) as string, at: found.index, from: 0, end: 0 };
    }
    if (word === '{' || word === '[') depth++;
  }
  return rows;
}

/** Every number from 1 to 255 in a JSON value, at any depth. */
function wholeNumbers(value: unknown): number[] {
  if (value !== null && typeof value === 'object') return Object.values(value).flatMap(wholeNumbers);
  return isHeld(value) ? [value as number] : [];
}

/** state.json as readState takes it. */
interface ModState {
  readonly text: string;
  /** The fields of the file, of its numbers and of its skipped. */
  readonly root: readonly TextRow[];
  readonly numbers: readonly TextRow[];
  readonly skipped: readonly TextRow[];
  /** What no other mod may have (taken). */
  readonly used: Set<string>;
  /** The mods it skips. */
  readonly skips: ReadonlySet<string>;
}
const NO_STATE = '{"schema": "open-xy.state", "schema_version": 1,\n"numbers": {\n},\n"skipped": {\n}}\n';

/** state.json, whole and of this version (a missing one: empty); null: damaged, or newer. A later version may add fields
 * and entries of another form (Open-XY's docs/loadable-standard.md): any of the numbers there may be held, in every pool.
 * A value that a known field can't have is damage. */
function readState(existing: Uint8Array | null): ModState | null {
  const data = existing ?? new TextEncoder().encode(NO_STATE);
  const value = jsonObject(data);
  if (value?.['schema'] !== 'open-xy.state' || value['schema_version'] !== 1 || !withinLimits(value, Infinity))
    return null;
  const { numbers: held = {}, skipped: skipping = {} } = value;
  if (!isObject(held) || !isObject(skipping)) return null;
  const text = new TextDecoder().decode(data);
  const root = textRows(text, text.indexOf('{'));
  const part = (name: string): TextRow[] => {
    const row = root.find((field) => field.name === name);
    return row ? textRows(text, row.from) : [];
  };
  const [numbers, skipped] = [part('numbers'), part('skipped')];
  const once = (rows: TextRow[], object: Json): boolean => rows.length === Object.keys(object).length;
  if (!once(root, value) || !once(numbers, held) || !once(skipped, skipping)) return null; // a name given twice
  const slots: string[] = [];
  const others: number[] = [];
  for (const [id, entry] of Object.entries(held)) {
    if (!knownFields(entry, NUMBER_FIELDS)) return null;
    const own = MOD_ID.test(id) ? modNumbers(entry) : null;
    if (own) slots.push(...taken(own));
    const rest = own ? Object.entries(entry as Json).filter(([name]) => !Object.hasOwn(NUMBER_FIELDS, name)) : entry;
    others.push(...wholeNumbers(rest));
  }
  const skips = new Set<string>();
  for (const [id, skip] of Object.entries(skipping)) {
    const known = knownFields(skip, SKIP_FIELDS);
    if (!known) return null;
    if (known.length === 2 && MOD_ID.test(id)) skips.add(id);
  }
  if (slots.length > 2 * MAX_HELD || new Set(slots).size !== slots.length) return null;
  const used = new Set([...slots, ...others.flatMap((n) => [`engine ${n}`, `player ${n}`, `page ${n}`])]);
  return { text, root, numbers, skipped, used, skips };
}

/** Whether data is state.json whole, of this version or a newer one. */
function stateWhole(data: Uint8Array): boolean {
  const value = jsonObject(data);
  const version = value?.['schema'] === 'open-xy.state' ? value['schema_version'] : undefined;
  return (Number.isInteger(version) && (version as number) > 1) || readState(data) !== null;
}

/**
 * state.json with each mod's numbers in it as well, or null: nothing to add, or existing is damaged or a newer version.
 * The rest of its text stays as it stands. A mod that has an entry there keeps it. One without a page of its own, or
 * whose page another mod has, gets a free one; one whose number another mod has gets its own from the loader, as all do
 * when the file would be more than an Open-XY before UNLIMITED reads. unskip: the mods it skips after a crash are no
 * longer skipped.
 */
export function seedState(
  existing: Uint8Array | null,
  numbers: ReadonlyMap<string, ModNumbers>,
  unskip = false,
): Uint8Array | null {
  const state = readState(existing);
  if (!state) return null;
  const { root, used, skips } = state;
  const held = new Set(state.numbers.map(({ name }) => name));
  const added: string[] = [];
  // pages of their own first, so that none of them is given away
  const pageless = ({ page }: ModNumbers): number => Number(page === null);
  for (const [id, asked] of [...numbers].sort(([a, m], [b, n]) => pageless(m) - pageless(n) || order(a, b))) {
    const free = asked.page !== null && !used.has(`page ${asked.page}`);
    const own = free ? asked : { ...asked, page: freePage(id, used) };
    const full = held.size + added.length >= MAX_HELD;
    if (own.page === null || held.has(id) || full || taken(own).some((slot) => used.has(slot))) continue;
    added.push(`  "${id}": {"${own.pool}": ${own.number}, "page": ${own.page}}`);
    for (const slot of taken(own)) used.add(slot);
  }
  const unskips = unskip && skips.size > 0;
  if (!added.length && !unskips) return null;
  const edits: { at: number; end: number; text: string }[] = [];
  const place = (name: string): TextRow | undefined => root.find((row) => row.name === name);
  if (unskips) {
    const left = state.skipped.filter(({ name }) => !skips.has(name));
    const rows = left.map(({ at, end }) => `  ${state.text.slice(at, end)}`).join(',\n');
    const { from, end } = place('skipped')!;
    edits.push({ at: from, end, text: `{\n${rows}${left.length ? '\n' : ''}}` });
  }
  if (added.length) {
    const rows = added.sort(order).join(',\n');
    const last = state.numbers.at(-1);
    const all = place('numbers');
    if (last) edits.push({ at: last.end, end: last.end, text: `,\n${rows}` });
    else if (all) edits.push({ at: all.from, end: all.end, text: `{\n${rows}\n}` });
    else edits.push({ at: root.at(-1)!.end, end: root.at(-1)!.end, text: `,\n"numbers": {\n${rows}\n}` });
  }
  let { text } = state;
  for (const edit of edits.sort((a, b) => b.at - a.at))
    text = text.slice(0, edit.at) + edit.text + text.slice(edit.end);
  const data = new TextEncoder().encode(text);
  const fits = data.length <= MAX_SETTINGS && withinLimits(jsonObject(data));
  return added.length && !fits ? seedState(existing, new Map(), unskip) : data;
}

const readOr = (client: Client, path: string, options: CallOptions): Promise<Uint8Array | null> =>
  orMissing(client.readFile(path, options), null);

/** The file at path, and what to go on from: itself, or the copy left of it (`copied`) when it is missing or damaged. */
async function readContract(client: Client, path: string, whole: (data: Uint8Array) => boolean, options: CallOptions) {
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
  const { stored, from, copied } = await readContract(client, STATE, stateWhole, options);
  if (!stored && (await readOr(client, STATE_DAMAGED, options))) return;
  const seeded = seedState(from, numbers, unskip);
  if (seeded) await writeContract(client, STATE, seeded, copied, options);
}

/** settings.json as readContract gives it. */
export const readStored = (client: Client, options: CallOptions) =>
  readContract(client, SETTINGS, (data) => parseSettings(data).state !== 'damaged', options);

export interface ModOptions extends CallOptions {
  /** The interface of the Open-XY that the mods are for ('1.6', a bundle's `interface`), which says whether it takes any
   * number of them. Not given: the one that started last on the OP-XY. */
  offers?: string | undefined;
}
const takesAny = async (client: Client, { offers, ...options }: ModOptions): Promise<boolean> =>
  offers === undefined ? startedUnlimited(client, options) : unlimited(offers);

/** Throws, with nothing written, when these mods (IDs) too are more than Open-XY takes. sendMods doesn't look: call this
 * first. */
export async function checkMods(client: Client, ids: Iterable<string>, options: ModOptions = {}): Promise<void> {
  const on = [...ids];
  const any = await takesAny(client, options);
  const { from } = await readStored(client, options);
  if (!mergeSettings(from, on, any)) olderSettings(from!, on, any); // a newer Open-XY's: what startSettings would write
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
 * file, or marked to be deleted, was deleted, and is turned on. Its file goes last: a cut after it would leave a mod that is there and off. */
export async function planMods(
  client: Client,
  mods: ReadonlyMap<string, Uint8Array>,
  turnOn: Iterable<string>,
  options: CallOptions,
): Promise<ModPlan> {
  const files = new Set((await orMissing(client.listDir(MODULES, options), [])).map(({ name }) => name));
  const { value } = parseSettings((await readStored(client, options)).from);
  const modules = isObject(value?.['modules']) ? value['modules'] : {};
  const { mods: waiting, deleting } = await configGet(client, options);
  const chosen = new Set(turnOn);
  const isOff = (id: string): boolean => {
    const entry = Object.hasOwn(modules, id) ? modules[id] : null;
    return !(deleting.get(id) ?? waiting.get(id) ?? !(isObject(entry) && entry['enabled'] === false));
  };
  const on = new Set<string>(),
    first = new Map<string, Uint8Array>(),
    last = new Map<string, Uint8Array>();
  for (const [id, data] of mods) {
    const off = isOff(id);
    const late = off && (deleting.has(id) || !files.has(`${id}.xymod`));
    if (chosen.has(id) || !off || late) on.add(id);
    (late ? last : first).set(id, data);
  }
  return { on, first, last };
}

/** Before enableMods, for a build that was just put in place: settings.json from a newer Open-XY, from which this one would
 * turn on nothing, is copied to SETTINGS_NEWER (whole before anything else changes), then replaced by olderSettings.
 * Whether it was. */
export async function startSettings(client: Client, ids: Iterable<string>, options: ModOptions): Promise<boolean> {
  const { from, copied } = await readStored(client, options);
  if (!from || parseSettings(from).state !== 'newer') return false;
  const fresh = olderSettings(from, ids, await takesAny(client, options));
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
        sameBytes(await client.fileSha256(path, data.length, options), await sha256(data));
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
 * stays as it is. A switch of theirs that waits for the next boot (switchMods) goes, and so does a mark to delete one. False: the settings are from a newer
 * Open-XY and were left alone. */
export async function setMods(
  client: Client,
  changes: ReadonlyMap<string, boolean>,
  options: ModOptions = {},
): Promise<boolean> {
  const { stored, from, copied } = await readStored(client, options);
  const changed = changeSettings(from, changes, await takesAny(client, options));
  if (!changed) return false;
  if (!stored || !sameBytes(stored, changed)) await writeContract(client, SETTINGS, changed, copied, options);
  const { mods: waiting, deleting } = await configGet(client, options);
  const older = [...changes].filter(([id, on]) => (waiting.get(id) ?? on) !== on || deleting.has(id));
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
export const enableMods = (client: Client, ids: Iterable<string>, options: ModOptions = {}): Promise<boolean> =>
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
  const room = { ...options, offers: bundle.interface };
  await checkMods(client, on, room);
  await sendMods(client, first, { ...options, onProgress });
  await keepNumbers(client, bundle.numbers, options);
  if (!(await enableMods(client, on, room))) return false;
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
  const { mods: waiting, deleting } = await configGet(client, options);
  const switched = gone.filter((id) => waiting.get(id) || deleting.get(id));
  if (switched.length) await switchMods(client, new Map(switched.map((id) => [id, false])), options);
  const left = dropEntries(from, gone);
  if (left) await writeContract(client, SETTINGS, left, copied, options);
  for (const id of gone) await orMissing(client.deleteFile(`${MODULES}/${id}.xymod`, options), undefined);
  return true;
}
