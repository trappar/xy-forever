// Content packs: the sound packs on the OP-XY as its Sound packs page lists them, and the changes to them. A
// pack is one of (target/content/pack_plan.hpp): a .tfw in xy-forever/inbox/ not imported yet (its file name is its name
// until then), retained (xy-forever/packs/<folder>/, off) or enabled (content/dlc/<folder>/, on), each with our records
// in xy-forever/pack-records/<folder>/; or found: in content/dlc/ without our records (put there by teenage
// engineering's updater), on until turned off. Packs are global: the same whatever firmware boots.
//
// A change is saved at once as the device's Sound packs page saves one (config.set: the names turned on, the
// delete marks, the found packs turned off) and the next start applies it. A .tfw sent here lands in the inbox and is
// imported at the next start.
import { hex } from './client.ts';
import type { CallOptions, Client, DirEntry, TransferOptions } from './client.ts';
import { sendAside } from './aside.ts';
import type { FileSender } from './aside.ts';
import { configGet, configSend, configSet } from './config.ts';
import type { SavedInputs } from './config.ts';
import { isXyfError, orMissing } from './errors.ts';
import type { PackInputs } from './mods-config.ts';
import { XYF_ROOT } from './paths.ts';

/** Where the packs that are on are. */
export const CONTENT_DLC = '/yaffs2/content/dlc';
const PACKS_ROOT = `${XYF_ROOT}/packs`;
const PACK_RECORDS = `${XYF_ROOT}/pack-records`;
import { INBOX, TFW_HEAD, firmwareInboxSupported, firmwarePreview, inboxHead, magic } from './firmware-tfw.ts';
const INBOX_FACTS = `${XYF_ROOT}/inbox-packs.json`;

export type PackWhere = 'inbox' | 'retained' | 'enabled' | 'found';

export interface ContentPack {
  /** Its name in the saved inputs: its folder, or its .tfw while in the inbox. */
  readonly id: string;
  /** As the OP-XY shows it: its manifest's name, else its folder or file. */
  readonly name: string;
  readonly where: PackWhere;
  /** The .tfw it was imported from ('' when not known). */
  readonly source: string;
  /** Unpacked bytes (a .tfw in the inbox not read yet: the file's own); null when not known. */
  readonly bytes: number | null;
}

/** The pack names the device takes (native-json.ts packNames): printable ASCII without / \ : , ", 1 to 63 bytes, not
 * ending in . or a space. */
