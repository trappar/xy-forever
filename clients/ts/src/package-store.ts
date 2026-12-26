// Host package transactions over the existing file service, session ABI 1.
import { busyCause, patient } from './busy.ts';
import type { Client, CallOptions, DirEntry, TransferOptions } from './client.ts';
import { isXyfError, orMissing } from './errors.ts';
import { LIBRARY_ROOT, TMP_ROOT, XYF_ROOT } from './paths.ts';
import { WORKSPACE_STATE_SCHEMA, parseRecord } from './native-json.ts';
const ROOT = XYF_ROOT,
  TMP = TMP_ROOT;

// An entry that is replaced is away between two renames, its old package `<id>.old` and the complete new one `<id>.new`
// beside it in the library (docs/storage/entry-swap.md). No firmware's id has a dot: the menu passes over both, but its
// blob collection reads their lists, and nothing sweeps them.
const SWAP = /^(.+)\.(?:old|new)$/;
/** The old package where clients up to 0.4.0 kept it, in tmp/; the new one is beside it, without `-old`. */
const EARLIER_SWAP = /^((?:pkg-v1|rename)-[0-9a-f]{16})-old$/;
/** How long reading the library waits for the package session a cut client left: the OP-XY ends it after 10 s. */
const ABANDONED_MS = 12_000;
const WORKSPACES = '/fat32/xy-forever/workspaces';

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

interface RemoteTree {
  files: Map<string, number>;
  dirs: string[];
  other: string[];
}
/** Every file below folder with its size, and every folder (parents first), relative; null when folder does not exist. */
async function remoteTree(client: Client, folder: string, options: CallOptions): Promise<RemoteTree | null> {
  const files = new Map<string, number>(),
    dirs: string[] = [],
    other: string[] = [],
    todo = [''];
  while (todo.length) {
    const rel = todo.shift()!;
    const entries = rel
      ? await client.listDir(`${folder}/${rel}`, options)
      : await orMissing(client.listDir(folder, options), null);
    if (!entries) return null;
    for (const e of entries) {
      const path = rel ? `${rel}/${e.name}` : e.name;
      if (e.kind === 'file') files.set(path, e.size);
      else if (e.kind === 'folder') {
        dirs.push(path);
        todo.push(path);
      } else other.push(path);
    }
  }
  return { files, dirs, other };
}

