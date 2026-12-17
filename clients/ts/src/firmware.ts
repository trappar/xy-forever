// Custom firmware: a bare os.ldr added to the firmware library as an entry of kind `user`, which the OP-XY boots as it
// is (no content, pack or mod steps while it is the selected firmware: docs/storage/packages.md). Added under a new
// name, or replacing the bytes of one added before (its name and id kept). One package transaction, as every
// library write (package-store.ts): staged in tmp/, checked, renamed into place.
import { sha256 } from './client.ts';
import type { CallOptions, Client, TransferOptions } from './client.ts';
import { LIBRARY_ROOT, libraryBases } from './mods.ts';
import { nativePackageDocument } from './native-json.ts';
import { parseManifest } from './package-manifest.ts';
import { packageTransaction } from './package-store.ts';
import { crc32 } from './v1.ts';
import { isXyfError } from './errors.ts';

/** The kind of a library entry added here. */
export const USER_KIND = 'user';
/** The largest image the OP-XY recognises as an LDR image (target/xyf_recognise.cpp). */
const MAX_FIRMWARE = 16 * 1024 * 1024;

/**
 * Why data is not an OP-XY firmware image, or null: the first block as the OP-XY recognises a dropped LDR image
 * (target/xyf_recognise.cpp, docs/storage/packages.md): its 16 bytes XOR to 0, byte 3 is 0xad, flags 0x5004, count 0,
 * and its length word is the file's size less 16; 32 bytes to 16 MiB. Nothing else is checked: what the firmware does
 * is the owner's choice.
 */
export function firmwareRefusal(data: Uint8Array): string | null {
  if (data.length < 32 || data.length > MAX_FIRMWARE) return 'an OP-XY firmware is 32 bytes to 16 MiB.';
  const view = new DataView(data.buffer, data.byteOffset, 16);
  const sum = data.subarray(0, 16).reduce((x, b) => x ^ b, 0);
  if (data[3] !== 0xad || sum !== 0 || view.getUint16(0, true) !== 0x5004 || view.getUint32(8, true) !== 0)
    return 'it does not start as one does.';
  if (view.getUint32(12, true) !== data.length - 16) return 'it is not the size it says it is: is the file cut?';
  return null;
}

/** Why name cannot be a firmware's name, or null: as manifest.json holds it, 1 to 47 printable ASCII characters, no =. */
export function nameRefusal(name: string): string | null {
  if (!name.trim()) return 'Give the firmware a name.';
  if (name.length > 47) return 'A name has at most 47 characters.';
  if (!/^[\x20-\x7e]+$/.test(name) || name.includes('=')) return 'A name holds plain letters, digits and signs (no =).';
  if (name !== name.trim()) return 'A name does not start or end with a space.';
  return null;
}

/** A new entry's id from its name: `user-` and the name's letters and digits, made unique among taken. */
export function userId(name: string, taken: Iterable<string>): string {
  const used = new Set(taken);
  const slug =
    name
      .toLowerCase()
      .replace(/[^a-z0-9]+/g, '-')
      .replace(/^-+|-+$/g, '')
      .slice(0, 22)
      .replace(/-+$/, '') || 'firmware';
  for (let n = 1; ; ++n) {
    const id = `user-${slug}${n === 1 ? '' : `-${n}`}`;
    if (!used.has(id)) return id;
  }
}

const hex = (bytes: Uint8Array): string => [...bytes].map((b) => b.toString(16).padStart(2, '0')).join('');

/** The entry's files: os.ldr, its manifest.json (kind user) and files.sha256 listing both. */
export async function firmwareFiles(data: Uint8Array, name: string): Promise<Map<string, Uint8Array>> {
  const manifest = nativePackageDocument({
    type: 'firmware',
    name,
    kind: USER_KIND,
    bytes: String(data.length),
    crc32: (crc32(data) >>> 0).toString(16).padStart(8, '0'),
    sha256: hex(await sha256(data)),
  });
  parseManifest(manifest, 'manifest.json');
  const files = new Map<string, Uint8Array>([
    ['manifest.json', manifest],
    ['os.ldr', data],
  ]);
  let list = '';
  for (const path of [...files.keys()].sort()) list += `${hex(await sha256(files.get(path)!))}  ${path}\n`;
  files.set('files.sha256', new TextEncoder().encode(list));
  return files;
}

export type FirmwareTarget = { name: string } | { replace: string };
export interface AddedFirmware {
  id: string;
  name: string;
  replaced: boolean;
}

/**
 * Adds data (an os.ldr) to the library: under a new name, or replacing an entry added here before (`replace`: its id;
 * its name kept). Refused, before anything is written, for an image that is not one, a name already in the library
 * or a replace of an entry not added here. onProgress: the os.ldr's bytes sent.
 */
export async function addFirmware(
  client: Client,
  data: Uint8Array,
  target: FirmwareTarget,
  options: TransferOptions = {},
): Promise<AddedFirmware> {
  const why = firmwareRefusal(data);
  if (why) throw new Error(`Not an OP-XY firmware: ${why}`);
  const entries = await libraryBases(client, options);
  let id: string, name: string;
  if ('replace' in target) {
    const entry = entries.find((e) => e.id === target.replace);
    if (!entry || entry.kind !== USER_KIND) throw new Error('Only a firmware added here can be replaced.');
    ({ id, name } = entry);
  } else {
    name = target.name;
    const refused = nameRefusal(name);
    if (refused) throw new Error(refused);
    if (entries.some((e) => e.name.toLowerCase() === name.toLowerCase()))
      throw new Error(`Your OP-XY has a firmware named ${name} already: replace it, or choose another name.`);
    const folders = await client.listDir(LIBRARY_ROOT, options).catch((error: unknown) => {
      if (isXyfError(error, 'not_found')) return [];
      throw error;
    });
    id = userId(
      name,
      folders.map((e) => e.name),
    );
  }
  const files = await firmwareFiles(data, name);
  const { onProgress, ...call } = options;
  const progress =
    onProgress && ((done: number, total: number | null) => total === data.length && onProgress(done, total));
  await packageTransaction(client, { ...call, onProgress: progress } as CallOptions, (session) =>
    session.publish(`${LIBRARY_ROOT}/${id}`, files),
  );
  return { id, name, replaced: 'replace' in target };
}