export function packNameRefusal(name: string): string | null {
  if (/bootloader/i.test(name)) return 'The OP-XY skips pack names containing bootloader.';
  if (!name || name.length > 63) return 'A pack file name has 1 to 63 characters.';
  if (!/^[\x20-\x7e]+$/.test(name) || /[/\\:,"]/.test(name)) return 'A pack file name holds plain letters and digits.';
  if (/[. ]$/.test(name)) return 'A pack file name does not end in a dot or a space.';
  return null;
}

export { TFW_HEAD };

/**
 * Why data's first bytes (at least TFW_HEAD of them) are not a sound pack, or null: teenage engineering's package
 * header (babecafe, then beefcafe at 0x40; or beefcafe alone), and not an OS firmware (kind byte 0x44 = 1, which the
 * OP-XY leaves for its firmware list). The import checks the rest, its signature included, at the next start.
 */
export function packRefusal(head: Uint8Array): string | null {
  const outer = magic(head, 0, 0xba, 0xbe) && magic(head, 0x40, 0xbe, 0xef);
  if (!outer && !magic(head, 0, 0xbe, 0xef)) return "it isn't a teenage engineering .tfw package.";
  if (outer && head[0x44] === 1) return "it's an OP-XY OS update, not a sound pack.";
  if (head.length < (outer ? 0x80 : 0x40) + 0x9c + 32) return 'it is cut short.';
  return null;
}

/** The first 16 hex digits of the ciphertext SHA-256 a .tfw's header declares (inbox-packs.json's id), or null. */
export function tfwIdentity(head: Uint8Array): string | null {
  const base =
    magic(head, 0, 0xba, 0xbe) && magic(head, 0x40, 0xbe, 0xef) ? 0x80 : magic(head, 0, 0xbe, 0xef) ? 0x40 : 0;
  if (!base || head.length < base + 0x9c + 32) return null;
  return hex(head.subarray(base + 0x9c, base + 0x9c + 8));
}

const list = (client: Client, path: string, options: CallOptions): Promise<DirEntry[]> =>
  orMissing(client.listDir(path, options), []);

async function readJson(client: Client, path: string, options: CallOptions): Promise<Record<string, unknown> | null> {
  try {
    const value: unknown = JSON.parse(new TextDecoder().decode(await client.readFile(path, options)));
    return value !== null && typeof value === 'object' && !Array.isArray(value)
      ? (value as Record<string, unknown>)
      : null;
  } catch (error) {
    if (isXyfError(error, 'not_found') || error instanceof SyntaxError) return null;
    throw error;
  }
}

const text = (value: unknown): string => (typeof value === 'string' ? value : '');
const count = (value: unknown): number | null =>
  typeof value === 'number' && Number.isInteger(value) && value >= 0 ? value : null;

/** Unpacked bytes of a found pack (in content/dlc without our records): every folder below it is listed, up to several
 * seconds for a large one. */
export const foundPackBytes = (client: Client, folder: string, options: CallOptions = {}): Promise<number> =>
  treeBytes(client, `${CONTENT_DLC}/${folder}`, options);

/** The bytes under a folder, every file below it counted. */
async function treeBytes(client: Client, path: string, options: CallOptions): Promise<number> {
  let total = 0;
  for (const entry of await list(client, path, options))
    total += entry.kind === 'folder' ? await treeBytes(client, `${path}/${entry.name}`, options) : entry.size;
  return total;
}

interface InboxFact {
  readonly id: string;
  readonly size: number;
  readonly folder: string;
  readonly name: string;
  readonly bytes: number;
}

async function inboxFacts(client: Client, options: CallOptions): Promise<InboxFact[]> {
  const record = await readJson(client, INBOX_FACTS, options);
  const packs = record?.['packs'];
  if (!Array.isArray(packs)) return [];
  return packs.flatMap((p: unknown) => {
    if (p === null || typeof p !== 'object') return [];
    const f = p as Record<string, unknown>;
    return [
      {
        id: text(f['id']),
        size: count(f['size']) ?? -1,
        folder: text(f['folder']),
        name: text(f['name']),
        bytes: count(f['bytes']) ?? 0,
      },
    ];
  });
}

/** A folder pack: its records (ours) and its manifest's name. */
async function folderPack(
  client: Client,
  root: string,
  folder: string,
  enabled: boolean,
  { foundBytes = true, ...options }: ReadPacksOptions,
) {
  const record = await readJson(client, `${PACK_RECORDS}/${folder}/xyf-pack.json`, options);
  const manifest = await readJson(client, `${root}/${folder}/manifest.json`, options);
  const name = text(manifest?.['name']) || folder;
  if (!record) {
    if (!enabled) return null; // a retained folder without records is not usable
    return {
      id: folder,
      name,
      where: 'found',
      source: '',
      bytes: foundBytes ? await treeBytes(client, `${root}/${folder}`, options) : null,
    };
  }
  return {
    id: folder,
    name,
    where: enabled ? 'enabled' : 'retained',
    source: text(record['source']),
    bytes: count(record['bytes']),
  } satisfies ContentPack;
}

/** Whether an inbox file is one the OP-XY's pack scan counts (usb_menu_pack_import.cpp pack_import_name). */
const inboxPackFile = (entry: DirEntry): boolean =>
  entry.kind === 'file' && /\.tfw$/i.test(entry.name) && packNameRefusal(entry.name) === null;

/** Before 1.49 even an OS update counted against the sound pack limit. */
async function heldPacks(
  client: Client,
  packs: readonly ContentPack[],
  inbox: readonly DirEntry[],
  options: CallOptions,
) {
  let count = packs.filter((p) => p.where !== 'inbox').length;
  for (const file of inbox.filter(inboxPackFile)) {
    const head = await inboxHead(client, file, options);
    if (head && !(firmwareInboxSupported(client) && firmwarePreview(head))) count++;
  }
  return count;
}

/** The packs listPacks lists, and how many the OP-XY counts against its limit (held: at least as many). */
export interface PackList {
  readonly packs: ContentPack[];
  readonly held: number;
}

/**
 * Every sound pack on the OP-XY, as its Sound packs page lists them: content/dlc's and the retained ones by name, then the
 * inbox's .tfw files not imported yet. A .tfw whose pack is on the device already (imported from it, or the same
 * folder) is left out: the OP-XY removes it.
 */
export async function listPacks(client: Client, options: CallOptions = {}): Promise<ContentPack[]> {
  return (await readPacks(client, options)).packs;
}

export interface ReadPacksOptions extends CallOptions {
  /** false: a found pack's bytes stay null, for foundPackBytes to read when they are shown (default true). */
  readonly foundBytes?: boolean;
}

/** listPacks, with how many packs the OP-XY counts (held). */
export async function readPacks(client: Client, readOptions: ReadPacksOptions = {}): Promise<PackList> {
  const { foundBytes: _foundBytes, ...options } = readOptions;
  // (a .tfw just sent: the OP-XY reads it in a job of its own about a second later; each file command waits for it)
  const packs: ContentPack[] = [];
  for (const [root, enabled] of [
    [CONTENT_DLC, true],
    [PACKS_ROOT, false],
  ] as const)
    for (const entry of await list(client, root, options)) {
      if (entry.kind !== 'folder') continue;
      const pack = await folderPack(client, root, entry.name, enabled, readOptions);
      if (pack) packs.push(pack as ContentPack);
    }
  packs.sort((a, b) => a.name.localeCompare(b.name));
  const entries = await list(client, INBOX, options);
  const files = entries.filter(inboxPackFile);
  const facts = files.length ? await inboxFacts(client, options) : [];
  const inbox: ContentPack[] = [];
  let held = packs.length;
  for (const file of files) {
    const head = await inboxHead(client, file, options);
    if (!head || (firmwareInboxSupported(client) && firmwarePreview(head))) continue;
    held++;
    if (packs.some((p) => p.source === file.name)) continue;
    if (packRefusal(head)) continue; // an OS update or not a package: never a pack
    const identity = tfwIdentity(head);
    const fact = facts.find((f) => f.id === identity && f.size === file.size);
    if (fact?.folder && packs.some((p) => p.id === fact.folder)) continue;
    inbox.push({
      id: file.name,
      name: fact?.name || fact?.folder || file.name.replace(/\.tfw$/i, ''),
      where: 'inbox',
      source: file.name,
      bytes: fact?.bytes || file.size,
    });
  }
  return { packs: [...packs, ...inbox.sort((a, b) => a.name.localeCompare(b.name))], held };
}

const named = (list: readonly string[] | null | undefined, pack: ContentPack): boolean =>
  !!list && (list.includes(pack.id) || (!!pack.source && list.includes(pack.source)));

/** Whether a pack is on as saved (the next start's): found packs unless turned off; nothing saved yet, the packs in
 * content/dlc; else those the saved list names (mods_io pack_wanted, pack_found_off). */
export function packOn(pack: ContentPack, inputs: PackInputs | null): boolean {
  if (pack.where === 'found') return !named(inputs?.off, pack);
  if (!inputs || inputs.on === null) return pack.where === 'enabled';
  return named(inputs.on, pack);
}

/** Whether a pack (or a firmware, by its library id) is marked for deletion. */
export const packMarked = (pack: Pick<ContentPack, 'id' | 'source'>, inputs: PackInputs | null): boolean =>
  named(inputs?.deleted, pack as ContentPack);

export type PackChange = 'on' | 'off' | 'delete' | 'keep';

/**
 * The saved pack inputs after one change to pack (packs: every pack listed now, so that the first saved list keeps
 * what is on as it is). on and off name a pack by its id (a found one in the off list); delete marks it, keep takes
 * the mark away (its on or off stays as saved). Pure: savePackChange sends it.
 */
export function changedInputs(
  inputs: PackInputs | null,
  packs: readonly ContentPack[],
  pack: Pick<ContentPack, 'id' | 'source' | 'where'>,
  change: PackChange,
): PackInputs {
  const p = pack as ContentPack;
  const without = (list: readonly string[]) => list.filter((n) => n !== p.id && (!p.source || n !== p.source));
  let on = inputs?.on ?? null;
  let off = inputs?.off ?? [];
  let deleted = inputs?.deleted ?? [];
  if (change === 'on' || change === 'off') {
    if (p.where === 'found') off = change === 'off' ? [...without(off), p.id] : without(off);
    else {
      on ??= packs.filter((q) => q.where !== 'found' && packOn(q, inputs)).map((q) => q.id);
      on = change === 'on' ? [...without(on), p.id] : without(on);
    }
  } else if (change === 'delete') deleted = [...without(deleted), p.id];
  else deleted = without(deleted);
  return { on, deleted, ...(off.length ? { off } : {}) };
}

/** Saves inputs as the packs to apply at the next start, the saved mods and Mod memory kept as they are; untilWritten
 * false: resolved once the device took them (config.get reports them at once), not once it wrote them. */
async function savePackInputs(
  client: Client,
  saved: SavedInputs,
  packs: PackInputs,
  options: CallOptions & { untilWritten?: boolean; sent?: string | undefined } = {},
): Promise<void> {
  const { untilWritten = true, sent, ...call } = options;
  const request = { unverified: saved.unverified, packs, sent };
  if (untilWritten) await configSet(client, request, call);
  else await configSend(client, request, call);
}

/** One change to a pack (or a firmware's delete mark, pack: its library id), read and saved at once; the next start
 * applies it. Resolves with the pack inputs saved (untilWritten false: once the device took them, not wrote them). */
export function savePackChange(
  client: Client,
  pack: Pick<ContentPack, 'id' | 'source' | 'where'>,
  change: PackChange,
  packs: readonly ContentPack[],
  options: CallOptions & { untilWritten?: boolean } = {},
): Promise<PackInputs> {
  return savePackChanges(client, [{ pack, change }], packs, options);
}

/** Several changes, in order, on the saved inputs as read now, saved in one config.set (as savePackChange). */
export async function savePackChanges(
  client: Client,
  changes: readonly { pack: Pick<ContentPack, 'id' | 'source' | 'where'>; change: PackChange }[],
  packs: readonly ContentPack[],
  options: CallOptions & { untilWritten?: boolean } = {},
): Promise<PackInputs> {
  const { untilWritten: _wait, ...call } = options;
  const saved = await configGet(client, call);
  const inputs = changes.reduce<PackInputs>(
    (now, { pack, change }) => changedInputs(now, packs, pack, change),
    saved.packs,
  );
  await savePackInputs(client, saved, inputs, options);
  return inputs;
}

/** Why a pack can't be added once the OP-XY holds limit (SavedInputs.packLimit; the site's Sound packs page says it too). */
export const packsFullText = (limit: number): string =>
  `${limit} sound packs are on your OP-XY: the most it holds. To add another, delete one: it goes the next time your OP-XY starts.`;

/**
 * Sends a .tfw sound pack to the inbox (its file name, as given: a pack name), refused before anything is sent when
 * data is not one, the name is taken there, a pack on the OP-XY was imported from a file of that name or the OP-XY
 * holds all it can already (packs: listPacks's, counted with the inbox as it is now); then saves it turned on, so the
 * next start imports it and turns it on.
 * sender: the file goes that way (MTP), checked by hash; serial when it fails. untilWritten false: resolved once the
 * device took the saved inputs, not once it wrote them (its quiet moment, about 2 s later), as savePackChange.
 */
export async function sendPack(
  client: Client,
  data: Uint8Array,
  fileName: string,
  packs: readonly ContentPack[],
  options: TransferOptions & { sender?: FileSender | undefined; untilWritten?: boolean } = {},
): Promise<void> {
  const { sender, untilWritten = true, ...transfer } = options;
  const why = packNameRefusal(fileName) ?? packRefusal(data.subarray(0, TFW_HEAD));
  if (why) throw new Error(`${fileName}: ${why}`);
  if (!/\.tfw$/i.test(fileName)) throw new Error(`${fileName}: a sound pack is a .tfw file.`);
  const inbox = await list(client, INBOX, transfer);
  if (inbox.some((e) => e.name.toLowerCase() === fileName.toLowerCase()))
    throw new Error(`${fileName} is on your OP-XY already: it is imported at the next start.`);
  const { onProgress: _progress, onCheck: _check, ...call } = transfer;
  const saved = await configGet(client, call);
  // a pack imported from a file of this name: the OP-XY would remove the copy unread (pack_plan.hpp duplicate_of)
  const imported = packs.find((p) => p.where !== 'inbox' && p.source === fileName && !packMarked(p, saved.packs));
  if (imported) throw new Error(`${fileName} is on your OP-XY already, as ${imported.name}.`);
  if ((await heldPacks(client, packs, inbox, call)) >= saved.packLimit) throw new Error(packsFullText(saved.packLimit));
  const path = `${INBOX}/${fileName}`;
  if (!sender || !(await sendAside(client, sender, path, data, transfer))) await client.writeFile(path, data, transfer);
  const added: ContentPack = { id: fileName, name: fileName, where: 'inbox', source: fileName, bytes: data.length };
  // a pack imported from a file of this name and marked for deletion: the new copy keeps it (the mark goes), and the
  // next start finds the new copy is that pack (pack_plan.hpp duplicate) and removes it from the inbox
  // read again: a pack switched on the OP-XY while this was sent stays as it is
  const now = await configGet(client, call);
  let inputs = now.packs;
  for (const pack of packs)
    if (pack.source === fileName && packMarked(pack, inputs)) inputs = changedInputs(inputs, packs, pack, 'keep');
  const on = changedInputs(inputs, [...packs, added], added, 'on');
  await savePackInputs(client, now, on, { ...call, untilWritten, sent: fileName });
}

/** What the OP-XY made of a .tfw sendPack just sent: a new pack, imported at the next start; one on the OP-XY already
 * (name: that pack's, '' when not known), whose copy it removes; or unknown: its check did not end in time. */
export type SentPack = { readonly outcome: 'new' | 'unknown' } | { readonly outcome: 'already'; readonly name: string };

/** The pause between sentPack's reads, and how many it makes (about 20 s). */
const SENT_PAUSE_MS = 500;
const SENT_READS = 40;

/**
 * What the OP-XY's own check made of a .tfw sendPack just sent (data, fileName; packs: listPacks's from before). The
 * menu reads the pack's folder from it (each unread .tfw in the inbox in turn, a second or so each) and keeps it in
 * inbox-packs.json (usb_menu_pack_list.cpp content_peeked); a copy of a pack on the OP-XY already (the same folder) it
 * then removes from the inbox (usb_menu_pack_list_save.cpp content_drop). Read until either shows: the copy gone, or
 * its folder known. For a background check, keep just the first TFW_HEAD bytes and the full file size.
 */
export async function sentPack(
  client: Client,
  data: Uint8Array | { head: Uint8Array; size: number },
  fileName: string,
  packs: readonly ContentPack[],
  options: CallOptions = {},
): Promise<SentPack> {
  const { head, size } = 'head' in data ? data : { head: data.subarray(0, TFW_HEAD), size: data.length };
  const identity = tfwIdentity(head);
  const installed = (folder: string) => packs.find((p) => p.where !== 'inbox' && p.id === folder);
  for (let read = 0; read < SENT_READS; read++) {
    if (read) await client.pause(SENT_PAUSE_MS, options.signal);
    const inbox = await list(client, INBOX, options);
    const facts = await inboxFacts(client, options);
    const fact = facts.find((f) => f.id === identity && f.size === size);
    if (!inbox.some((e) => e.name === fileName)) {
      const folder = fact?.folder ?? '';
      return { outcome: 'already', name: installed(folder)?.name ?? (fact?.name || folder) };
    }
    if (!fact) continue; // not read yet
    if (!fact.folder) return { outcome: 'new' }; // it can't read it: the next start's import says why
    const pack = installed(fact.folder);
    if (pack) return { outcome: 'already', name: pack.name };
    // another .tfw in the inbox holds the same pack: one of the two goes, wait for which
    const other = inbox.some(
      (e) => e.name !== fileName && facts.some((f) => f !== fact && f.folder === fact.folder && f.size === e.size),
    );
    if (!other) return { outcome: 'new' };
  }
  return { outcome: 'unknown' };
}
