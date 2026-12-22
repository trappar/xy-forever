// Host package transactions over the existing file service, session ABI 1.
import { sha256 } from './client.ts';
import type { Client, CallOptions, TransferOptions } from './client.ts';
import { isXyfError } from './errors.ts';
import { TMP_ROOT, XYF_ROOT } from './paths.ts';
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
    let entries;
    try {
      entries = await client.listDir(rel ? `${folder}/${rel}` : folder, options);
    } catch (error) {
      if (!rel && isXyfError(error, 'not_found')) return null;
      throw error;
    }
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
  async acquire(): Promise<void> {
    for (let waited = 0; ; waited += 20) {
      try {
        await this.command(0);
        break;
      } catch (error) {
        if (!isXyfError(error, 'busy') || waited >= 60_000) throw error;
        await this.client.pause(20, this.options.signal);
      }
    }
  }
  async sweepScratch(): Promise<void> {
    for (const entry of await this.entries(TMP))
      if (entry.kind === 'folder' && entry.name.startsWith('pkg-v1-')) {
        await this.erase(`${TMP}/${entry.name}`);
      }
  }
  async release(): Promise<void> {
    await this.command(2);
    for (let waited = 0; ; waited += 20) {
      try {
        await this.client.listDir('/yaffs2', this.options);
        return;
      } catch (error) {
        if (!isXyfError(error, 'busy') || waited >= 60_000) throw error;
        await this.client.pause(20, this.options.signal);
      }
    }
  }
  async entries(path: string): ReturnType<Client['listDir']> {
    await this.command(1);
    try {
      return await this.client.listDir(path, this.options);
    } catch (error) {
      if (isXyfError(error, 'not_found')) return [];
      throw error;
    }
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
  /** True: the write checked the received bytes' SHA-256 and the stored file's CRC-32 (1.40), so it needs no holds. */
  async write(path: string, data: Uint8Array, onProgress?: TransferOptions['onProgress']): Promise<boolean> {
    await this.command(1);
    const options: TransferOptions = onProgress ? { ...this.options, onProgress } : this.options;
    return (await this.client.writeFile(path, data, options)).hashed;
  }
  /** True: source renamed to target; false: it could not be (sent instead). */
  async move(source: string, target: string): Promise<boolean> {
    await this.command(1);
    return this.client.renamePath(source, target, this.options).then(
      () => true,
      () => false,
    );
  }
  /** Does the file stored at path hold data? By its SHA-256: hashed on the device (1.32), else read back over USB. */
  async holds(path: string, data: Uint8Array): Promise<boolean> {
    await this.command(1);
    const expected = await sha256(data),
      actual = await this.client.fileSha256(path, data.length, this.options);
    return actual.length === expected.length && actual.every((byte, index) => byte === expected[index]);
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
    const sorted = [...files].sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0));
    // Each write_end checked the received bytes (1.40: by SHA-256 too) and compared the file read back by CRC-32; a
    // file it did not hash is checked as stored now, before the one publishing rename (hashed on the device from 1.32).
    const unhashed: [string, Uint8Array][] = [];
    for (const [name, data] of sorted) {
      const from = moved.get(name);
      if (from && (await this.move(from, `${scratch}/${name}`))) continue;
      const progress = onFileProgress && ((done: number) => onFileProgress(name, done, data.length));
      if (!(await this.write(`${scratch}/${name}`, data, progress))) unhashed.push([name, data]);
      onFileProgress?.(name, data.length, data.length);
    }
    for (const [name, data] of unhashed)
      if (!(await this.holds(`${scratch}/${name}`, data))) throw new Error(`package read-back differs: ${name}`);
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
