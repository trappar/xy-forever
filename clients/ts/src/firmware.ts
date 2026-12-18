// Custom firmware: a bare os.ldr added to the firmware library as an entry of kind `user`, which the OP-XY boots as it
// is (no content switch or mod build while it is the selected firmware; content packs are global:
// docs/storage/packages.md). Added under a new name, or replacing the bytes of one added before, here or by
// `xyf dev --persist` (its name, id and source kept), and renamed.
// One package transaction, as every library write (package-store.ts): staged in tmp/, checked, renamed into place.
// The rules are xyf's (xy_forever/dev_entry.py): the same image check, size cap, library limit and entry files, byte
// for byte (test/firmware-parity.spec.ts).
import { sendAside } from './aside.ts';
import type { FileSender } from './aside.ts';
import { afterJob } from './busy.ts';
import { sha256 } from './client.ts';
import type { CallOptions, Client, TransferOptions } from './client.ts';
import { parseLdr, validateMemory } from './ldr.ts';
import type { Range } from './ldr.ts';
import { LIBRARY_ROOT, TMP_ROOT, infoValues, libraryBases, listPaths } from './mods.ts';
import type { BaseEntry } from './mods.ts';
import { nativePackageDocument, nativePackageText } from './native-json.ts';
import { parseManifest } from './package-manifest.ts';
import { packageTransaction, withFileSession } from './package-store.ts';
import { crc32 } from './v1.ts';
import { isXyfError } from './errors.ts';

/** The kind of a library entry added here. */
const USER_KIND = 'user';
/** The largest os.ldr the OP-XY boots from its library (target/file_boot.cpp admit; dev_entry.MAX_IMAGE). */
export const MAX_IMAGE = 0x7e0000 - 512;
/** Library entries (xyf_library.hpp max_entries; dev_entry.LIBRARY_MAX): a new one is refused at this many. */
export const LIBRARY_MAX = 16;
/** Where an image must start (dev_entry.ENTRY_POINT). */
export const ENTRY_POINT = 0x11a00000;
/** target/cold.cpp's cold policy in the product build, as dev_entry.ALLOWED and dev_entry.PROTECTED hold it. */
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
  [0x8ab00000, 0x8ab84000],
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

/** An entry added here or by `xyf dev --persist` (kind user or open-xy, never the one-shot xyf-dev): one the website
 * can replace. */
export const replaceable = (entry: BaseEntry): boolean =>
  (entry.kind === USER_KIND || entry.kind === 'open-xy') && entry.id !== DEV_ENTRY;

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

/** The entry's files: os.ldr, its manifest.json (kind user; source kept on a replace) and files.sha256 listing both:
 * what dev_entry.entry_files writes for the same image and name. */
export async function firmwareFiles(data: Uint8Array, name: string, source = ''): Promise<Map<string, Uint8Array>> {
  const digest = hex(await sha256(data));
  const manifest = nativePackageDocument({
    type: 'firmware',
    name,
    version: digest.slice(0, 12),
    kind: USER_KIND,
    bytes: String(data.length),
    crc32: (crc32(data) >>> 0).toString(16).padStart(8, '0'),
    sha256: digest,
    source: source || undefined,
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

/**
 * The library's entry folders, once name is checked: refused when it is not a firmware's name, or another entry (but
 * the one with id self) has it, case aside: every entry's manifest name, assembled mod sets included, as xyf dev
 * --persist checks its slot's (dev_persist.spare).
 */
async function freeName(client: Client, name: string, self: string, options: CallOptions) {
  const instead = self ? 'choose another name' : 'replace it, or choose another name';
  const refused = nameRefusal(name);
  if (refused) throw new Error(refused);
  const folders = (
    await client.listDir(LIBRARY_ROOT, options).catch((error: unknown) => {
      if (isXyfError(error, 'not_found')) return [];
      throw error;
    })
  ).filter((e) => e.kind === 'folder');
  for (const folder of folders) {
    if (folder.name === self) continue;
    const taken = await client
      .readFile(`${LIBRARY_ROOT}/${folder.name}/manifest.json`, options)
      .then((record) => infoValues(record)['name'] ?? '')
      .catch((error: unknown) => {
        if (isXyfError(error, 'not_found') || !isXyfError(error)) return ''; // no manifest, or one that is not one
        throw error;
      });
    if (taken.toLowerCase() === name.toLowerCase())
      throw new Error(`Your OP-XY has a firmware named ${taken} already: ${instead}.`);
  }
  return folders;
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
  // a change just saved: the OP-XY's job writing it ends first (busy until then)
  const entry = (await afterJob(client, () => libraryBases(client, options), options)).find((e) => e.id === id);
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
  // session's scratch folders so that its sweep leaves them; then, in the session, the two records and one rename.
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
        if (!(await session.write(`${staged}/${path}`, data)) && !(await session.holds(`${staged}/${path}`, data)))
          throw new Error(`package read-back differs: ${path}`);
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

/**
 * Adds data (an os.ldr) to the library: under a new name, or replacing an entry added before (`replace`: its id; its
 * name and source kept). Refused, before anything is written, for an image that is not one, a name already in the
 * library (case aside: every entry's manifest name, as dev_persist.spare checks) or kept for xyf, a full library, or a replace of an entry that is not replaceable. onProgress:
 * the os.ldr's bytes sent. sender: the os.ldr goes that way (MTP), checked by hash, then moved into the package;
 * serial when it fails.
 */
export async function addFirmware(
  client: Client,
  data: Uint8Array,
  target: FirmwareTarget,
  { sender, ...options }: TransferOptions & { sender?: FileSender | undefined } = {},
): Promise<AddedFirmware> {
  const why = firmwareRefusal(data);
  if (why) throw new Error(`Not an OP-XY firmware: ${why}`);
  let id: string,
    name: string,
    source = '';
  if ('replace' in target) {
    const entry = (await libraryBases(client, options)).find((e) => e.id === target.replace);
    if (!entry || !replaceable(entry)) throw new Error('Only a firmware added before can be replaced.');
    ({ id, name, source } = entry);
  } else {
    name = target.name;
    const folders = await freeName(client, name, '', options);
    if (folders.length >= LIBRARY_MAX)
      throw new Error(
        `Your OP-XY has ${LIBRARY_MAX} firmwares, as many as it holds: delete one on its Firmware page, or replace one.`,
      );
    id = userId(
      name,
      folders.map((e) => e.name),
    );
  }
  const files = await firmwareFiles(data, name, source);
  const { onProgress, ...call } = options;
  const progress =
    onProgress && ((done: number, total: number | null) => total === data.length && onProgress(done, total));
  // Sent beside serial first, into a folder of tmp/ that no sweep takes, and moved into the package in its session.
  const aside = sender && `${TMP_ROOT}/mtp-${hex(crypto.getRandomValues(new Uint8Array(8)))}`;
  const moved =
    aside && (await sendAside(client, sender, `${aside}/os.ldr`, data, { ...call, onProgress: progress }))
      ? new Map([['os.ldr', `${aside}/os.ldr`]])
      : undefined;
  try {
    await packageTransaction(client, { ...call, onProgress: progress } as CallOptions, (session) =>
      session.publish(`${LIBRARY_ROOT}/${id}`, files, moved),
    );
  } finally {
    if (aside) {
      if (moved) await client.deleteFile(`${aside}/os.ldr`, call).catch(() => {}); // still there if never moved in
      await client.removeDir(aside, call).catch(() => {});
    }
  }
  return { id, name, replaced: 'replace' in target };
}
