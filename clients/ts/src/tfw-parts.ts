// Only the bytes of an official firmware .tfw that this OP-XY needs (tfw.plan, protocol 1.52). The package is
// encrypted, so the OP-XY itself reads its directory, from the head and the tail, and names the parts. They are put in
// the inbox as one file, a package in parts (docs/protocol/cmd-library.md, tfw.plan), which the OP-XY imports as it
// does a whole one.
import { retryBusy } from './busy.ts';
import type { CallOptions, Client } from './client.ts';
import { isXyfError } from './errors.ts';
import { TYPE, crc32 } from './v1.ts';

const MAGIC = 0x54505958;
const END = 16;
const HEAD = 0x480;
const TAIL = 128 << 10; // the official packages' ZIP directory is about 82 KB
const MAX_PARTS = 500;

export type Part = readonly [at: number, bytes: number];

/** The package in parts: the ranges of data, their table, and the end. */
export function joinParts(data: Uint8Array, parts: readonly Part[]): Uint8Array<ArrayBuffer> {
  const sent = parts.reduce((sum, [, bytes]) => sum + bytes, 0);
  const table = sent + 8 * parts.length;
  const out = new Uint8Array(table + END);
  const view = new DataView(out.buffer);
  let to = 0;
  parts.forEach(([at, bytes], i) => {
    out.set(data.subarray(at, at + bytes), to);
    to += bytes;
    view.setUint32(sent + 8 * i, at, true);
    view.setUint32(sent + 8 * i + 4, bytes, true);
  });
  view.setUint32(table, MAGIC, true);
  view.setUint32(table + 4, parts.length, true);
  view.setUint32(table + 8, data.length, true);
  view.setUint32(table + 12, crc32(out.subarray(sent, table + 12)) >>> 0, true);
  return out;
}

/** The parts in table, when they are in order, start with the head, stay inside data and leave most of it out. */
function partsOf(table: Uint8Array, data: Uint8Array): Part[] | null {
  const view = new DataView(table.buffer, table.byteOffset, table.byteLength);
  const parts: Part[] = [];
  let end = 0;
  let sum = 0;
  for (let i = 0; i + 8 <= table.length; i += 8) {
    const at = view.getUint32(i, true);
    const bytes = view.getUint32(i + 4, true);
    if (!bytes || at < end || at + bytes > data.length) return null;
    end = at + bytes;
    sum += bytes;
    parts.push([at, bytes]);
  }
  return parts.length && parts[0]![0] === 0 && parts[0]![1] >= HEAD && sum < data.length / 2 ? parts : null;
}

/** data as a package in parts, or null: send all of it (an older OP-XY, or one that made no plan). */
export const reducedTfw = async (client: Client, data: Uint8Array, options: CallOptions): Promise<Uint8Array | null> =>
  (await planTfw(client, data, 1, options))?.sent ?? null;

/** What brings back the missing or damaged stored files of data's firmware, which is in the library: data in parts, or
 * all of it. Null: nothing is missing, or this OP-XY can't tell (before protocol 1.56). */
export async function repairTfw(client: Client, data: Uint8Array, options: CallOptions): Promise<Uint8Array | null> {
  const plan = await planTfw(client, data, 2, options);
  return plan?.count ? (plan.sent ?? data) : null;
}

async function planTfw(client: Client, data: Uint8Array, mode: 1 | 2, options: CallOptions) {
  if (data.length < 4 * (HEAD + TAIL) || !client.info.hello.answers(TYPE['tfw.plan'])) return null;
  try {
    const probe: Part[] = [
      [0, HEAD],
      [data.length - TAIL, TAIL],
    ];
    await client.stage(joinParts(data, probe), options);
    await retryBusy(client, () => client.call('tfw.plan', { mode }, options), options);
    const plan = await planned(client, options);
    if (plan.package !== data.length || plan.parts.length !== 8 * plan.count) return null;
    const parts = partsOf(plan.parts, data);
    return { count: plan.count, sent: parts && joinParts(data, parts) };
  } catch (error) {
    if (isXyfError(error) && error.status !== null) return null; // the OP-XY's own refusal
    throw error;
  }
}

/** The plan, once made: `busy` until then (mode 2 can read every stored file first). */
async function planned(client: Client, options: CallOptions) {
  for (let waited = 0; ; waited += 50) {
    try {
      return await client.call('tfw.plan', { mode: 0 }, options);
    } catch (error) {
      if (!isXyfError(error, 'busy') || waited >= 60_000) throw error;
      await client.pause(50, options.signal);
    }
  }
}

/** The file at path (size bytes), if it is a package in parts of data: what it must hold, else null. */
export async function storedParts(
  client: Client,
  path: string,
  size: number,
  data: Uint8Array,
  options: CallOptions,
): Promise<Uint8Array | null> {
  if (size < END) return null;
  const end = await client.readRange(path, size - END, END, options);
  if (end.length !== END) return null;
  const view = new DataView(end.buffer, end.byteOffset, END);
  const count = view.getUint32(4, true);
  if (view.getUint32(0, true) !== MAGIC || view.getUint32(8, true) !== data.length) return null;
  if (!count || count > MAX_PARTS || size < END + 8 * count) return null;
  const table = new Uint8Array(8 * count);
  for (let done = 0; done < table.length;) {
    const piece = await client.readRange(
      path,
      size - END - table.length + done,
      Math.min(1024, table.length - done),
      options,
    );
    if (!piece.length) return null;
    table.set(piece, done);
    done += piece.length;
  }
  const parts = partsOf(table, data);
  return parts && joinParts(data, parts);
}
