// Host package transactions over the existing file service, session ABI 1.
import { patient } from './busy.ts';
import type { Client, CallOptions, TransferOptions } from './client.ts';
import { orMissing } from './errors.ts';
import { LIBRARY_ROOT, TMP_ROOT, XYF_ROOT } from './paths.ts';
import { WORKSPACE_STATE_SCHEMA, parseRecord } from './native-json.ts';
const ROOT = XYF_ROOT,
  TMP = TMP_ROOT;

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
  constructor(client: Client, options: CallOptions) {
    this.client = client;
    this.options = options;
  }
  async command(action: number): Promise<void> {
    await this.client.call('package.session', { version: 1, action, token: this.token }, this.options);
  }
  /** send, asked again every 20 ms for up to a minute while the OP-XY is busy. */
  private patient<T>(send: () => Promise<T>): Promise<T> {
    return patient(this.client, { readMs: 60_000, pollMs: 20, signal: this.options.signal }, send);
  }
  async acquire(): Promise<void> {
    await this.patient(() => this.command(0));
  }
  async sweepScratch(): Promise<void> {
    for (const entry of await this.entries(TMP))
      if (entry.kind === 'folder' && entry.name.startsWith('pkg-v1-')) {
        await this.erase(`${TMP}/${entry.name}`);
      }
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
  /** Puts the package staged in scratch in target's place by one rename, the old one (if any) erased after. */
  async swap(scratch: string, target: string): Promise<void> {
    const existing = await remoteTree(this.client, target, this.options);
    await this.command(1);
    if (existing) await this.client.renamePath(target, `${scratch}-old`, this.options);
    await this.command(1);
    await this.client.renamePath(scratch, target, this.options);
    if (existing) await this.erase(`${scratch}-old`);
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
        const wsPath = `/fat32/xy-forever/workspaces/${id}`;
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
): Promise<T> {
  const session = new PackageSession(client, options);
  await session.acquire();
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