export class PackageSession {
  readonly client: Client;
  readonly options: CallOptions;
  readonly token = crypto.getRandomValues(new Uint8Array(32));
  /** recover put an entry back: what was read of the library before no longer holds. */
  recovered = false;
  constructor(client: Client, options: CallOptions) {
    this.client = client;
    this.options = options;
  }
  async command(action: number): Promise<void> {
    await this.client.call('package.session', { version: 1, action, token: this.token }, this.options);
  }
  /** send, asked again every 20 ms for up to a minute while the OP-XY is busy. */
  private patient<T>(send: () => Promise<T>, readMs = 60_000): Promise<T> {
    return patient(this.client, { readMs, pollMs: 20, signal: this.options.signal }, send);
  }
  /** Asked for again only once no other session is held: the OP-XY takes every package.session, a refused one too, as a
   * sign that the holder is there, so asking on would keep a cut client's for ever. job.status is none. */
  async acquire(readMs?: number): Promise<void> {
    let refused: unknown;
    await this.patient(async () => {
      if (refused && (await busyCause(this.client, this.options)) === 'session') throw refused;
      try {
        await this.command(0);
      } catch (error) {
        if (isXyfError(error, 'busy')) refused = error;
        throw error;
      }
    }, readMs);
  }
  async sweepScratch(): Promise<void> {
    const kept = await this.recover();
    for (const { kind, name } of await this.entries(TMP))
      if (kind === 'folder' && name.startsWith('pkg-v1-') && !kept.has(name)) await this.erase(`${TMP}/${name}`);
  }
  /**
   * Ends every replacement that was cut short: an entry that is away comes back, its new package if that is complete,
   * else the old one; then what is left of the swap goes. Returns the folders of tmp/ it can't tell the entry of, which
   * are not to be erased.
   */
  async recover(): Promise<Set<string>> {
    const library = new Set((await this.entries(LIBRARY_ROOT)).map(({ name }) => name));
    for (const id of new Set([...library].flatMap((name) => SWAP.exec(name)?.[1] ?? []))) {
      const target = `${LIBRARY_ROOT}/${id}`;
      await this.settle(target, library.has(id), `${target}.new`, `${target}.old`);
    }
    const kept = new Set<string>();
    for (const { name: old } of await this.entries(TMP)) {
      const next = EARLIER_SWAP.exec(old)?.[1];
      if (!next) continue;
      const id = await this.earlierId([`${TMP}/${old}`, `${TMP}/${next}`], library);
      if (!id || !(await this.settle(`${LIBRARY_ROOT}/${id}`, library.has(id), `${TMP}/${next}`, `${TMP}/${old}`)))
        kept.add(old).add(next);
    }
    return kept;
  }
  /** Ends one swap: false, and nothing erased, when the entry is away and neither package is whole. */
  private async settle(target: string, there: boolean, next: string, old: string): Promise<boolean> {
    if (!there) {
      const whole = (await this.completed(next, old)) ? next : (await this.completed(old, next)) ? old : null;
      if (!whole) return false;
      await this.rename(whole, target);
      this.recovered = true;
    }
    for (const left of [next, old]) await orMissing(this.erase(left), undefined);
    return true;
  }
  /** Whether folder has every file its list names, once those that xyf moves from one package to the other are back. */
  private async completed(folder: string, other: string): Promise<boolean> {
    const [files, list, others] = [
      await remoteTree(this.client, folder, this.options),
      await this.list(folder),
      new Map((await this.list(other)).map(([sha, path]) => [path, sha])),
    ];
    for (const [sha, path] of list)
      if (
        !files?.files.has(path) &&
        (others.get(path) !== sha || !(await this.move(`${other}/${path}`, `${folder}/${path}`)))
      )
        return false;
    return list.length > 0;
  }
  private async list(folder: string): Promise<[string, string][]> {
    const list = await this.text(`${folder}/files.sha256`);
    return [...list.matchAll(/^([0-9a-f]{64}) {2}(.+)$/gm)].map(([, sha, path]) => [sha!, path!]);
  }
  private async text(path: string): Promise<string> {
    await this.command(1);
    return new TextDecoder().decode(await orMissing(this.client.readFile(path, this.options), new Uint8Array()));
  }
  /**
   * The entry an earlier client's swap was of: the one its name gives, if that is in the library, or if it is missing
   * there and the OP-XY knows it (its saved setup, the open project's record or a parked project). Else null: a name
   * can have changed since.
   */
  private async earlierId(folders: readonly string[], library: ReadonlySet<string>): Promise<string | null> {
    for (const folder of folders) {
      const name = /"name":\s*"([^"\\]*)"/.exec(await this.text(`${folder}/manifest.json`))?.[1];
      if (!name) continue;
      const id = userId(name, []);
      if (library.has(id)) return id;
      for (const record of ['config.json', 'workspace-state.json'])
        if ((await this.text(`${ROOT}/${record}`)).includes(`"${id}"`)) return id;
      return (await this.entries(WORKSPACES)).some((entry) => entry.name === id) ? id : null;
    }
    return null;
  }
  async release(): Promise<void> {
    await this.command(2);
    await this.patient(() => this.client.listDir('/yaffs2', this.options));
  }
  async entries(path: string): ReturnType<Client['listDir']> {
    await this.command(1);
    return orMissing(this.client.listDir(path, this.options), []);
  }
  async mkdir(path: string): Promise<void> {
    await this.command(1);
    if (
      (await this.entries(path.substring(0, path.lastIndexOf('/')))).some(
        (entry) => entry.name === path.split('/').at(-1),
      )
    )
      return;
    await this.client.makeDir(path, this.options);
  }
  async scratch(): Promise<string> {
    await this.mkdir(TMP);
    const token = crypto.getRandomValues(new Uint8Array(8));
    const path = `${TMP}/pkg-v1-${[...token].map((value) => value.toString(16).padStart(2, '0')).join('')}`;
    await this.mkdir(path);
    return path;
  }
  async write(path: string, data: Uint8Array, onProgress?: TransferOptions['onProgress']): Promise<void> {
    await this.command(1);
    const options: TransferOptions = onProgress ? { ...this.options, onProgress } : this.options;
    await this.client.writeFile(path, data, options);
  }
  private async rename(source: string, target: string): Promise<void> {
    await this.command(1);
    await this.client.renamePath(source, target, this.options);
  }
  /** True: source renamed to target; false: it could not be (sent instead). */
  async move(source: string, target: string): Promise<boolean> {
    await this.command(1);
    return this.client.renamePath(source, target, this.options).then(
      () => true,
      () => false,
    );
  }
  async erase(path: string): Promise<void> {
    for (const entry of await this.entries(path)) {
      const child = `${path}/${entry.name}`;
      if (entry.kind === 'folder') await this.erase(child);
      else if (entry.kind === 'file') {
        await this.command(1);
        await this.client.deleteFile(child, this.options);
      } else throw new Error(`package scratch contains a non-file: ${child}`);
    }
    await this.command(1);
    await this.client.removeDir(path, this.options);
  }
  /** moved: files already on the device, checked (by name: their path), renamed into the package, not sent. */
  async publish(
    target: string,
    files: ReadonlyMap<string, Uint8Array>,
    moved: ReadonlyMap<string, string> = new Map(),
    onFileProgress?: (path: string, done: number, total: number) => void,
  ): Promise<void> {
    const name = target.split('/').at(-1)!;
    if (!/^[\x20-\x7e]{1,127}$/.test(name) || /[\\:]/.test(name) || /[. ]$/.test(name) || /bootloader/i.test(name))
      throw new Error('unsafe package name');
    const scratch = await this.scratch();
    // A first setup that found no OS made no firmware/ for the rename to land in.
    await this.mkdir(LIBRARY_ROOT);
    const sorted = [...files].sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0));
    // Each write checked the received bytes by SHA-256 and compared the file read back by CRC-32 (stream.ts), so
    // nothing is hashed again before the one publishing rename.
    for (const [name, data] of sorted) {
      const from = moved.get(name);
      if (from && (await this.move(from, `${scratch}/${name}`))) continue;
      const progress = onFileProgress && ((done: number) => onFileProgress(name, done, data.length));
      await this.write(`${scratch}/${name}`, data, progress);
      onFileProgress?.(name, data.length, data.length);
    }
    await this.swap(scratch, target);
  }
  /** Puts the package staged in scratch in the library as target. One that is there steps aside for it, then is erased:
   * after a cut anywhere, recover ends it. */
  async swap(scratch: string, target: string): Promise<void> {
    if (!(await this.entries(LIBRARY_ROOT)).some(({ name }) => `${LIBRARY_ROOT}/${name}` === target))
      return this.rename(scratch, target);
    await this.rename(scratch, `${target}.new`);
    await this.rename(target, `${target}.old`);
    await this.rename(`${target}.new`, target);
    await this.erase(`${target}.old`);
  }
  private async workspaceActive(entryId: string): Promise<boolean> {
    for (const suffix of ['', '.old']) {
      try {
        await this.command(1);
        const raw = await this.client.readFile(`${ROOT}/workspace-state.json${suffix}`, this.options);
        const rec = parseRecord(raw, WORKSPACE_STATE_SCHEMA);
        if (!rec) return false;
        const state = rec['state'];
        if (state === 'active') return rec['entry'] === entryId;
        if (state === 'parking') return rec['from'] === entryId;
        if (state === 'restoring') return rec['to'] === entryId;
        return false;
      } catch {
        // missing file: try .old or treat as absent
      }
    }
    return false;
  }
  async remove(target: string): Promise<void> {
    const scratch = await this.scratch();
    await this.command(1);
    await this.client.removeDir(scratch, this.options);
    await this.command(1);
    await this.client.renamePath(target, scratch, this.options);
    await this.erase(scratch);
    const fwPrefix = `${ROOT}/firmware/`;
    if (target.startsWith(fwPrefix)) {
      const id = target.slice(fwPrefix.length);
      if (id && !id.includes('/') && !(await this.workspaceActive(id))) {
        const wsPath = `${WORKSPACES}/${id}`;
        try {
          if (await remoteTree(this.client, wsPath, this.options)) await this.erase(wsPath);
        } catch {
          // /fat32 unavailable: never fail firmware removal
        }
      }
    }
  }
}

