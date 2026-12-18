import type { CallOptions, Client } from './client.ts';
import { isXyfError } from './errors.ts';
import { DOCUMENT_BYTES, nativeConfigText } from './native-json.ts';

const root = '/yaffs2/xy-forever';
const names = ['config.json', 'config.json.old'] as const;

/** The selected saved record as a bounded key/value view. A missing record returns null. */
export async function readModsConfig(client: Client, options: CallOptions = {}): Promise<string | null> {
  let entries;
  try {
    entries = await client.listDir(root, options);
  } catch (error) {
    if (isXyfError(error, 'not_found')) return null;
    throw error;
  }
  const entry = names.find((name) => entries.some((item) => item.name === name));
  if (entry === undefined) return null;
  const limit = DOCUMENT_BYTES;
  const buffer = new Uint8Array(limit + 1);
  let offset = 0;
  try {
    while (offset < buffer.length) {
      const length = Math.min(client.info.limits.read, buffer.length - offset);
      const bytes = await client.readRange(`${root}/${entry}`, offset, length, options);
      buffer.set(bytes, offset);
      offset += bytes.length;
      if (bytes.length < length) break;
    }
    if (offset > limit) throw new Error(`exceeds ${limit} bytes`);
    const data = buffer.subarray(0, offset);
    return new TextDecoder().decode(nativeConfigText(data));
  } catch (error) {
    throw new Error(`${entry}: ${error instanceof Error ? error.message : String(error)}`, { cause: error });
  }
}

/** #290: the content packs saved as inputs: the names turned on (#413: the same for every base; null: none saved, the
 * enabled packs stay on), and those marked for deletion. */
export interface PackInputs {
  readonly on: readonly string[] | null;
  readonly deleted: readonly string[];
  readonly off?: readonly string[]; // #424: the packs without our records turned off (kept as read)
}

/** The saved pack inputs in a text view (config.get version 2's `packs`, or readModsConfig's lines). A `packs:<base>=`
 * line (a list per base, before #413) is ignored. */
export function packInputs(text: string): PackInputs {
  let on: string[] | null = null;
  let deleted: string[] = [],
    off: string[] = [];
  for (const line of text.split('\n')) {
    const at = line.indexOf('=');
    if (at < 0) continue;
    const key = line.slice(0, at),
      value = line.slice(at + 1);
    const names = value ? value.split(',') : [];
    if (key === 'packs') on = names;
    else if (key === 'deleted') deleted = names;
    else if (key === 'off') off = names;
  }
  return { on, deleted, ...(off.length ? { off } : {}) };
}

/** The text view config.set version 2 sends: the `packs=` line (when saved), then `deleted=` when any is marked. */
export function packText(inputs: PackInputs): string {
  const lines = inputs.on === null ? [] : [`packs=${inputs.on.join(',')}`];
  if (inputs.deleted.length) lines.push(`deleted=${inputs.deleted.join(',')}`);
  if (inputs.off?.length) lines.push(`off=${inputs.off.join(',')}`);
  return lines.map((line) => line + '\n').join('');
}
