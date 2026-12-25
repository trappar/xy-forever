// The mod files of an Open-XY build with the loader (a ZIP's open-xy/ folder), put where the loader reads them:
// /yaffs2/open-xy/modules/<id>.xymod and settings.json. Open-XY owns both formats (its docs/loadable-standard.md):
// packages first, settings.json last, each written whole by one rename (stream.ts), nothing deleted, and state.json
// never written. The same rules as clients/python/src/xy_forever/open_xy_mods.py (test/open-xy-mods.spec.ts).
import { hex, sha256 } from './client.ts';
import type { CallOptions, Client } from './client.ts';
import { orMissing } from './errors.ts';
import { OPEN_XY_ROOT } from './paths.ts';
import { crc32 } from './v1.ts';

const MODULES = `${OPEN_XY_ROOT}/modules`;
const SETTINGS = `${OPEN_XY_ROOT}/settings.json`;
const SCHEMA = 'open-xy.settings';
const FORMAT = 4;
const HEADER = 32;
const MAX_FILE = 4 * 1024 * 1024;
const MAX_MANIFEST = 16 * 1024;
/** What the loader reads of settings.json: bytes, JSON values (keys included), nesting, IDs turned on. */
const MAX_SETTINGS = 32 * 1024;
const MAX_VALUES = 2048;
const MAX_DEPTH = 16;
const MAX_ENABLED = 256;

type Json = Record<string, unknown>;
const isObject = (value: unknown): value is Json =>
  value !== null && typeof value === 'object' && !Array.isArray(value);
const order = (a: string, b: string): number => (a < b ? -1 : a > b ? 1 : 0);

/** data as a JSON object, or null. */
function jsonObject(data: Uint8Array): Json | null {
  try {
    const value: unknown = JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(data));
    return isObject(value) ? value : null;
  } catch {
    return null;
  }
}

/** Why data is not the .xymod package of mod id, or null: its header, size, CRC-32 and the ID in its manifest. */
export function xymodRefusal(data: Uint8Array, id: string): string | null {
  if (data.length < HEADER || String.fromCharCode(...data.subarray(0, 4)) !== 'XYMD') return 'it is not a mod package';
  if (data.length > MAX_FILE) return 'it is too large';
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const format = view.getUint16(4, true);
  if (format !== FORMAT) return `its package format is ${format}, not ${FORMAT}`;
  if (view.getUint32(8, true) !== data.length) return 'its size is wrong';
  const zeroed = data.slice();
  zeroed.fill(0, 12, 16); // the checksum's own word reads as zero
  if (crc32(zeroed) >>> 0 !== view.getUint32(12, true)) return 'its checksum is wrong';
  const at = view.getUint32(20, true);
  const size = view.getUint32(24, true);
  const manifest =
    at >= HEADER && size <= MAX_MANIFEST && at + size <= data.length ? jsonObject(data.subarray(at, at + size)) : null;
  if (manifest?.['schema'] !== 'open-xy.module') return 'its manifest is unreadable';
  // At most 15 characters for a machine, 19 for an extension
  const valid = manifest['kind'] === 'extension' ? /^[a-z][a-z0-9_]{0,18}$/ : /^[a-z][a-z0-9_]{0,14}$/;
  const own = manifest['id'];
  if (typeof own !== 'string' || !valid.test(own)) return 'its mod ID is not valid';
  return own === id ? null : `it holds the mod ${own}`;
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

/**
 * settings.json with ids turned on and everything else existing holds kept. null: existing is a newer version, which
 * stays as it is. A missing or unreadable one (the loader turns nothing on from it) starts afresh.
 */
export function mergeSettings(existing: Uint8Array | null, ids: Iterable<string>): Uint8Array | null {
  let value = existing && jsonObject(existing);
  const version = value?.['schema'] === SCHEMA ? value['schema_version'] : undefined;
  if (Number.isInteger(version) && (version as number) > 1) return null;
  if (version !== 1) value = null;
  let { modules = {}, options = {} } = value ?? {};
  if (!isObject(modules) || !isObject(options)) {
    value = null;
    modules = {};
    options = {};
  }
  const merged: Json = { ...(modules as Json) };
  for (const id of [...ids].sort(order)) {
    const entry = merged[id];
    merged[id] = { ...(isObject(entry) ? entry : {}), enabled: true };
  }
  const result = { ...(value ?? { schema: SCHEMA, schema_version: 1 }), modules: merged, options };
  const data = new TextEncoder().encode(`${JSON.stringify(result, null, 1)}\n`);
  const on = Object.values(merged).filter((entry) => isObject(entry) && entry['enabled'] === true).length;
  if (data.length > MAX_SETTINGS || on > MAX_ENABLED || !withinLimits(result))
    throw new Error('Too many mods: open-xy/settings.json would hold more than Open-XY reads.');
  return data;
}

/** The OP-XY's settings.json as it is, and with ids turned on (null: a newer version). */
async function mergedSettings(client: Client, ids: Iterable<string>, options: CallOptions) {
  const existing = await orMissing(client.readFile(SETTINGS, options), null);
  return { existing, merged: mergeSettings(existing, ids) };
}

/** Refuses, before anything is written, mods that settings.json has no room for. */
export async function checkMods(client: Client, ids: Iterable<string>, options: CallOptions): Promise<void> {
  await mergedSettings(client, ids, options);
}

/** Writes each package (by mod ID) that the OP-XY doesn't hold already. */
export async function sendMods(
  client: Client,
  mods: ReadonlyMap<string, Uint8Array>,
  options: CallOptions,
  onProgress?: (done: number, total: number) => void,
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
    const same =
      held.get(`${id}.xymod`) === data.length &&
      hex(await client.fileSha256(path, data.length, options)) === hex(await sha256(data));
    if (!same)
      await client.writeFile(path, data, { ...options, onProgress: (done) => onProgress?.(before + done, total) });
    before += data.length;
    onProgress?.(before, total);
  }
}

/** Turns ids on in settings.json, after their packages. False: it is a newer version, left as it is. */
export async function enableMods(client: Client, ids: Iterable<string>, options: CallOptions): Promise<boolean> {
  const { existing, merged } = await mergedSettings(client, ids, options);
  if (!merged) return false;
  if (!existing || hex(existing) !== hex(merged)) await client.writeFile(SETTINGS, merged, options);
  return true;
}
