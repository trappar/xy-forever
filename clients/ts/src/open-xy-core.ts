// Open-XY's core as a file of its own, /yaffs2/open-xy/core.xymod: one package of kind `core` beside modules/ and
// settings.json, made for one firmware number (its manifest's `firmware`). The os.ldr of such a build only starts it: with
// no core, or one for another number, it stops at its boot screen. Open-XY owns the format (its docs/core.md). The same
// rules as clients/python/src/xy_forever/open_xy_core.py (test/open-xy-core.spec.ts).
import { hex, sha256 } from './client.ts';
import type { CallOptions, Client, TransferOptions } from './client.ts';
import { orMissing } from './errors.ts';
import { libraryBases } from './library.ts';
import { headManifest, readHead } from './open-xy-installed.ts';
import { readPackage } from './open-xy-mods.ts';
import type { Json } from './open-xy-mods.ts';
import { OPEN_XY_ROOT } from './paths.ts';

const CORE = `${OPEN_XY_ROOT}/core.xymod`;
const KIND = 'core';
/** What manifest.json's `core` holds. */
const MAX_FIRMWARE_NUMBER = 65535;

export interface CoreFacts {
  readonly version: string;
  /** The firmware number it was made for. */
  readonly firmware: number;
}
export interface OpenXyCore extends CoreFacts {
  readonly data: Uint8Array;
}

/** value (from JSON) as a firmware number, or null. */
export const firmwareNumber = (value: unknown): number | null =>
  Number.isInteger(value) && (value as number) >= 1 && (value as number) <= MAX_FIRMWARE_NUMBER
    ? (value as number)
    : null;

/** What a core's manifest says of it; null: it is no core's. */
function coreFacts(manifest: Json): CoreFacts | null {
  const firmware = firmwareNumber(manifest['firmware']);
  if (manifest['kind'] !== KIND || manifest['id'] !== KIND || firmware === null) return null;
  const version = manifest['version'];
  return { version: typeof version === 'string' ? version : '', firmware };
}

/** The core in data, a whole .xymod package, or why it is none. */
export function readCore(data: Uint8Array): OpenXyCore | { why: string } {
  const read = readPackage(data);
  if ('why' in read) return read;
  if (read.manifest['kind'] !== KIND) return { why: "it is a mod, not Open-XY's core" };
  const facts = coreFacts(read.manifest);
  return facts ? { ...facts, data } : { why: 'it is damaged (unreadable manifest)' };
}

/** Why core can't go on an OP-XY whose library has Open-XYs of these firmware numbers, or null. */
export function coreRefusal(core: Pick<OpenXyCore, 'firmware'>, numbers: readonly number[]): string | null {
  if (numbers.includes(core.firmware)) return null;
  if (!numbers.length) return 'no Open-XY in your library uses a core of its own: add the whole Open-XY .zip';
  const held = [...new Set(numbers)].sort((a, b) => a - b).join(' and ');
  return `it is for Open-XY firmware ${core.firmware} and yours is firmware ${held}: add the whole Open-XY .zip`;
}

/** Writes the core unless the OP-XY holds it already: whole under another name, then renamed over the old one in one
 * step (stream.ts), so a cut leaves the old core or the new one. */
export async function sendCore(client: Client, core: OpenXyCore, options: TransferOptions = {}): Promise<void> {
  const { onProgress, ...call } = options;
  const { data } = core;
  const held = (await orMissing(client.listDir(OPEN_XY_ROOT, call), [])).find((e) => e.name === 'core.xymod');
  const same =
    held?.kind === 'file' &&
    held.size === data.length &&
    hex(await client.fileSha256(CORE, data.length, call)) === hex(await sha256(data));
  if (!same) await client.writeFile(CORE, data, { ...call, onProgress });
}

/** A core.xymod on its own: replaces the one on the OP-XY. Refused, before anything is written, unless an Open-XY in the
 * library needs a core of its firmware number. */
export async function addCore(client: Client, core: OpenXyCore, options: TransferOptions = {}): Promise<void> {
  const { onProgress: _, ...call } = options;
  const why = coreRefusal(
    core,
    (await libraryBases(client, call)).flatMap((e) => e.core ?? []),
  );
  if (why) throw new Error(why);
  await sendCore(client, core, options);
}

/** The core on the OP-XY as its first bytes say; null without one, or when they can't be read. */
export async function installedCore(client: Client, options: CallOptions = {}): Promise<CoreFacts | null> {
  const file = (await orMissing(client.listDir(OPEN_XY_ROOT, options), [])).find((e) => e.name === 'core.xymod');
  const manifest =
    file?.kind === 'file' ? headManifest(await readHead(client, CORE, file.size, options), file.size) : null;
  return manifest && coreFacts(manifest);
}