export async function withFileSession<T>(
  client: Client,
  options: CallOptions,
  run: (session: PackageSession) => Promise<T>,
  waitMs?: number,
): Promise<T> {
  const session = new PackageSession(client, options);
  await session.acquire(waitMs);
  try {
    const result = await run(session);
    await session.release();
    return result;
  } catch (error) {
    // Preserve the operation's original error when its cable has gone away.
    try {
      await session.release();
    } catch {
      /* the ten-second abandoned-owner timeout releases it */
    }
    throw error;
  }
}

export async function packageTransaction<T>(
  client: Client,
  options: CallOptions,
  run: (session: PackageSession) => Promise<T>,
): Promise<T> {
  return withFileSession(client, options, async (session) => {
    await session.sweepScratch();
    return run(session);
  });
}

/**
 * The library's folder, as every reader of it takes it (null: there is none). An entry whose replacement was cut short is
 * put back first, so that nothing is decided from a library without it: in a package session, unless another client keeps
 * one. Costs a listing of tmp/ when nothing was cut.
 */
export async function libraryFolder(client: Client, options: CallOptions): Promise<DirEntry[] | null> {
  const read = () => orMissing(client.listDir(LIBRARY_ROOT, options), null);
  const inLibrary = await read();
  if (!inLibrary) return null;
  if (
    !inLibrary.some(({ name }) => SWAP.test(name)) &&
    !(await orMissing(client.listDir(TMP, options), [])).some(({ name }) => EARLIER_SWAP.test(name))
  )
    return inLibrary;
  try {
    await withFileSession(client, options, (session) => session.recover(), ABANDONED_MS);
  } catch {
    // Another client's session, or a fault: the library as it is. A lost link shows in the next read.
  }
  return (await read())?.filter(({ name }) => !SWAP.test(name)) ?? null;
}
