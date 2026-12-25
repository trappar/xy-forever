// The mod files an older Open-XY install left in /yaffs2/content/: found by path, size and SHA-256 against the list of
// what Open-XY published (clients/python/src/xy_forever/old_mod_files.json, scripts/gen/old_mod_files.py), and removed
// when asked. The one exception to "XY Forever deletes no file it didn't create" (docs/storage/old-mod-files.md). The same
// rules as clients/python/src/xy_forever/old_mods.py.
import type { CallOptions, Client, DirEntry } from './client.ts';
import { hex } from './client.ts';
import { orMissing } from './errors.ts';
import { infoValues, listPaths, storedKind } from './library.ts';
import { contentStateHead } from './native-json.ts';
import { CONTENT_STATE, CONTENT_STATE_OLD, LIBRARY_ROOT, XYF_ROOT } from './paths.ts';

/** old_mod_files.json: path in content/ -> each published version of the file, [bytes, 'sha256:' and its first 32 hex digits]. */
export interface OldModList {
  readonly files: Readonly<Record<string, readonly (readonly (string | number)[])[]>>;
}
/** Paths in content/. */
export interface OldMods {
  /** Exactly as Open-XY published them, and no firmware in the library has them. */
  readonly files: readonly string[];
  /** Mods' own folders with nothing in them. */
  readonly folders: readonly string[];
  /** How many files at the same paths hold something else: changed, so they stay. */
  readonly changed: number;
}

const CONTENT = '/yaffs2/content';
const NONE: OldMods = { files: [], folders: [], changed: 0 };
const NO_BYTES = new Uint8Array();
const parent = (path: string): string => path.slice(0, path.lastIndexOf('/'));

/** The files of library entry id, by its records; null when it starts with content/ as it is, or one is damaged. */
function ownPaths(id: string, manifest: Uint8Array, list: Uint8Array): string[] | null {
  try {
    const info = infoValues(manifest);
    const kind = storedKind(id, info['kind'] ?? '');
    if (kind === 'official') return []; // its files are never at a mod's paths (scripts/gen/old_mod_files.py)
    if (kind !== 'open-xy' && (kind === 'custom' || !info['content'])) return null;
    return listPaths(list).map(([, path]) => path);
  } catch {
    return null;
  }
}

/** Every path in content/ that a firmware in the library or the installed content has; null when it can't be known: a
 * firmware that starts with the files as they are, an unfinished content switch, a list that can't be read. */
async function neededContent(client: Client, options: CallOptions): Promise<Set<string> | null> {
  const needed = new Set<string>();
  const names = new Set((await client.listDir(XYF_ROOT, options)).map((e) => e.name));
  if (['job.json', 'job.json.old', CONTENT_STATE_OLD.slice(XYF_ROOT.length + 1)].some((name) => names.has(name)))
    return null;
  const record = await orMissing(client.readFile(CONTENT_STATE, options), null);
  if (record) {
    const head = contentStateHead(record);
    if (!head || head['state'] === 'switching') return null;
    const { files } = JSON.parse(new TextDecoder().decode(record)) as { files: [string, string?][] };
    for (const [path] of files) needed.add(path);
  }
  for (const entry of await orMissing(client.listDir(LIBRARY_ROOT, options), [])) {
    if (entry.kind !== 'folder') continue;
    const folder = `${LIBRARY_ROOT}/${entry.name}`;
    const has = new Set((await client.listDir(folder, options)).map((e) => e.name));
    if (!has.has('os.ldr')) continue; // no firmware: one cut short
    const read = (name: string) => (has.has(name) ? client.readFile(`${folder}/${name}`, options) : NO_BYTES);
    const paths = ownPaths(entry.name, await read('manifest.json'), await read('files.sha256'));
    if (!paths) return null;
    for (const path of paths) if (path.startsWith('content/')) needed.add(path.slice('content/'.length));
  }
  return needed;
}

/** The old mod files on the OP-XY. Lists the folders of known mods, and reads more only when one is there; the OP-XY
 * hashes a file only when its path and size match. */
export async function findOldMods(client: Client, list: OldModList, options: CallOptions = {}): Promise<OldMods> {
  const folders = new Set(Object.keys(list.files).map(parent));
  const found: { path: string; size: number }[] = [];
  const empty: string[] = [];
  const read = async (folder: string): Promise<DirEntry[]> => {
    const entries = await orMissing(client.listDir(`${CONTENT}/${folder}`, options), []);
    for (const { kind, name, size } of entries)
      if (kind === 'file' && Object.hasOwn(list.files, `${folder}/${name}`))
        found.push({ path: `${folder}/${name}`, size });
    return entries;
  };
  for (const top of new Set([...folders].map((folder) => folder.split('/')[0]!)))
    for (const { kind, name } of await read(top)) {
      const folder = `${top}/${name}`;
      if (kind === 'folder' && folders.has(folder) && !(await read(folder)).length) empty.push(folder);
    }
  if (!found.length && !empty.length) return NONE;
  const needed = await neededContent(client, options);
  if (!needed) return NONE;
  const files: string[] = [];
  let changed = 0;
  for (const { path, size } of found) {
    if (needed.has(path)) continue;
    const same = list.files[path]!.filter(([bytes]) => bytes === size);
    const sha256 = same.length && hex(await client.fileSha256(`${CONTENT}/${path}`, size, options)).slice(0, 32);
    if (same.some(([, sha]) => sha === `sha256:${sha256}`)) files.push(path);
    else changed += 1;
  }
  return { files, folders: empty, changed };
}

/** Destructive: finds the old mod files again and deletes them, then the mods' own folders left empty. Each step
 * leaves a state this finds and finishes when run again. Resolves with what went. */
export async function removeOldMods(
  client: Client,
  list: OldModList,
  { onProgress, ...options }: CallOptions & { onProgress?: (done: number, total: number) => void } = {},
): Promise<OldMods> {
  const old = await findOldMods(client, list, options);
  for (const [i, path] of old.files.entries()) {
    await orMissing(client.deleteFile(`${CONTENT}/${path}`, options), null);
    onProgress?.(i + 1, old.files.length);
  }
  const own = new Set([...old.folders, ...old.files.map(parent).filter((folder) => folder.includes('/'))]);
  if ([...own].some((folder) => folder.startsWith('aux_presets/'))) own.add('aux_presets'); // Open-XY's too: stock has none
  const gone: string[] = [];
  for (const folder of own) {
    if ((await orMissing(client.listDir(`${CONTENT}/${folder}`, options), [])).length) continue;
    await orMissing(client.removeDir(`${CONTENT}/${folder}`, options), null);
    gone.push(folder);
  }
  return { ...old, folders: gone };
}
