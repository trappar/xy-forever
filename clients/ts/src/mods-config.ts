import type { CallOptions, Client } from './client.ts';
import { orMissing } from './errors.ts';
import { XYF_ROOT } from './paths.ts';
import { CONFIG_BYTES, nativeConfigText } from './native-json.ts';

const root = XYF_ROOT;
const names = ['config.json', 'config.json.old'] as const;

/** The selected saved record as a bounded key/value view. A missing record returns null. */
export async function readModsConfig(client: Client, options: CallOptions = {}): Promise<string | null> {
  const entries = await orMissing(client.listDir(root, options), null);
  if (!entries) return null;
  const entry = names.find((name) => entries.some((item) => item.name === name));
  if (entry === undefined) return null;
  const limit = CONFIG_BYTES;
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

/** The content packs saved as inputs: the names turned on (the same for every base; null: none saved, the
 * enabled packs stay on), and those marked for deletion. */
export interface PackInputs {
  readonly on: readonly string[] | null;
  readonly deleted: readonly string[];
  readonly off?: readonly string[]; // the packs without our records turned off (kept as read)
}

/** The saved pack inputs in a text view (config.get version 2's `packs`, or readModsConfig's lines). */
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

/** The bytes of one config.set version 3's `packs`, at most (the protocol takes 2999). */
const EDIT_BYTES = 2900;
/** The changes from the saved lists was to now as config.set version 3's texts, each short enough for one request.
 * sent: a name of now's sent even when saved already (InputsRequest.sent). */
export function packEdits(was: PackInputs, now: PackInputs, sent?: string): string[] {
  const texts: string[] = [];
  let lines = new Map<string, string[]>(),
    bytes = 0;
  const done = () => {
    if (lines.size) texts.push([...lines].map(([key, names]) => `${key}=${names.join(',')}\n`).join(''));
    lines = new Map();
    bytes = 0;
  };
  // a first choice of packs is saved even when it names none
  if (was.on === null && now.on !== null) lines.set('packs', []);
  for (const [key, old, list] of [
    ['packs', was.on ?? [], now.on ?? []],
    ['deleted', was.deleted, now.deleted],
    ['off', was.off ?? [], now.off ?? []],
  ] as const) {
    const before = new Set(old),
      after = new Set(list);
    for (const edit of [
      ...[...before].filter((name) => !after.has(name)).map((name) => `-${name}`),
      ...[...after].filter((name) => name === sent || !before.has(name)).map((name) => `+${name}`),
    ]) {
      if (bytes + edit.length + 12 > EDIT_BYTES) done();
      bytes += edit.length + 1 + (lines.has(key) ? 0 : 9);
      lines.set(key, [...(lines.get(key) ?? []), edit]);
    }
  }
  done();
  return texts;
}
