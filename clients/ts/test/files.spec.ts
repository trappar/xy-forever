// The file methods against the simulator (test/simulators.ts, its own `files` simulator): list with
// paging, read and write (1 MiB both ways), delete, folders, rename, copy and copyTree, refusals with
// their plain reasons (outside the write area: here, before anything is sent), and library.boot last
// (it leaves the menu). Seeded and checked through the simulator's /yaffs2 folder
// on the Mac. Runs in order (one client at a time).
import { createHash, randomBytes } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { afterAll, afterEach, beforeAll, describe, expect, inject, test as vitestTest, vi } from 'vitest';
import type { TestContext } from 'vitest';
import {
  Client,
  XyfError,
  addFirmware,
  addFirmwareTfw,
  addOpenXyFirmware,
  configGet,
  crc32,
  findOpenXy,
  isXyfError,
  foundPackBytes,
  listPacks,
  packMarked,
  packOn,
  packsFullText,
  parseOpenXyZip,
  readPacks,
  renameFirmware,
  savePackChange,
  sendPack,
  sequenceReport,
  setStartup,
  sha256,
} from '../src/node.ts';
import type { FileSender } from '../src/aside.ts';
import type { FirmwareStage } from '../src/firmware.ts';
import { whenFree } from '../src/busy.ts';
import { STOCK_ARCHIVE_SHA256, firmwareFiles, replaceable } from '../src/firmware.ts';
import { parseLdr } from '../src/ldr.ts';
import { nativePackageDocument } from '../src/native-json.ts';
import { firmwareName, libraryBases, makeDefault } from '../src/library.ts';
import type { PackChange } from '../src/packs.ts';
import { supplyRecovery } from '../src/recovery.ts';
import { advance, control, simOpener, until } from './simulators.ts';
import { countSim } from './cpu-setup.ts';
import { installedMods, modProblems } from '../src/open-xy-installed.ts';
import { enableMods, keepNumbers, planMods, removeMods, sendMods, setMods, switchMods } from '../src/open-xy-mods.ts';
import { ldrImage, modSettings, modStatusFile, openXyZip, xymod, xymodCrc } from './open-xy-build.ts';

const sims = inject('sims');
const sim = countSim(sims.files);
const DIR = '/yaffs2/content/files-spec';

const host = (path: string): string => join(sim!.root, path.slice('/yaffs2/'.length));
function seed(path: string, data: Uint8Array | string): void {
  mkdirSync(dirname(host(path)), { recursive: true });
  writeFileSync(host(path), data);
}
/** image with one payload byte of its first data record changed: other bytes that still pass the image check. */
function otherBuild(image: Uint8Array): Uint8Array {
  const copy = image.slice();
  const record = parseLdr(image).find((r) => r.flags === 4 && r.count > 0)!;
  copy[record.offset + 16]! ^= 0xff;
  return copy;
}
async function failure(work: Promise<unknown>): Promise<Error> {
  const result = await work.then(
    () => null,
    (e: unknown) => e,
  );
  if (!(result instanceof Error)) throw new Error('expected a failure');
  return result;
}

/** The running test's body. Past its time limit Vitest starts the next test while the body still runs, on the same client
 * and OP-XY: afterEach below waits for its end first. A long loop ends early by the context's signal. */
let body: Promise<void> | undefined;
const test = (name: string, run: (context: TestContext) => Promise<void>, timeout?: number): void =>
  vitestTest(name, (context) => (body = run(context)), timeout);

describe.skipIf(!sim)(`file methods against the simulator${sim ? '' : ` (skipped: ${sims.why})`}`, () => {
  let client: Client;
  beforeAll(async () => {
    client = await Client.connect(simOpener(sim!), { timeoutMs: 5000 });
  });
  afterAll(async () => {
    await client?.close();
  });
  afterEach(() => body?.catch(() => {})); // (its failure is reported already)

  test('list /yaffs2: kinds, sizes and names as on the Mac', async () => {
    const entries = await client.listDir('/yaffs2');
    const version = entries.find((e) => e.name === 'firmware.version');
    expect(version).toMatchObject({ kind: 'file', size: statSync(host('/yaffs2/firmware.version')).size });
    expect(entries.find((e) => e.name === 'xy-forever')).toMatchObject({ kind: 'folder', size: 0 });
    expect(new TextDecoder().decode(version!.nameBytes)).toBe('firmware.version');
  });

  test('a folder of more than 64 entries, paged to the end', async () => {
    const names = Array.from({ length: 150 }, (_, i) => `e${i}-${'x'.repeat(i % 40)}`);
    for (const name of names) seed(`${DIR}/many/${name}`, name);
    seed(`${DIR}/many/sub/inner.txt`, 'inner');
    const call = vi.spyOn(client, 'call');
    try {
      const entries = await client.listDir(`${DIR}/many/`);
      expect(
        entries
          .filter((e) => e.kind === 'file')
          .map((e) => e.name)
          .sort(),
      ).toEqual([...names].sort());
      expect(entries.filter((e) => e.kind === 'folder').map((e) => e.name)).toEqual(['sub']);
      const pages = call.mock.calls.filter(([name]) => name === 'file.list');
      expect(pages.length).toBeGreaterThanOrEqual(3); // 64 entries or 1016 bytes a page
      expect(pages.map(([, request]) => (request as { skip: number }).skip)[1]).toBeGreaterThan(0);
      for (const e of entries.filter((x) => x.kind === 'file')) expect(e.size).toBe(e.name.length);
    } finally {
      call.mockRestore();
    }
  });

  test('a 1 MiB write and read, byte for byte, with progress', async () => {
    const path = `${DIR}/big.bin`;
    const data = new Uint8Array(randomBytes(1 << 20));
    const staged: [number, number | null][] = [];
    expect(
      await client.writeFile(path, data, { onProgress: (done, total) => staged.push([done, total]) }),
    ).toMatchObject({ written: 1 << 20 });
    expect(staged.length).toBe(256); // MAX_DATA pieces (hello pipe)
    expect(staged.at(-1)).toEqual([1 << 20, 1 << 20]);
    expect(new Uint8Array(readFileSync(host(path)))).toEqual(data);
    let read = 0;
    const back = await client.readFile(path, {
      onProgress: (done) => {
        read = done;
      },
    });
    expect(back.length).toBe(data.length);
    expect(Buffer.compare(back, data)).toBe(0);
    expect(read).toBe(1 << 20);
    expect((await client.listDir(DIR)).find((e) => e.name === 'big.bin')).toMatchObject({
      kind: 'file',
      size: 1 << 20,
    });
  });

  test('a second write in the same session replaces the file', async () => {
    const path = `${DIR}/again.txt`;
    await client.writeFile(path, new TextEncoder().encode('first'));
    await client.writeFile(path, new TextEncoder().encode('second'));
    expect(readFileSync(host(path), 'utf-8')).toBe('second');
  });

  test('above the hello stage limit: streamed (1.18, file.write_*) and renamed onto its name', async () => {
    const data = new Uint8Array(client.info.limits.stage + 1).map((_, i) => i % 251);
    expect(await client.writeFile(`${DIR}/huge.bin`, data)).toEqual({
      written: data.length,
      readbackCrc: crc32(data),
      hashed: true,
    });
    const tail = await client.readRange(`${DIR}/huge.bin`, data.length - 16, 16);
    expect(tail).toEqual(data.subarray(data.length - 16));
    await client.deleteFile(`${DIR}/huge.bin`);
  }, 120_000);

  test('the user files (/fat32): list, write in place, read, rename (never over a file), copy, delete', async () => {
    const dir = '/fat32/files-spec',
      deep = `${dir}/a/b/c/d/e/f/g`; // deeper than /yaffs2 allows: /fat32 has no depth rule
    expect((await client.listDir('/fat32')).map((e) => e.name)).toContain('projects');
    const data = new Uint8Array(randomBytes(70_000)); // three FAT clusters and a part
    await client.writeFile(`${deep}/a.bin`, data); // its folders made as it goes
    await client.writeFile(`${deep}/a.bin`, data.slice().reverse()); // replaced
    expect(await client.readFile(`${deep}/a.bin`)).toEqual(data.slice().reverse());
    await expect(client.renamePath(`${deep}/a.bin`, '/fat32/projects/workspace.xy')).rejects.toMatchObject({
      code: 'state',
    });
    await client.renamePath(`${deep}/a.bin`, `${deep}/moved.bin`);
    await client.copyFile(`${deep}/moved.bin`, `${DIR}/from-user.bin`);
    expect(new Uint8Array(readFileSync(host(`${DIR}/from-user.bin`)))).toEqual(data.slice().reverse());
    rmSync(host(`${DIR}/from-user.bin`));
    await client.deleteFile(`${deep}/moved.bin`);
    for (let d = deep; d !== '/fat32'; d = d.slice(0, d.lastIndexOf('/'))) await client.removeDir(d);
    expect((await client.listDir('/fat32')).map((e) => e.name)).toEqual(['projects']);
  });

  test('changes outside the write area: refused here with the reason, nothing sent (nothing staged)', async () => {
    // Since 1.13 all of /yaffs2 is writable by hand except bootloader.dev and anything in upgrade/ (inWriteArea).
    const roots =
      'the OP-XY changes files only under /yaffs2/ or /fat32/, never /yaffs2/bootloader.dev or /yaffs2/upgrade ' +
      '(or inside it), at most 6 folders deep in /yaffs2';
    const call = vi.spyOn(client, 'call');
    try {
      const write = await failure(client.writeFile('/yaffs2/bootloader.dev', new Uint8Array(16)));
      expect(write).toMatchObject({ code: 'refused', command: 'file.write_staged', status: null });
      expect(write.message).toBe(`file.write_staged /yaffs2/bootloader.dev: ${roots}`);
      await expect(client.writeFile('/yaffs2/BootLoader.DEV', new Uint8Array(16))).rejects.toMatchObject({
        code: 'refused',
      });
      await expect(client.writeFile('/yaffs2/UPGRADE/x.bin', new Uint8Array(16))).rejects.toMatchObject({
        code: 'refused',
      });
      await expect(client.writeFile('/outside.bin', new Uint8Array(16))).rejects.toMatchObject({ code: 'refused' });
      await expect(client.writeFile(`${DIR}/../x.bin`, new Uint8Array(16))).rejects.toMatchObject({ code: 'refused' });
      await expect(client.deleteFile('/yaffs2/bootloader.dev')).rejects.toMatchObject({
        code: 'refused',
        command: 'file.delete',
        status: null,
      });
      await expect(client.makeDir('/yaffs2/upgrade')).rejects.toMatchObject({ code: 'refused', command: 'file.mkdir' });
      await expect(client.makeDir('/yaffs2/content/')).rejects.toMatchObject({
        code: 'refused',
        command: 'file.mkdir',
      });
      await expect(client.removeDir('/yaffs2/upgrade/old')).rejects.toMatchObject({
        code: 'refused',
        command: 'file.rmdir',
      });
      const rename = await failure(client.renamePath('/yaffs2/bootloader.dev', `${DIR}/v.txt`));
      expect(rename.message).toBe(`file.rename /yaffs2/bootloader.dev -> ${DIR}/v.txt: ${roots}`);
      await expect(client.renamePath(`${DIR}/v.txt`, '/yaffs2/upgrade/v.txt')).rejects.toMatchObject({
        code: 'refused',
        command: 'file.rename',
      });
      const copy = await failure(client.copyFile(`${DIR}/v.txt`, '/yaffs2/upgrade/v.txt'));
      expect(copy).toMatchObject({ code: 'refused', command: 'file.copy', status: null });
      expect(copy.message).toBe(
        `file.copy ${DIR}/v.txt -> /yaffs2/upgrade/v.txt: the OP-XY copies only a file it may read, to a path under ` +
          '/yaffs2/ or /fat32/, never /yaffs2/bootloader.dev or /yaffs2/upgrade (or inside it)',
      );
      const across = await failure(client.renamePath(`${DIR}/v.txt`, '/fat32/v.txt'));
      expect(across.message).toBe(
        `file.rename ${DIR}/v.txt -> /fat32/v.txt: the OP-XY never moves between /yaffs2 and /fat32`,
      );
      expect(call).not.toHaveBeenCalled();
    } finally {
      call.mockRestore();
    }
    expect(existsSync(host('/yaffs2/bootloader.dev'))).toBe(false);
    expect(existsSync(host('/yaffs2/upgrade'))).toBe(false);
    // The device stays the authority: sent anyway, it answers refused with the same reason.
    const path = '/yaffs2/upgrade/x.bin';
    const device = await failure(
      client.call('file.delete', { path, sha256: await sha256(new TextEncoder().encode(path)) }),
    );
    expect(device).toMatchObject({ code: 'refused', command: 'file.delete', status: 14 });
    await expect(client.listDir('/etc')).rejects.toMatchObject({ code: 'refused', command: 'file.list' });
    await expect(client.copyFile('/etc/passwd', `${DIR}/passwd`, { size: 0 })).rejects.toMatchObject({
      code: 'refused',
      status: 14,
      message: expect.stringMatching(/^file\.copy \/etc\/passwd -> .*: the OP-XY copies only a file it may read/),
    });
  });

  test('a missing file or folder: not_found', async () => {
    const read = await failure(client.readFile(`${DIR}/none.bin`));
    expect(read).toMatchObject({ code: 'not_found', command: 'file.read_stream' });
    expect(read.message).toBe(`file.read_stream ${DIR}/none.bin: no such file`);
    await expect(client.deleteFile(`${DIR}/none.bin`)).rejects.toMatchObject({
      code: 'not_found',
      command: 'file.delete',
    });
    await expect(client.listDir(`${DIR}/none`)).rejects.toMatchObject({ code: 'not_found', command: 'file.list' });
    await expect(client.makeDir(`${DIR}/none/child`)).rejects.toMatchObject({
      code: 'not_found',
      message: expect.stringMatching(/parent folder/),
    });
  });

  test('make a folder, fill it, remove it: not while it holds a file', async () => {
    const dir = `${DIR}/made`;
    await client.makeDir(dir);
    expect(statSync(host(dir)).isDirectory()).toBe(true);
    const twice = await failure(client.makeDir(dir));
    expect(twice).toMatchObject({ code: 'storage', fields: { error: 17 } });
    expect(twice.message).toMatch(/exists already$/);
    await client.writeFile(`${dir}/inside.txt`, new TextEncoder().encode('inside'));
    const full = await failure(client.removeDir(dir));
    expect(full).toMatchObject({ code: 'state', command: 'file.rmdir' });
    expect(full.message).toMatch(/not empty/);
    expect(existsSync(host(`${dir}/inside.txt`))).toBe(true);
    await expect(client.deleteFile(dir)).rejects.toMatchObject({ code: 'storage', command: 'file.delete' });
    await client.deleteFile(`${dir}/inside.txt`);
    expect(existsSync(host(`${dir}/inside.txt`))).toBe(false);
    await client.removeDir(dir);
    expect(existsSync(host(dir))).toBe(false);
    expect((await client.listDir(DIR)).map((e) => e.name)).not.toContain('made');
  });

  test('rename a file, then a folder with what it holds; onto an existing name: state, nothing replaced', async () => {
    const dir = `${DIR}/mv`;
    seed(`${dir}/a.txt`, 'a');
    seed(`${dir}/taken.txt`, 'taken');
    seed(`${dir}/tree/inner/deep.txt`, 'deep');
    await client.renamePath(`${dir}/a.txt`, `${dir}/b.txt`);
    expect(existsSync(host(`${dir}/a.txt`))).toBe(false);
    expect(readFileSync(host(`${dir}/b.txt`), 'utf-8')).toBe('a');
    await client.makeDir(`${dir}/moved`);
    await client.renamePath(`${dir}/tree`, `${dir}/moved/tree2`);
    expect(existsSync(host(`${dir}/tree`))).toBe(false);
    expect(readFileSync(host(`${dir}/moved/tree2/inner/deep.txt`), 'utf-8')).toBe('deep');
    const onto = await failure(client.renamePath(`${dir}/b.txt`, `${dir}/taken.txt`));
    expect(onto).toMatchObject({ code: 'state', command: 'file.rename', status: 3 });
    expect(onto.message).toBe(
      `file.rename ${dir}/b.txt -> ${dir}/taken.txt: the target exists already (nothing replaced)`,
    );
    expect(readFileSync(host(`${dir}/taken.txt`), 'utf-8')).toBe('taken');
    expect(readFileSync(host(`${dir}/b.txt`), 'utf-8')).toBe('a');
    await expect(client.renamePath(`${dir}/none.txt`, `${dir}/c.txt`)).rejects.toMatchObject({
      code: 'not_found',
      command: 'file.rename',
    });
    await client.makeDir(`${dir}/solo`); // no folder inside: within the depth rule
    await expect(client.renamePath(`${dir}/solo`, `${dir}/solo/inside`)).rejects.toMatchObject({
      code: 'storage',
      command: 'file.rename',
      message: expect.stringMatching(/a folder cannot move into itself$/),
    });
  });

  test('copy a file byte for byte; onto an existing name: state; a missing source: not_found', async () => {
    const dir = `${DIR}/cp`;
    const data = new Uint8Array(randomBytes(300_000));
    seed(`${dir}/src.bin`, data);
    seed(`${dir}/taken.bin`, 'taken');
    expect(await client.copyFile(`${dir}/src.bin`, `${dir}/copy.bin`)).toEqual({ bytes: data.length });
    expect(Buffer.compare(readFileSync(host(`${dir}/copy.bin`)), data)).toBe(0);
    expect(Buffer.compare(readFileSync(host(`${dir}/src.bin`)), data)).toBe(0);
    const onto = await failure(client.copyFile(`${dir}/src.bin`, `${dir}/taken.bin`));
    expect(onto).toMatchObject({ code: 'state', command: 'file.copy' });
    expect(onto.message).toBe(
      `file.copy ${dir}/src.bin -> ${dir}/taken.bin: the target exists already (nothing replaced)`,
    );
    expect(readFileSync(host(`${dir}/taken.bin`), 'utf-8')).toBe('taken');
    const missing = await failure(client.copyFile(`${dir}/none.bin`, `${dir}/none-copy.bin`));
    expect(missing).toMatchObject({ code: 'not_found', command: 'file.copy' });
    expect(missing.message).toBe(
      `file.copy ${dir}/none.bin -> ${dir}/none-copy.bin: no such file, or the target's folder does not exist`,
    );
    expect(existsSync(host(`${dir}/none-copy.bin`))).toBe(false);
  });

  test('busy while the write window closes is sent again; busy for a job waits for its end; a stalled job is busy', async () => {
    const busy = (): XyfError =>
      new XyfError('busy', 'file.list: the device answered busy', { command: 'file.list', status: 15 });
    const original = client.call.bind(client);
    let refusals = 2,
      job = { job: 3, phase: 9, steps: 0 };
    const call = vi.spyOn(client, 'call').mockImplementation(((name: string, request: unknown, options: unknown) => {
      if (name === 'file.list' && (refusals > 0 || job.phase < 8)) {
        refusals--;
        return Promise.reject(busy());
      }
      if (name === 'job.status') {
        const now = { ...job };
        if (job.steps < 900 && ++job.steps === 4) job.phase = 8; // done after a few steps
        return Promise.resolve(now);
      }
      return original(name as never, request as never, options as never);
    }) as typeof client.call);
    try {
      expect((await client.listDir('/yaffs2')).length).toBeGreaterThan(0);
      expect(refusals).toBe(0);
      job = { job: 3, phase: 5, steps: 0 }; // a mod build in its write phase
      expect((await client.listDir('/yaffs2')).length).toBeGreaterThan(0);
      expect(job.phase).toBe(8); // followed to its end
      job = { job: 3, phase: 5, steps: 900 }; // no progress
      const stalled = await failure(client.listDir('/yaffs2'));
      expect(stalled).toMatchObject({ code: 'busy', fields: { busy: 'job' } });
      expect(stalled.message).toBe(
        'file.list /yaffs2: the OP-XY is running a job (changing content); try again when it ends',
      );
    } finally {
      call.mockRestore();
    }
  });

  test('copyTree: a folder and everything in it; a target inside the source: RangeError, nothing sent', async () => {
    const dir = `${DIR}/tree`;
    const big = new Uint8Array(randomBytes(70_000));
    seed(`${dir}/src/one.txt`, 'one');
    seed(`${dir}/src/sub/big.bin`, big);
    mkdirSync(host(`${dir}/src/empty`), { recursive: true });
    const progress: number[] = [];
    expect(await client.copyTree(`${dir}/src/`, `${dir}/dst`, { onProgress: (done) => progress.push(done) })).toEqual({
      files: 2,
      bytes: 3 + big.length,
    });
    expect(progress.at(-1)).toBe(3 + big.length);
    expect(readFileSync(host(`${dir}/dst/one.txt`), 'utf-8')).toBe('one');
    expect(Buffer.compare(readFileSync(host(`${dir}/dst/sub/big.bin`)), big)).toBe(0);
    expect(readdirSync(host(`${dir}/dst/empty`))).toEqual([]);
    expect(await client.copyTree(`${dir}/src/one.txt`, `${dir}/one-copy.txt`)).toEqual({ files: 1, bytes: 3 });
    const call = vi.spyOn(client, 'call');
    try {
      await expect(client.copyTree(`${dir}/src`, `${dir}/src/sub/again`)).rejects.toThrow(RangeError);
      expect(call).not.toHaveBeenCalled();
    } finally {
      call.mockRestore();
    }
    await expect(client.copyTree(`${dir}/none`, `${dir}/none-copy`)).rejects.toMatchObject({ code: 'not_found' });
    await expect(client.copyTree(`${dir}/src`, `${dir}/dst`)).rejects.toMatchObject({
      code: 'storage',
      command: 'file.mkdir',
    });
  });

  test('the depth rule: at most 6 folders below /yaffs2; refused here at 7, a folder moved deeper by the device', async () => {
    const W = '/yaffs2/xy-forever/dt',
      six = `${W}/a/b/c/d`; // 2 + 4 = 6 folders
    seed(`${six}/f/old.txt`, 'old'); // 7: made before the rule
    seed(`${W}/t/u/v/x.txt`, 'x');
    const call = vi.spyOn(client, 'call');
    try {
      const deep = await failure(client.writeFile(`${six}/f/w.txt`, new Uint8Array(3)));
      expect(deep).toMatchObject({ code: 'refused', command: 'file.write_staged', status: null });
      expect(deep.message).toContain('is more than 6 folders below /yaffs2');
      await expect(client.makeDir(`${six}/g`)).rejects.toMatchObject({ code: 'refused', status: null });
      await expect(client.copyFile(`${W}/t/u/v/x.txt`, `${six}/f/x.txt`)).rejects.toMatchObject({
        code: 'refused',
        status: null,
      });
      await expect(client.copyTree(`${W}/t/u`, `${W}/a/b/c/u`)).rejects.toMatchObject({
        code: 'refused',
        status: null,
      });
      expect(call.mock.calls.filter(([name]) => name !== 'file.list')).toEqual([]);
    } finally {
      call.mockRestore();
    }
    await client.writeFile(`${six}/w.txt`, new TextEncoder().encode('abc')); // at the limit
    await client.makeDir(`${W}/a/b/c/n`);
    await client.copyTree(`${W}/t/u`, `${W}/a/b/u2`);
    expect(readFileSync(host(`${W}/a/b/u2/v/x.txt`), 'utf8')).toBe('x');
    await expect(client.renamePath(`${W}/t/u`, `${W}/a/b/c/u`)).rejects.toMatchObject({
      code: 'refused',
      command: 'file.rename',
      status: 14,
    });
    await client.renamePath(`${W}/t/u`, `${W}/a/b/u`);
    expect(new TextDecoder().decode(await client.readFile(`${six}/f/old.txt`))).toBe('old'); // older: read and delete
    await client.deleteFile(`${six}/f/old.txt`);
    await client.removeDir(`${six}/f`);
  });

  test('the first firmware of a library without its folder (a first setup that found no OS)', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const library = host('/yaffs2/xy-forever/firmware');
    renameSync(library, `${library}-aside`);
    try {
      const { id } = await addFirmware(client, stock, { name: 'First' });
      expect(new Uint8Array(readFileSync(join(library, id, 'os.ldr')))).toEqual(stock);
    } finally {
      rmSync(library, { recursive: true, force: true });
      renameSync(`${library}-aside`, library);
    }
  });

  test('a custom firmware added under a name (kind custom), refused twice, then replaced in place', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const added = await addFirmware(client, stock, { name: 'My Firmware' });
    expect(added).toEqual({ id: 'user-my-firmware', name: 'My Firmware', replaced: false });
    const folder = host(`/yaffs2/xy-forever/firmware/${added.id}`);
    expect(readdirSync(folder).sort()).toEqual(['files.sha256', 'manifest.json', 'os.ldr']);
    expect(JSON.parse(readFileSync(join(folder, 'manifest.json'), 'utf8'))).toMatchObject({
      type: 'firmware',
      name: 'My Firmware',
      kind: 'custom',
      bytes: stock.length,
    });
    expect((await libraryBases(client)).find((b) => b.id === added.id)).toMatchObject({ kind: 'custom' });
    const record = readFileSync(join(folder, 'manifest.json'), 'utf8'); // a record from before the rename reads as custom
    writeFileSync(join(folder, 'manifest.json'), record.replace('"kind":"custom"', '"kind":"user"'));
    expect(readFileSync(join(folder, 'manifest.json'), 'utf8')).toContain('"user"');
    expect((await libraryBases(client)).find((b) => b.id === added.id)).toMatchObject({ kind: 'custom' });
    writeFileSync(join(folder, 'manifest.json'), record);
    // 0.4.0 wrote kind custom (today's unverified) for its upgrade and previous entries: named with its version, and
    // never one the website replaces or renames
    const upgrade = host('/yaffs2/xy-forever/firmware/upgrade');
    mkdirSync(upgrade);
    writeFileSync(join(upgrade, 'os.ldr'), stock);
    writeFileSync(
      join(upgrade, 'manifest.json'),
      nativePackageDocument({
        type: 'firmware',
        name: 'OP-XY',
        version: '1.2.5',
        kind: 'custom',
        bytes: String(stock.length),
      }),
    );
    const legacy = (await libraryBases(client)).find((b) => b.id === 'upgrade')!;
    rmSync(upgrade, { recursive: true });
    expect(legacy.kind).toBe('unverified');
    expect(firmwareName(legacy)).toBe('OP-XY 1.2.5');
    expect(replaceable(legacy)).toBe(false);
    await expect(addFirmware(client, stock, { name: 'my firmware' })).rejects.toThrow(/already: replace it/);
    await expect(addFirmware(client, stock, { replace: 'opxy-121' })).rejects.toThrow(/Only a firmware added before/);
    await expect(addFirmware(client, stock, { name: 'Development A' })).rejects.toThrow(/kept for xyf dev --persist/);
    await expect(addFirmware(client, stock.slice(0, 100), { name: 'Cut' })).rejects.toThrow(/Not an OP-XY firmware/);
    const newer = otherBuild(stock);
    const sent: number[] = [];
    expect(await addFirmware(client, newer, { replace: added.id }, { onProgress: (done) => sent.push(done) })).toEqual({
      ...added,
      replaced: true,
    });
    expect(new Uint8Array(readFileSync(join(folder, 'os.ldr')))).toEqual(newer);
    expect(JSON.parse(readFileSync(join(folder, 'manifest.json'), 'utf8')).name).toBe('My Firmware');
    expect(sent.at(-1)).toBe(newer.length); // the image's bytes only
    expect(readdirSync(host('/yaffs2/xy-forever/tmp')).filter((n) => n.startsWith('pkg-v1-'))).toEqual([]);
    // renamed: the manifest's name and files.sha256's line for it, published together; the image copied on the device
    await expect(renameFirmware(client, added.id, 'OP-XY')).rejects.toThrow(/already: choose another name/);
    await expect(renameFirmware(client, 'opxy-121', 'Mine')).rejects.toThrow(/Only a firmware added before/);
    // what an older website's cut upload and a cut rename left: swept after a package session
    const tmp = '/yaffs2/xy-forever/tmp';
    for (const left of ['mtp-0123456789abcdef', 'rename-0123456789abcdef'])
      for (let i = 0; i < 8; ++i) seed(`${tmp}/${left}/content/${i}`, 'x');
    await renameFirmware(client, added.id, 'My Renamed');
    // its end starts the OP-XY's sweep, which never takes a folder made now (the next rename's copy) for a leftover
    const running = `${tmp}/rename-fedcba9876543210`;
    await client.makeDir(running);
    for (let i = 0; i < 300; ++i) await client.listDir('/yaffs2'); // the sweep takes a step per turn
    expect(existsSync(host(running))).toBe(true);
    const manifest = readFileSync(join(folder, 'manifest.json'));
    expect(JSON.parse(manifest.toString('utf8'))).toMatchObject({
      name: 'My Renamed',
      kind: 'custom',
      bytes: newer.length,
    });
    const digest = async (data: Uint8Array) => Buffer.from(await sha256(data)).toString('hex');
    expect(readFileSync(join(folder, 'files.sha256'), 'utf8')).toBe(
      `${await digest(manifest)}  manifest.json\n${await digest(newer)}  os.ldr\n`,
    );
    expect(new Uint8Array(readFileSync(join(folder, 'os.ldr')))).toEqual(newer);
    expect((await libraryBases(client)).find((b) => b.id === added.id)?.name).toBe('My Renamed');
    expect(readdirSync(host('/yaffs2/xy-forever/tmp')).filter((n) => n.startsWith('pkg-v1-'))).toEqual([]);
    await renameFirmware(client, added.id, 'My Firmware'); // back, for the tests after
    expect(new Uint8Array(readFileSync(join(folder, 'os.ldr')))).toEqual(newer);
    await expect
      .poll(async () => {
        await client.listDir('/yaffs2');
        return readdirSync(host(tmp)).filter((n) => /^(mtp|rename)-/.test(n));
      })
      .toEqual([]);
  });

  test('a prepared pick of a base also picks it to boot next, past a saved record, as the menu does', async () => {
    const id = 'user-my-firmware'; // added by the test before
    const saved = (): string =>
      (JSON.parse(readFileSync(host('/yaffs2/xy-forever/config.json'), 'utf8')) as { desired: { base: string } })
        .desired.base;
    for (const change of ['delete', 'keep'] as const)
      // a record saved
      await savePackChange(client, { id, source: '', where: 'retained' }, change, []);
    const before = (await configGet(client)).base;
    expect(saved()).toBe(before);
    const pick = async (next: string) => {
      await makeDefault(client, next);
      expect((await configGet(client)).base).toBe(next); // at once
      for (let i = 0; i < 20 && saved() !== next; i++) await client.pause(500); // written once quiet
      expect(saved()).toBe(next);
    };
    await pick(id);
    await pick(before); // back, for the tests after
  });

  test('the startup pick (config.startup) only saves the pick, as the menu does: the state and content stay', async () => {
    const id = 'user-my-firmware'; // added by the test before
    const saved = (): string =>
      (JSON.parse(readFileSync(host('/yaffs2/xy-forever/config.json'), 'utf8')) as { desired: { base: string } })
        .desired.base;
    expect(await sequenceReport(client)).toMatchObject({ state: 'idle', reason: '' });
    const before = (await configGet(client)).base;
    const state = await client.readState();
    const catalog = readFileSync(host('/yaffs2/content/op1_factory.json'));
    await setStartup(client, id);
    expect((await configGet(client)).base).toBe(id); // at once
    for (let i = 0; i < 20 && saved() !== id; i++) await client.pause(500); // written once quiet
    expect(saved()).toBe(id);
    expect((await client.readState())?.default).toBe(state?.default); // the next start makes it the default
    expect(readFileSync(host('/yaffs2/content/op1_factory.json'))).toEqual(catalog);
    await expect(setStartup(client, 'conformance-missing')).rejects.toMatchObject({ code: 'not_found' });
    await setStartup(client, before); // back, for the tests after
    expect((await configGet(client)).base).toBe(before);
  });

  test('a change while the OP-XY writes the one before waits it out: pack switches, a delete mark, a startup pick, a rename', async () => {
    const id = 'user-my-firmware'; // added by the test before
    const firmware = { id, source: '', where: 'retained' } as const;
    seed('/yaffs2/content/dlc/snaps/manifest.json', JSON.stringify({ name: 'Snaps' }));
    seed('/yaffs2/content/dlc/tes/manifest.json', JSON.stringify({ name: 'Tes' }));
    // a second of quiet after a change the OP-XY writes it, in a job of its own, its storage busy until that ends. A
    // stands still in that write (hold_after) until the next change's first request is out: that one is answered busy
    // (a startup pick is taken all the same)
    const during = async (change: () => Promise<unknown>, busy = true) => {
      await control(sim!.control, 'set hold_after 1');
      const status = () => control(sim!.control, 'status');
      await until(sim!.control, 'the change before written', async () => (await status())['hold_after'] === -1);
      const calls = vi.spyOn(client, 'call');
      try {
        const done = change();
        await status(); // its request is sent by the time this answers
        await control(sim!.control, 'set hold_after 0');
        await done;
        const answers = await Promise.allSettled(calls.mock.results.map((r) => r.value));
        expect(answers.some((a) => a.status === 'rejected' && isXyfError(a.reason, 'busy'))).toBe(busy);
      } finally {
        calls.mockRestore();
      }
    };
    // the rename copies the firmware's files on the device: a small firmware of its own keeps that quick
    const small = 'user-small-firmware';
    const smallFolder = '/yaffs2/xy-forever/firmware/' + small;
    const image = new Uint8Array(16).fill(7);
    const smallManifest = Buffer.from(
      JSON.stringify({
        ...JSON.parse(readFileSync(host(`/yaffs2/xy-forever/firmware/${id}/manifest.json`), 'utf8')),
        name: 'Small Firmware',
        bytes: image.length,
      }),
    );
    const digest = async (data: Uint8Array) => Buffer.from(await sha256(data)).toString('hex');
    seed(`${smallFolder}/manifest.json`, smallManifest);
    seed(`${smallFolder}/os.ldr`, image);
    seed(
      `${smallFolder}/files.sha256`,
      `${await digest(smallManifest)}  manifest.json\n${await digest(image)}  os.ldr\n`,
    );
    try {
      const packs = await listPacks(client);
      const [snaps, tes] = ['snaps', 'tes'].map((name) => packs.find((p) => p.id === name)!);
      const before = (await configGet(client)).base;
      const change = (pack: Parameters<typeof savePackChange>[1], to: PackChange) =>
        savePackChange(client, pack, to, packs, { untilWritten: false });
      await change(snaps!, 'off');
      await during(() => change(snaps!, 'on')); // the same pack again
      await during(() => change(tes!, 'off')); // another one
      await during(() => change(firmware, 'delete'));
      await during(() => renameFirmware(client, small, 'My Busy Firmware'));
      await change(firmware, 'keep');
      await during(() => setStartup(client, id), false);
      await during(() => setStartup(client, before), false); // back, for the tests after
      const saved = await configGet(client);
      expect([packOn(snaps!, saved.packs), packOn(tes!, saved.packs), packMarked(firmware, saved.packs)]).toEqual([
        true,
        false,
        false,
      ]);
      expect(saved.base).toBe(before);
      expect((await libraryBases(client)).find((b) => b.id === small)?.name).toBe('My Busy Firmware');
      await savePackChange(client, tes!, 'on', packs);
    } finally {
      await control(sim!.control, 'set hold_after 0');
      rmSync(host(smallFolder), { recursive: true, force: true });
      rmSync(host('/yaffs2/content/dlc'), { recursive: true, force: true });
    }
  });

  test('a serial upload can start during a background pack rescan', async () => {
    // A pack change triggers a rescan. More folders than one pass reads keep its handle open.
    for (let i = 0; i < 64; i++) seed(`/yaffs2/content/dlc/p${i}/manifest.json`, JSON.stringify({ name: `p${i}` }));
    const path = '/yaffs2/xy-forever/inbox/during.tfw';
    try {
      const packs = await listPacks(client);
      const p1 = packs.find((p) => p.id === 'p1')!;
      await savePackChange(client, p1, 'off', packs, { untilWritten: false });
      await client.pause(1200);
      await savePackChange(client, p1, 'on', packs, { untilWritten: false });
      const data = new Uint8Array(512);
      await client.writeFile(path, data);
      expect(readFileSync(host(path))).toEqual(Buffer.from(data));
    } finally {
      rmSync(host('/yaffs2/content/dlc'), { recursive: true, force: true });
      rmSync(host(path), { force: true });
    }
  });

  test('a startup pick at once after two quick pack switches: the menu reading the packs again gives way to it', async () => {
    const id = 'user-my-firmware'; // added by the test before
    // each pack change saved has the menu read the packs again, through one open folder kept between its passes (at
    // most 8 ms of each); A writes the default only with none of B's open (it answered storage). The OP-XY's NAND
    // takes more than a pass with two packs; the simulator's link, with more folders than a pass reads (40 do)
    for (let i = 0; i < 64; i++) seed(`/yaffs2/content/dlc/p${i}/manifest.json`, JSON.stringify({ name: `p${i}` }));
    try {
      const packs = await listPacks(client);
      const p1 = packs.find((p) => p.id === 'p1')!;
      const before = (await configGet(client)).base;
      await savePackChange(client, p1, 'off', packs, { untilWritten: false });
      await client.pause(1200); // its quiet moment passed: the OP-XY writes it, and the next change waits that out
      await savePackChange(client, p1, 'on', packs, { untilWritten: false });
      await makeDefault(client, id);
      expect((await configGet(client)).base).toBe(id);
      await makeDefault(client, before); // back, for the tests after
    } finally {
      rmSync(host('/yaffs2/content/dlc'), { recursive: true, force: true });
    }
  });

  test('an xyf dev --persist slot is replaced keeping its name and source; every entry’s name is taken; a full library takes no new one', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const slot = '/yaffs2/xy-forever/firmware/xyf-keep-b';
    for (const [path, data] of await firmwareFiles(stock, 'Development B', 'xyf-persist'))
      seed(`${slot}/${path}`, data);
    const newer = otherBuild(stock);
    expect(await addFirmware(client, newer, { replace: 'xyf-keep-b' })).toEqual({
      id: 'xyf-keep-b',
      name: 'Development B',
      replaced: true,
    });
    expect(JSON.parse(readFileSync(host(`${slot}/manifest.json`), 'utf8'))).toMatchObject({
      name: 'Development B',
      kind: 'custom',
      source: 'xyf-persist',
    });
    expect(new Uint8Array(readFileSync(host(`${slot}/os.ldr`)))).toEqual(newer);
    // an assembled mod set (generation) is no base, yet its name is taken as xyf dev --persist takes it
    const set = '/yaffs2/xy-forever/firmware/mods-x';
    seed(
      `${set}/manifest.json`,
      nativePackageDocument({
        type: 'firmware',
        name: 'My Mods',
        bytes: '4',
        crc32: '00000000',
        sha256: 'a'.repeat(64),
        needs_os: 'b'.repeat(64),
        generation: 'v1',
        profile: 'opxy-1.2.1',
      }),
    );
    expect((await libraryBases(client)).map((b) => b.id)).not.toContain('mods-x');
    await expect(addFirmware(client, stock, { name: 'my mods' })).rejects.toThrow(/named My Mods already/);
    rmSync(host(set), { recursive: true });
    const library = host('/yaffs2/xy-forever/firmware');
    const fillers = [];
    for (let n = readdirSync(library).length; n < 16; ++n) {
      fillers.push(join(library, `filler-${n}`));
      mkdirSync(fillers.at(-1)!);
    }
    try {
      await expect(addFirmware(client, stock, { name: 'One more' })).rejects.toThrow(
        /16 firmwares, as many as it holds/,
      );
      await addFirmware(client, stock, { replace: 'xyf-keep-b' }); // a replace takes no new place
    } finally {
      for (const folder of [...fillers, host(slot)]) rmSync(folder, { recursive: true });
    }
  });

  test('content packs: listed from content/dlc, the retained ones and the inbox; a change saved at once; a .tfw sent on', async () => {
    const tfw = (kind: number, size = 400) => {
      const data = new Uint8Array(size);
      data.set([0xba, 0xbe, 0xca, 0xfe], 0);
      data.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
      data[0x44] = kind;
      data[0x80 + 0x9c] = kind;
      return data;
    };
    const record = (source: string, bytes: number) =>
      JSON.stringify({ schema: 'xy-forever.pack', schema_version: 1, source, runs_on: 'official', bytes });
    seed('/yaffs2/content/dlc/snaps/manifest.json', JSON.stringify({ name: 'Snaps' }));
    seed('/yaffs2/xy-forever/pack-records/snaps/xyf-pack.json', record('snaps.tfw', 12345));
    seed('/yaffs2/content/dlc/tes/a/b.wav', 'x'.repeat(300));
    seed('/yaffs2/xy-forever/packs/dc/manifest.json', JSON.stringify({ name: 'Douglas Carr' }));
    seed('/yaffs2/xy-forever/pack-records/dc/xyf-pack.json', record('dc.tfw', 999));
    seed('/yaffs2/xy-forever/inbox/snaps.tfw', tfw(6)); // imported already: no row
    seed('/yaffs2/xy-forever/inbox/os.tfw', tfw(1)); // an OS update: never a pack
    try {
      const packs = await listPacks(client);
      expect(packs).toEqual([
        { id: 'dc', name: 'Douglas Carr', where: 'retained', source: 'dc.tfw', bytes: 999 },
        { id: 'snaps', name: 'Snaps', where: 'enabled', source: 'snaps.tfw', bytes: 12345 },
        { id: 'tes', name: 'tes', where: 'found', source: '', bytes: 300 },
      ]);
      // the site's list: a found pack's bytes apart
      expect((await readPacks(client, { foundBytes: false })).packs).toEqual([
        ...packs.slice(0, 2),
        { ...packs[2]!, bytes: null },
      ]);
      expect(await foundPackBytes(client, 'tes')).toBe(300);
      await expect(sendPack(client, tfw(1), 'update.tfw', packs)).rejects.toThrow(/OS update/);
      await sendPack(client, tfw(6, 2000), 'field.tfw', packs);
      expect(new Uint8Array(readFileSync(host('/yaffs2/xy-forever/inbox/field.tfw')))).toEqual(tfw(6, 2000));
      const now = await listPacks(client);
      expect(now.at(-1)).toEqual({ id: 'field.tfw', name: 'field', where: 'inbox', source: 'field.tfw', bytes: 2000 });
      expect((await configGet(client)).packs).toEqual({ on: ['snaps', 'field.tfw'], deleted: [] }); // on by default
      await savePackChange(client, now[0]!, 'delete', now);
      await savePackChange(client, now[2]!, 'off', now);
      expect((await configGet(client)).packs).toEqual({ on: ['snaps', 'field.tfw'], deleted: ['dc'], off: ['tes'] });
      // the site's switch: the change taken at once, its write left to the device's quiet moment (never waited for)
      const sent = await savePackChange(client, now[0]!, 'keep', now, { untilWritten: false });
      expect(sent).toEqual({ on: ['snaps', 'field.tfw'], deleted: [], off: ['tes'] });
      expect(await configGet(client)).toMatchObject({ packs: sent, write: 'writing' });
      // snaps marked for deletion, then its .tfw sent again: the new copy keeps it, on, the mark gone
      rmSync(host('/yaffs2/xy-forever/inbox/snaps.tfw'), { force: true }); // the menu removes it (a duplicate)
      const snaps = now.find((p) => p.id === 'snaps')!;
      await savePackChange(client, snaps, 'delete', now);
      expect(packMarked(snaps, (await configGet(client)).packs)).toBe(true);
      await sendPack(client, tfw(6, 900), 'snaps.tfw', now, { untilWritten: false }); // the site's: not waited for
      expect(await configGet(client)).toMatchObject({ write: 'writing' });
      const inputs = (await configGet(client)).packs;
      expect([packMarked(snaps, inputs), packOn(snaps, inputs)]).toEqual([false, true]);
    } finally {
      for (const path of ['content/dlc', 'xy-forever/packs', 'xy-forever/pack-records', 'xy-forever/inbox'])
        rmSync(host(`/yaffs2/${path}`), { recursive: true, force: true });
    }
  });

  test('an inbox file removed between the listing and its read is left out, any other error thrown', async () => {
    const inbox = '/yaffs2/xy-forever/inbox';
    const copy = `${inbox}/copy.tfw`; // (no pack the OP-XY has: the menu leaves it there)
    const tfw = (kind: number) => {
      const data = new Uint8Array(512);
      data.set([0xba, 0xbe, 0xca, 0xfe, 0, 0, 0, 0, 1, 0, 2, 0, 5]);
      data.set([0xbe, 0xef, 0xca, 0xfe, kind], 64);
      return data;
    };
    const record = { schema: 'xy-forever.pack', schema_version: 1, source: 'snaps.tfw', runs_on: 'official', bytes: 5 };
    seed('/yaffs2/content/dlc/snaps/manifest.json', JSON.stringify({ name: 'Snaps' }));
    seed('/yaffs2/xy-forever/pack-records/snaps/xyf-pack.json', JSON.stringify(record));
    const snaps = { id: 'snaps', name: 'Snaps', where: 'enabled', source: 'snaps.tfw', bytes: 5 };
    const field = { id: 'field.tfw', name: 'field', where: 'inbox', source: 'field.tfw', bytes: 512 };
    const read = client.readRange.bind(client);
    const range = vi.spyOn(client, 'readRange');
    /** list with a file in the inbox that is removed just before list reads it. */
    const removedDuring = async <T>(list: () => Promise<T>): Promise<T> => {
      seed(copy, tfw(6));
      let removed = false;
      range.mockImplementation(async (path, ...rest) => {
        if (path === copy) {
          rmSync(host(copy)); // (throws when it is not there)
          removed = true;
        }
        return read(path, ...rest);
      });
      const listed = await list();
      expect(removed).toBe(true); // listed
      return listed;
    };
    try {
      seed(`${inbox}/field.tfw`, tfw(6));
      seed(`${inbox}/os.tfw`, tfw(1));
      expect(await removedDuring(() => readPacks(client))).toEqual({ packs: [snaps, field], held: 2 });
      const bases = await removedDuring(() => libraryBases(client));
      expect(bases.filter((e) => e.pending).map((e) => e.id)).toEqual(['opxy-125']);
      await removedDuring(() => sendPack(client, tfw(6), 'next.tfw', [])); // it counts the packs in the inbox
      expect(existsSync(host(`${inbox}/next.tfw`))).toBe(true);
      range.mockRejectedValue(new XyfError('storage', 'the read failed'));
      for (const list of [() => readPacks(client), () => libraryBases(client)])
        await expect(list()).rejects.toMatchObject({ code: 'storage' });
    } finally {
      range.mockRestore();
      for (const path of ['content/dlc', 'xy-forever/pack-records', 'xy-forever/inbox'])
        rmSync(host(`/yaffs2/${path}`), { recursive: true, force: true });
    }
  });

  test('a pack the OP-XY has sent again under a name saved on already: the menu reads its packs again and removes it', async () => {
    const copy = '/yaffs2/xy-forever/inbox/snaps.tfw';
    const data = new Uint8Array(512);
    data.set([0xba, 0xbe, 0xca, 0xfe]);
    data.set([0xbe, 0xef, 0xca, 0xfe, 6], 64);
    const record = { schema: 'xy-forever.pack', schema_version: 1, source: 'snaps.tfw', runs_on: 'official', bytes: 5 };
    seed('/yaffs2/content/dlc/snaps/manifest.json', JSON.stringify({ name: 'Snaps' }));
    seed('/yaffs2/xy-forever/pack-records/snaps/xyf-pack.json', JSON.stringify(record));
    try {
      const saved = { id: 'snaps.tfw', source: 'snaps.tfw', where: 'inbox' } as const;
      await savePackChange(client, saved, 'on', []);
      await advance(sim!.control, 10_000); // the menu's own reading after that change is over
      await sendPack(client, data, 'snaps.tfw', [], { untilWritten: false }); // (packs not given: not refused)
      await until(sim!.control, 'the copy removed by the menu', () => !existsSync(host(copy)));
    } finally {
      for (const path of ['content/dlc', 'xy-forever/pack-records', 'xy-forever/inbox'])
        rmSync(host(`/yaffs2/${path}`), { recursive: true, force: true });
    }
  });

  test('a pack turned on while another is being sent stays on', async () => {
    const data = new Uint8Array(512);
    data.set([0xba, 0xbe, 0xca, 0xfe]);
    data.set([0xbe, 0xef, 0xca, 0xfe, 6], 64);
    const record = { schema: 'xy-forever.pack', schema_version: 1, source: 'dc.tfw', runs_on: 'official', bytes: 5 };
    seed('/yaffs2/xy-forever/packs/dc/manifest.json', JSON.stringify({ name: 'Douglas Carr' }));
    seed('/yaffs2/xy-forever/pack-records/dc/xyf-pack.json', JSON.stringify(record));
    try {
      const packs = await listPacks(client);
      const dc = packs.find((p) => p.id === 'dc')!;
      await savePackChange(client, dc, 'off', packs);
      const sender: FileSender = {
        send: async (path, bytes) => {
          await savePackChange(client, dc, 'on', packs); // (at the OP-XY, or by its menu removing a copy of it)
          seed(path, bytes.slice());
        },
      };
      await sendPack(client, data, 'next.tfw', packs, { sender });
      const { on } = (await configGet(client)).packs!;
      expect(on).toEqual(expect.arrayContaining(['dc', 'next.tfw']));
    } finally {
      for (const path of ['xy-forever/packs', 'xy-forever/pack-records', 'xy-forever/inbox'])
        rmSync(host(`/yaffs2/${path}`), { recursive: true, force: true });
    }
  });

  test('multiple pending firmware packages, counted separately and never selected by upload', async () => {
    const data = new Uint8Array(512);
    data.set([0xba, 0xbe, 0xca, 0xfe]);
    data.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
    const inbox = '/yaffs2/xy-forever/inbox';
    const startup = (await configGet(client)).base;
    try {
      data.set([1, 0, 2, 0, 1], 8);
      expect((await addFirmwareTfw(client, data)).outcome).toBe('installed');
      for (const n of [5, 6]) {
        data[12] = n;
        const sender: FileSender = {
          send: async (path, bytes) => {
            expect(path).toMatch(/\/tmp\/pkg-/); // never in the inbox before its check
            const file = bytes.slice();
            if (n === 6) file[350] = 1; // damaged MTP upload must fall back to verified serial
            seed(path, file);
          },
        };
        const added = await addFirmwareTfw(client, data, { sender });
        expect(added).toMatchObject({ id: `opxy-12${n}`, name: `OP-XY 1.2.${n}`, outcome: 'queued' });
        expect(readFileSync(host(`${inbox}/${added.id}.tfw`))).toEqual(Buffer.from(data));
        expect((await addFirmwareTfw(client, data)).outcome).toBe('pending');
        const changed = data.slice();
        changed[350] = 7;
        await expect(addFirmwareTfw(client, changed)).rejects.toThrow(/different file is queued/);
        expect(readFileSync(host(`${inbox}/${added.id}.tfw`))).toEqual(Buffer.from(data));
      }
      expect(readdirSync(host(inbox)).sort()).toEqual(['opxy-125.tfw', 'opxy-126.tfw']);
      const entries = (await libraryBases(client)).filter((e) => e.pending);
      expect(entries.map((e) => e.id).sort()).toEqual(['opxy-125', 'opxy-126']);
      expect((await readPacks(client)).held).toBe(0);
      expect((await configGet(client)).base).toBe(startup);
      for (const entry of entries) {
        await setStartup(client, entry.id);
        expect((await configGet(client)).base).toBe(entry.id);
      }
      await setStartup(client, startup);
    } finally {
      rmSync(host(inbox), { recursive: true, force: true });
    }
  });

  test('an upload cut before its check (the tab closed) is gone after the next one, never in the inbox', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const data = new Uint8Array(512);
    data.set([0xba, 0xbe, 0xca, 0xfe]);
    data.set([1, 0, 2, 0, 5], 8);
    data.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
    const inbox = '/yaffs2/xy-forever/inbox';
    /** Starts an upload whose file arrives whole, then nothing more is heard from the page. Resolves with its path. */
    const cut = (upload: (sender: FileSender) => Promise<unknown>) =>
      new Promise<string>((sent, failed) => {
        const send: FileSender['send'] = (path, bytes) => {
          seed(path, bytes);
          sent(path);
          return new Promise(() => {});
        };
        upload({ send }).catch(failed);
      });
    // the test before's startup pick saved first: a job that starts before the sweep ends it (until the next upload)
    while ((await configGet(client)).write === 'writing') await client.pause(200);
    try {
      const left = [
        await cut((sender) => addFirmwareTfw(client, data, { sender })),
        await cut((sender) => addFirmware(client, stock, { name: 'Cut' }, { sender })),
      ];
      expect(left.map((path) => existsSync(host(path)))).toEqual([true, true]);
      const sender: FileSender = { send: async (path, bytes) => seed(path, bytes) };
      expect((await addFirmwareTfw(client, data, { sender })).outcome).toBe('queued');
      expect(readdirSync(host(inbox))).toEqual(['opxy-125.tfw']);
      await expect
        .poll(
          async () => {
            await client.listDir('/yaffs2'); // the device's sweep takes a step per turn
            return readdirSync(host('/yaffs2/xy-forever/tmp')).filter((n) => !n.startsWith('pkg-v1-'));
          },
          { timeout: 10_000 },
        )
        .toEqual([]);
    } finally {
      rmSync(host(inbox), { recursive: true, force: true });
    }
  });

  test('the recovery .tfw sent again while it waits in the inbox is queued, nothing sent; another file there is named', async () => {
    const archive = new Uint8Array(512).fill(7); // it and its stored copy hash as the original 1.2.1 .tfw does
    const original = Uint8Array.from(Buffer.from(STOCK_ARCHIVE_SHA256, 'hex'));
    const own = Buffer.from(await sha256(archive));
    const digest = crypto.subtle.digest.bind(crypto.subtle);
    const hashes = vi.spyOn(crypto.subtle, 'digest').mockImplementation(async (algorithm, bytes) => {
      const hash = await digest(algorithm, bytes);
      return own.equals(new Uint8Array(hash)) ? original.buffer : hash;
    });
    const fileSha256 = client.fileSha256.bind(client);
    const stored = vi.spyOn(client, 'fileSha256').mockImplementation(async (...asked) => {
      const hash = await fileSha256(...asked);
      return own.equals(hash) ? original : hash;
    });
    const send = vi.fn<FileSender['send']>(async (path, bytes) => seed(path, bytes));
    const queued = '/yaffs2/xy-forever/inbox/recovery-121.tfw';
    try {
      expect(await supplyRecovery(client, archive, { sender: { send } })).toEqual({ queued: true });
      expect(await supplyRecovery(client, archive, { sender: { send } })).toEqual({ queued: true });
      expect(send).toHaveBeenCalledTimes(1);
      expect(new Uint8Array(readFileSync(host(queued)))).toEqual(archive);
      for (const other of [archive.map((byte) => byte + 1), archive.slice(1)]) {
        seed(queued, other);
        await expect(supplyRecovery(client, archive, { sender: { send } })).rejects.toThrow(/different recovery-121/);
        expect(new Uint8Array(readFileSync(host(queued)))).toEqual(other);
      }
      expect(send).toHaveBeenCalledTimes(1);
    } finally {
      hashes.mockRestore();
      stored.mockRestore();
      rmSync(dirname(host(queued)), { recursive: true, force: true });
    }
  });

  test('the pack limit: on, off and the inbox count as the OP-XY counts them; a pack past it refused, nothing sent', async () => {
    const tfw = (kind: number, n: number, size = 400) => {
      const data = new Uint8Array(size);
      data.set([0xba, 0xbe, 0xca, 0xfe], 0);
      data.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
      data[0x44] = kind;
      data[0x80 + 0x9c] = kind;
      data.set([n, n >> 8], 0x80 + 0x9c + 1); // its own identity: no copy of another
      return data;
    };
    const record = (source: string) =>
      JSON.stringify({ schema: 'xy-forever.pack', schema_version: 1, source, runs_on: 'official', bytes: 1 });
    seed('/yaffs2/content/dlc/snaps/manifest.json', JSON.stringify({ name: 'Snaps' }));
    seed('/yaffs2/xy-forever/pack-records/snaps/xyf-pack.json', record('snaps.tfw'));
    seed('/yaffs2/content/dlc/tes/a.wav', 'x'); // found: no records
    seed('/yaffs2/xy-forever/packs/dc/manifest.json', JSON.stringify({ name: 'Douglas Carr' }));
    seed('/yaffs2/xy-forever/pack-records/dc/xyf-pack.json', record('dc.tfw'));
    seed('/yaffs2/xy-forever/packs/bare/manifest.json', '{}'); // retained without records: not a pack
    seed('/yaffs2/xy-forever/inbox/os.tfw', tfw(1, 0)); // firmware has its own limit
    seed('/yaffs2/xy-forever/inbox/notes.txt', 'x'); // not a .tfw: not counted
    const limit = (await configGet(client)).packLimit;
    for (let i = 1; i <= limit - 4; i++) seed(`/yaffs2/xy-forever/inbox/p${i}.tfw`, tfw(6, i));
    try {
      let list = await readPacks(client);
      expect([list.packs.length, list.held]).toEqual([limit - 1, limit - 1]);
      await sendPack(client, tfw(6, 1000), 'last.tfw', list.packs, { untilWritten: false });
      list = await readPacks(client);
      expect([list.packs.length, list.held]).toEqual([limit, limit]);
      const saved = await configGet(client);
      const error = await failure(sendPack(client, tfw(6, 1001), 'more.tfw', list.packs));
      expect(error.message).toBe(packsFullText(limit));
      expect(error.message).toMatch(/^256 sound packs are on your OP-XY: the most it holds\./);
      expect(existsSync(host('/yaffs2/xy-forever/inbox/more.tfw'))).toBe(false);
      expect((await configGet(client)).packs).toEqual(saved.packs); // nothing saved
      // more copied in by hand: held tells, past the limit
      seed('/yaffs2/xy-forever/inbox/hand.tfw', tfw(6, 1002));
      expect((await readPacks(client)).held).toBe(limit + 1);
      // one removed: room for one again
      rmSync(host('/yaffs2/xy-forever/inbox/hand.tfw'));
      rmSync(host('/yaffs2/xy-forever/inbox/p1.tfw'));
      list = await readPacks(client);
      expect(list.held).toBe(limit - 1);
      await sendPack(client, tfw(6, 1001), 'more.tfw', list.packs, { untilWritten: false });
      expect(existsSync(host('/yaffs2/xy-forever/inbox/more.tfw'))).toBe(true);
    } finally {
      for (const path of ['content/dlc', 'xy-forever/packs', 'xy-forever/pack-records', 'xy-forever/inbox'])
        rmSync(host(`/yaffs2/${path}`), { recursive: true, force: true });
    }
  });

  test('a file sent beside serial (MTP) is checked by hash and moved in; serial when the sender fails or its bytes differ', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const pack = new Uint8Array(2000);
    pack.set([0xba, 0xbe, 0xca, 0xfe], 0);
    pack.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
    pack[0x44] = pack[0x80 + 0x9c] = 6;
    const sent: string[] = [];
    // MTP as the device takes it: the file appears at its path (bent: one byte changed on the way)
    const mtp = (bent = false): FileSender => ({
      send: async (path, data, onProgress) => {
        sent.push(path);
        const copy = data.slice();
        if (bent) copy[100]! ^= 1;
        seed(path, copy);
        onProgress?.(1);
      },
    });
    const busy: FileSender = {
      send: async (path) => {
        sent.push(path);
        throw new Error('Another app is using your OP-XY.');
      },
    };
    const call = vi.spyOn(client, 'call');
    const serial = () =>
      call.mock.calls.filter(([n]) => n === 'file.write_begin').map(([, r]) => (r as { path: string }).path);
    const aside = () => readdirSync(host('/yaffs2/xy-forever/tmp')).filter((n) => n.startsWith('pkg-'));
    let folder = '';
    try {
      const progress: number[] = [];
      const added = await addFirmware(
        client,
        stock,
        { name: 'By MTP' },
        { sender: mtp(), onProgress: (done) => progress.push(done) },
      );
      folder = host(`/yaffs2/xy-forever/firmware/${added.id}`);
      expect(new Uint8Array(readFileSync(join(folder, 'os.ldr')))).toEqual(stock);
      expect(sent).toHaveLength(1);
      expect(serial().filter((p) => p.endsWith('/os.ldr'))).toEqual([]); // only its manifest and file list
      expect(progress.at(-1)).toBe(stock.length);
      expect(aside()).toEqual([]);
      for (const sender of [busy, mtp(true)]) {
        call.mockClear();
        await addFirmware(client, stock, { replace: added.id }, { sender });
        expect(serial().filter((p) => p.endsWith('/os.ldr'))).toHaveLength(1);
        expect(new Uint8Array(readFileSync(join(folder, 'os.ldr')))).toEqual(stock);
        expect(aside()).toEqual([]);
      }
      call.mockClear();
      await sendPack(client, pack, 'fast.tfw', await listPacks(client), { sender: mtp() });
      expect(serial()).toEqual([]);
      expect(new Uint8Array(readFileSync(host('/yaffs2/xy-forever/inbox/fast.tfw')))).toEqual(pack);
      for (const [name, sender] of [
        ['bent.tfw', mtp(true)],
        ['busy.tfw', busy],
      ] as const) {
        call.mockClear();
        await sendPack(client, pack, name, await listPacks(client), { sender });
        expect(serial()).toEqual([`/yaffs2/xy-forever/inbox/${name}`]);
        expect(new Uint8Array(readFileSync(host(`/yaffs2/xy-forever/inbox/${name}`)))).toEqual(pack);
      }
      expect(sent).toHaveLength(6);
    } finally {
      call.mockRestore();
      rmSync(host('/yaffs2/xy-forever/inbox'), { recursive: true, force: true });
      if (folder) rmSync(folder, { recursive: true, force: true });
    }
  });

  test('a .tfw sent says when every byte is out and the OP-XY checks the stored file: by MTP, over serial, and again after a failed check', async () => {
    const pack = new Uint8Array(3000);
    pack.set([0xba, 0xbe, 0xca, 0xfe], 0);
    pack.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
    pack[0x44] = pack[0x80 + 0x9c] = 6;
    const mtp = (bent = false): FileSender => ({
      send: async (path, data, onProgress) => {
        const copy = data.slice();
        if (bent) copy[100]! ^= 1;
        seed(path, copy);
        onProgress?.(1);
      },
    });
    // what the page hears (all sent, the check) and the commands that check the stored file, in order
    const events: string[] = [];
    const original = client.call.bind(client);
    const call = vi.spyOn(client, 'call').mockImplementation(((name: string, request: unknown, options: unknown) => {
      if (name === 'file.hash' || name === 'file.write_end') events.push(name);
      return original(name as never, request as never, options as never);
    }) as typeof client.call);
    const send = async (name: string, sender?: FileSender): Promise<string[]> => {
      events.length = 0;
      await sendPack(client, pack, name, await listPacks(client), {
        sender,
        untilWritten: false,
        onProgress: (done, total) => done === total && events.push('all sent'),
        onCheck: () => events.push('check'),
      });
      return [...events];
    };
    try {
      expect(await send('mtp.tfw', mtp())).toEqual(['all sent', 'check', 'file.hash']);
      expect(await send('serial.tfw')).toEqual(['all sent', 'check', 'file.write_end']);
      // a copy that differs: sent again over serial, its progress and its check again
      expect(await send('bent.tfw', mtp(true))).toEqual([
        'all sent',
        'check',
        'file.hash',
        'all sent',
        'check',
        'file.write_end',
      ]);
    } finally {
      call.mockRestore();
      rmSync(host('/yaffs2/xy-forever/inbox'), { recursive: true, force: true });
    }
  });

  test('an upload while the menu has still to save what it read of the .tfw before: the save waits for its end', async () => {
    const inbox = '/yaffs2/xy-forever/inbox';
    const data = new Uint8Array(64).fill(1);
    const begin = { path: `${inbox}/during.bin`, size: data.length, crc: crc32(data), sha256: await sha256(data) };
    try {
      // The menu saves the packs switched on, reads the new .tfw, then saves its facts: the upload starts at each of
      // these, and sends nothing for longer than the menu waits between them
      for (const [i, after] of [1000, 1200, 1400, 1600, 1800].entries()) {
        const pack = new Uint8Array(3000);
        pack.set([0xba, 0xbe, 0xca, 0xfe], 0);
        pack.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
        pack[0x44] = 6;
        pack.fill(0xa0 + i, 0x80 + 0x9c, 0x80 + 0x9c + 32); // its identity: each one is read
        await sendPack(client, pack, `facts${i}.tfw`, await listPacks(client), { untilWritten: false });
        await client.pause(after);
        await whenFree(client, () => client.call('file.write_begin', begin));
        await client.pause(700);
        await client.call('file.write_data', { offset: 0, data });
        await client.call('file.write_end', undefined);
        const facts = host('/yaffs2/xy-forever/inbox-packs.json');
        await until(
          sim!.control,
          'its facts saved',
          () => existsSync(facts) && readFileSync(facts, 'utf8').includes(`"${(0xa0 + i).toString(16).repeat(8)}"`),
        );
      }
    } finally {
      rmSync(host(inbox), { recursive: true, force: true });
    }
  });

  test('after a .tfw is sent, the packs, the firmware list and a file delete wait out the job the OP-XY starts', async () => {
    const data = new Uint8Array(2000);
    data.set([0xba, 0xbe, 0xca, 0xfe], 0);
    data.set([0xbe, 0xef, 0xca, 0xfe], 0x40);
    data[0x44] = 6;
    const original = client.call.bind(client);
    let job: { phase: number; steps: number } | null = null,
      polls = 0;
    // the device's own read of the new .tfw (pack_import_start's peek): file commands answer busy while it runs
    const call = vi.spyOn(client, 'call').mockImplementation(((name: string, request: unknown, options: unknown) => {
      if (job && job.phase < 8 && name.startsWith('file.'))
        return Promise.reject(
          new XyfError('busy', `${name}: the device answered busy`, { command: name as 'file.list', status: 15 }),
        );
      if (job && name === 'job.status') {
        polls++;
        const now = { job: 7, ...job };
        if (++job.steps === 4) job.phase = 9; // done after a few steps
        return Promise.resolve(now);
      }
      return original(name as never, request as never, options as never);
    }) as typeof client.call);
    const read = [
      async () => expect((await listPacks(client)).map((p) => p.id)).toContain('peeked.tfw'),
      async () => expect((await libraryBases(client)).map((b) => b.id)).toContain('opxy-121'),
      async () => {
        seed('/yaffs2/xy-forever/inbox/other.bin', 'x');
        await client.deleteFile('/yaffs2/xy-forever/inbox/other.bin');
        expect(existsSync(host('/yaffs2/xy-forever/inbox/other.bin'))).toBe(false);
      },
    ];
    try {
      await sendPack(client, data, 'peeked.tfw', await listPacks(client));
      for (const step of read) {
        job = { phase: 2, steps: 0 };
        polls = 0;
        await step();
        expect(polls).toBeGreaterThan(3);
      }
    } finally {
      call.mockRestore();
      rmSync(host('/yaffs2/xy-forever/inbox'), { recursive: true, force: true });
    }
  });

  test('Open-XY .zip: added with content, switched in/out, automatically re-switched on active replace, and renamed', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const officialCatalog = readFileSync(host('/yaffs2/content/op1_factory.json'));
    const officialSha = createHash('sha256').update(officialCatalog).digest('hex');
    const contentListPath = host('/yaffs2/xy-forever/firmware/opxy-121/content.sha256');
    const hadContentList = existsSync(contentListPath);
    if (!hadContentList) {
      writeFileSync(contentListPath, `${officialSha}  op1_factory.json\n`);
      writeFileSync(host('/yaffs2/xy-forever/firmware/opxy-121/firmware.version'), '1.2.1\n');
    }

    const zip = (osLdr: Uint8Array, content: Record<string, string>, selected: string[]) =>
      openXyZip({ osLdr, content, layout: { format: 'opxy-layout/1', profile: 'opxy-1.2.1', selected } });

    const build1 = otherBuild(stock);
    const build2 = otherBuild(build1);
    const bundle1 = await parseOpenXyZip(
      zip(
        build1,
        {
          'op1_factory.json': '{"openxy":1}\n',
          'display/fm2op.svg': '<svg id="1"/>',
          'aux_presets/conductor/init.json': '{"v":1}\n',
        },
        ['fm2op', 'conductor'],
      ),
    );
    const bundle2 = await parseOpenXyZip(
      zip(
        build2,
        {
          'op1_factory.json': '{"openxy":2}\n',
          'display/ether.svg': '<svg id="2"/>',
          'aux_presets/conductor/init.json': '{"v":2}\n',
        },
        ['ether', 'conductor'],
      ),
    );

    const added = await addOpenXyFirmware(client, bundle1, { name: 'Open-XY 0.0.8' });
    expect(added).toEqual({ id: 'user-open-xy-0-0-8', name: 'Open-XY 0.0.8', replaced: false, switched: false });
    const folder = host(`/yaffs2/xy-forever/firmware/${added.id}`);
    expect(JSON.parse(readFileSync(join(folder, 'manifest.json'), 'utf8'))).toMatchObject({
      name: 'Open-XY 0.0.8',
      kind: 'open-xy',
      content: 'open-xy',
      machines: 2,
    });
    expect(readFileSync(join(folder, 'content/aux_presets/conductor/init.json'), 'utf8')).toBe('{"v":1}\n');

    // Rename preserves content/ subtree cleanly.
    await renameFirmware(client, added.id, 'Open-XY Live');
    expect(readFileSync(join(folder, 'content/aux_presets/conductor/init.json'), 'utf8')).toBe('{"v":1}\n');
    expect((await libraryBases(client)).find((b) => b.id === added.id)?.name).toBe('Open-XY Live');

    // Selecting it automatically switches /yaffs2/content/ to its files.
    const activated = await makeDefault(client, added.id);
    expect(activated.switched).toBe(true);
    expect(readFileSync(host('/yaffs2/content/op1_factory.json'), 'utf8')).toBe('{"openxy":1}\n');
    expect(readFileSync(host('/yaffs2/content/display/fm2op.svg'), 'utf8')).toBe('<svg id="1"/>');
    expect(readFileSync(host('/yaffs2/content/aux_presets/conductor/init.json'), 'utf8')).toBe('{"v":1}\n');

    // Replacing while active automatically restores official, publishes the new bundle, and installs the new content.
    const stages: FirmwareStage['kind'][] = [];
    const replaced = await addOpenXyFirmware(
      client,
      bundle2,
      { replace: added.id },
      {
        onStage: (s) => {
          if (stages.at(-1) !== s.kind) stages.push(s.kind);
        },
      },
    );
    expect(replaced).toEqual({ id: added.id, name: 'Open-XY Live', replaced: true, switched: true });
    expect(stages).toEqual(['restore-official', 'upload', 'install-content']);
    expect(existsSync(host('/yaffs2/content/display/fm2op.svg'))).toBe(false);
    expect(readFileSync(host('/yaffs2/content/display/ether.svg'), 'utf8')).toBe('<svg id="2"/>');
    expect(readFileSync(host('/yaffs2/content/aux_presets/conductor/init.json'), 'utf8')).toBe('{"v":2}\n');
    expect(readFileSync(host('/yaffs2/content/op1_factory.json'), 'utf8')).toBe('{"openxy":2}\n');

    // Switching back to OP-XY 1.2.1 removes the Open-XY files and restores the official catalog.
    const restored = await makeDefault(client, 'opxy-121');
    expect(restored.switched).toBe(true);
    expect(existsSync(host('/yaffs2/content/display/ether.svg'))).toBe(false);
    expect(existsSync(host('/yaffs2/content/aux_presets/conductor/init.json'))).toBe(false);
    expect(readFileSync(host('/yaffs2/content/op1_factory.json'))).toEqual(officialCatalog);

    // Replacing an active Open-XY entry with a bare .ldr restores official content so no stale files remain.
    await makeDefault(client, added.id);
    expect(existsSync(host('/yaffs2/content/display/ether.svg'))).toBe(true);
    await addFirmware(client, build1, { replace: added.id });
    expect(existsSync(host('/yaffs2/content/display/ether.svg'))).toBe(false);
    expect(readFileSync(host('/yaffs2/content/op1_factory.json'))).toEqual(officialCatalog);

    // Back to opxy-121 and tidy up.
    await makeDefault(client, 'opxy-121');
    rmSync(folder, { recursive: true, force: true });
  }, 60_000);

  test('Open-XY loader .zip: packages sent whole, settings merged last, nothing else in open-xy/ touched', async () => {
    const stock = new Uint8Array(readFileSync(sims.fixtures['stock_os_ldr']!));
    const osLdr = otherBuild(stock);
    const loader = { 'modules/karplus.xymod': xymod('karplus'), 'modules/weave.xymod': xymod('weave') };
    const machines = { karplus: { engine: 191, page: 251 }, gone: { engine: 9, page: 9 } };
    const layout = { format: 'opxy-layout/1', profile: 'opxy-1.2.1', selected: [], machines };
    const parse = (files: Record<string, Uint8Array>) =>
      parseOpenXyZip(
        openXyZip({ osLdr, layout, loader: { ...files, 'settings.json': modSettings(['karplus', 'weave']) } }),
      );
    const settings = '/yaffs2/open-xy/settings.json';
    const state = '/yaffs2/open-xy/state.json';
    const read = () => JSON.parse(readFileSync(host(settings), 'utf8')) as Record<string, unknown>;
    const write = vi.spyOn(client, 'writeFile');
    const written = () => write.mock.calls.map(([path]) => path).filter((path) => path.startsWith('/yaffs2/open-xy/'));
    try {
      // A fresh OP-XY: the folders are made, the packages go before the entry, settings.json is the last write
      const added = await addOpenXyFirmware(client, await parse(loader), { name: 'Loader' });
      expect(added).toEqual({ id: 'user-loader', name: 'Loader', replaced: false, switched: false, mods: 'on' });
      expect(written()).toEqual([
        '/yaffs2/open-xy/modules/karplus.xymod',
        '/yaffs2/open-xy/modules/weave.xymod',
        state,
        settings,
      ]);
      // karplus keeps the number that projects made with an earlier build know it by
      const numbers = { karplus: { engine: 191, page: 251 } };
      expect(JSON.parse(readFileSync(host(state), 'utf8'))).toMatchObject({ numbers, skipped: {} });
      expect(write.mock.calls.at(-1)![0]).toBe(settings);
      expect(new Uint8Array(readFileSync(host('/yaffs2/open-xy/modules/weave.xymod')))).toEqual(
        loader['modules/weave.xymod'],
      );
      expect(existsSync(host('/yaffs2/xy-forever/firmware/user-loader/open-xy'))).toBe(false);

      // The owner's own mod, options and unknown fields stay; only the package that differs is sent
      seed('/yaffs2/open-xy/modules/mine.xymod', 'mine');
      seed('/yaffs2/open-xy/state.json', 'state');
      const own = {
        schema: 'open-xy.settings',
        schema_version: 1,
        note: 'keep',
        modules: { mine: { enabled: true }, karplus: { enabled: false, pad: 3 } },
        options: { volume: 5 },
      };
      seed(settings, JSON.stringify(own));
      write.mockClear();
      const next = { ...loader, 'modules/weave.xymod': xymod('weave', { version: '2' }) };
      expect(await addOpenXyFirmware(client, await parse(next), { replace: 'user-loader' })).toMatchObject({
        replaced: true,
        mods: 'on',
      });
      expect(written()).toEqual(['/yaffs2/open-xy/modules/weave.xymod', settings]);
      expect(read()).toEqual({
        ...own,
        modules: { ...own.modules, weave: { enabled: true } }, // karplus, there and off, stays off
      });
      expect(readFileSync(host('/yaffs2/open-xy/modules/mine.xymod'), 'utf8')).toBe('mine');
      expect(readFileSync(host('/yaffs2/open-xy/state.json'), 'utf8')).toBe('state');

      // Copies that an interrupted send of Open-XY's own site left: gone on from while their files are missing or
      // damaged, and then done with; beside a whole file they say nothing
      const copy = (path: string) => path.replace('.json', '.previous.json');
      const held = `{"schema":"open-xy.state","schema_version":1,"numbers":{"karplus":{"engine":5,"page":6}}}`;
      seed(copy(settings), JSON.stringify(own));
      rmSync(host(settings));
      seed(copy(state), held);
      rmSync(host(state));
      expect([...(await installedMods(client)).settings.on]).toEqual(
        Object.entries(own.modules).flatMap(([id, { enabled }]) => (enabled ? [id] : [])),
      );
      const weave = { weave: { engine: 7, page: 8 } };
      await keepNumbers(client, new Map([['weave', { pool: 'engine', number: 7, page: 8 }]]), {});
      expect(await enableMods(client, ['weave'], {})).toBe(true);
      expect(read()).toEqual({ ...own, modules: { ...own.modules, weave: { enabled: true } } });
      expect(JSON.parse(readFileSync(host(state), 'utf8'))).toMatchObject({
        numbers: { karplus: { engine: 5, page: 6 }, ...weave },
      });
      for (const path of [settings, state]) expect(existsSync(host(copy(path)))).toBe(false);
      seed(copy(settings), '{"schema":"open-xy.settings","schema_version":1,"modules":{"stale":{"enabled":true}}}');
      expect(await enableMods(client, ['karplus'], {})).toBe(true);
      expect(read()['modules']).not.toHaveProperty('stale');
      // A state.json with an entry this client doesn't know, or a newer version's, is whole: an old copy says nothing
      const seven = new Map([['weave', { pool: 'engine', number: 7, page: 8 } as const]]);
      for (const [version, later] of [
        [1, '"later": {"bank": 1}, "weave": {"engine": 4, "page": 9}'],
        [2, '"later": 1'],
      ] as const) {
        const whole = `{"schema":"open-xy.state","schema_version":${version},"numbers":{${later}}}`;
        seed(state, whole);
        seed(copy(state), held);
        await keepNumbers(client, seven, {});
        expect(readFileSync(host(state), 'utf8')).toBe(whole);
      }
      rmSync(host(copy(state)));
      // A state.json the loader set aside as damaged: no number is given out
      rmSync(host(state));
      seed('/yaffs2/open-xy/state.damaged.json', '{');
      await keepNumbers(client, new Map([['weave', { pool: 'engine', number: 7, page: 8 }]]), {});
      expect(existsSync(host(state))).toBe(false);

      // A package that fails on the way: its name still holds the whole old file, and nothing after it is written
      const old = readFileSync(host('/yaffs2/open-xy/modules/weave.xymod'));
      write.mockClear();
      const real = client.call.bind(client);
      const call = vi
        .spyOn(client, 'call')
        .mockImplementation(((name: string, ...rest: unknown[]) =>
          name === 'file.write_end'
            ? Promise.reject(new XyfError('disconnected', 'cut'))
            : (real as (...args: unknown[]) => unknown)(name, ...rest)) as typeof client.call);
      try {
        await expect(addOpenXyFirmware(client, await parse(loader), { replace: 'user-loader' })).rejects.toThrow('cut');
      } finally {
        call.mockRestore();
      }
      expect(written()).toEqual(['/yaffs2/open-xy/modules/weave.xymod']);
      expect(readFileSync(host('/yaffs2/open-xy/modules/weave.xymod'))).toEqual(old);
      await client.call('file.write_end', undefined).catch(() => {}); // ends the write left open
    } finally {
      write.mockRestore();
      rmSync(host('/yaffs2/open-xy'), { recursive: true, force: true });
      rmSync(host('/yaffs2/xy-forever/firmware/user-loader'), { recursive: true, force: true });
    }
  });

  describe('one Open-XY that loads mods', () => {
    const OPEN_XY = '/yaffs2/open-xy';
    const SETTINGS = `${OPEN_XY}/settings.json`;
    const STATE = `${OPEN_XY}/state.json`;
    const NEWER = `${OPEN_XY}/settings.newer.json`;
    const CRASHES = ['logs/starting.json', 'logs/starting-gui.json', 'crash.json', 'next-start.json'];
    const id = 'user-open-xy';
    const folder = (entry = id) => host(`/yaffs2/xy-forever/firmware/${entry}`);
    const text = (path: string) => readFileSync(host(path), 'utf8');
    const read = (path: string) => JSON.parse(text(path)) as Record<string, unknown>;
    const saved = async () => (await configGet(client)).base;
    const build = (word: number, version: string, more: Parameters<typeof openXyZip>[0] = {}) =>
      parseOpenXyZip(
        openXyZip({
          osLdr: ldrImage(word),
          version,
          content: { 'op1_factory.json': `{"build":${word}}\n`, [`display/b${word}.svg`]: '<svg/>' },
          layout: {
            format: 'opxy-layout/1',
            profile: 'opxy-1.2.1',
            selected: [],
            machines: { dust: { engine: 191, page: 251 } },
          },
          loader: {
            'modules/dust.xymod': xymod('dust', { version }),
            'modules/silt.xymod': xymod('silt'),
            'settings.json': modSettings(['dust', 'silt']),
          },
          ...more,
        }),
      );
    /** What an Open-XY can leave behind that would keep an older one's mods off. dust is there and off; silt was deleted,
     * its entry still off. */
    const leftovers = () => {
      rmSync(host(`${OPEN_XY}/modules/silt.xymod`));
      seed(
        SETTINGS,
        JSON.stringify({
          schema: 'open-xy.settings',
          schema_version: 2,
          modules: {
            dust: { enabled: false },
            silt: { enabled: false },
            halo: { enabled: true, new: 1 },
            moth: { enabled: false },
            odd: { enabled: 'maybe' },
          },
          options: { halo: { tone: [1] } },
        }),
      );
      seed(
        STATE,
        JSON.stringify({
          schema: 'open-xy.state',
          schema_version: 1,
          numbers: { halo: { engine: 7, page: 90 }, gone: { effect: 8, page: 91 } },
          skipped: { halo: { crc32: '0012abcd', reason: 'crashed' } },
        }),
      );
      const newer = { schema: 'x', schema_version: 2 };
      seed(`${OPEN_XY}/logs/starting.json`, JSON.stringify({ ...newer, attempts: 2 }));
      seed(`${OPEN_XY}/logs/starting-gui.json`, JSON.stringify({ schema: 'x', schema_version: 1, attempts: 2 }));
      seed(`${OPEN_XY}/crash.json`, JSON.stringify({ schema: 'x', schema_version: 1, unattributed_in_a_row: 2 }));
      seed(`${OPEN_XY}/next-start.json`, JSON.stringify(newer));
    };
    const numbers = {
      dust: { engine: 191, page: 251 },
      gone: { effect: 8, page: 91 },
      halo: { engine: 7, page: 90 },
    };
    /** Everything in place for the mods to load, with nothing lost. */
    const finished = (wasNewer: string) => {
      expect(read(STATE)).toMatchObject({ numbers, skipped: {} });
      for (const path of CRASHES) expect(existsSync(host(`${OPEN_XY}/${path}`)), path).toBe(false);
      expect(text(NEWER)).toBe(wasNewer);
      expect(read(SETTINGS)).toEqual({
        schema: 'open-xy.settings',
        schema_version: 1,
        modules: {
          dust: { enabled: false },
          halo: { enabled: true },
          moth: { enabled: false },
          silt: { enabled: true },
        },
        options: {},
      });
      expect(existsSync(host(`${OPEN_XY}/modules/silt.xymod`))).toBe(true);
    };
    const official = () => {
      const catalog = readFileSync(host('/yaffs2/content/op1_factory.json'));
      const list = `${createHash('sha256').update(catalog).digest('hex')}  op1_factory.json\n`;
      seed('/yaffs2/xy-forever/firmware/opxy-121/content.sha256', list);
      seed('/yaffs2/xy-forever/firmware/opxy-121/firmware.version', '1.2.1\n');
    };
    const tidy = async () => {
      await makeDefault(client, 'opxy-121');
      for (const name of readdirSync(host('/yaffs2/xy-forever/firmware')))
        if (/^(user-|previous$)/.test(name)) rmSync(folder(name), { recursive: true, force: true });
      rmSync(host(OPEN_XY), { recursive: true, force: true });
    };

    test('stable to beta and back: the same entry, its name, the startup choice, numbers and other mods; mods can load', async () => {
      official();
      try {
        const beta = await build(2, '0.3.0', { mutateBuild: (b) => void (b['channel'] = 'beta') });
        const first = await addOpenXyFirmware(client, await build(1, '0.2.0'), { name: 'Open-XY' });
        expect(first).toEqual({ id, name: 'Open-XY', replaced: false, switched: false, mods: 'on' });
        await renameFirmware(client, id, 'Mine');
        await makeDefault(client, id);
        expect(firmwareName((await findOpenXy(client))!)).toBe('Mine 0.2.0');

        // By the name a site gives: in place, whatever it is, with its content
        expect(await addOpenXyFirmware(client, beta, { name: 'Open-XY' })).toEqual({
          id,
          name: 'Mine',
          replaced: true,
          switched: true,
          mods: 'on',
        });
        expect(firmwareName((await findOpenXy(client))!)).toBe('Mine 0.3.0 beta');
        expect(text('/yaffs2/content/op1_factory.json')).toBe('{"build":2}\n');

        // Back, from settings only the beta reads, a skipped mod and two crashes that name none
        leftovers();
        const newer = text(SETTINGS);
        const back = await addOpenXyFirmware(client, await build(1, '0.2.0'), { name: 'Open-XY' });
        expect(back).toEqual({ id, name: 'Mine', replaced: true, switched: true, mods: 'on', settingsKept: NEWER });
        finished(newer);
        expect(firmwareName((await findOpenXy(client))!)).toBe('Mine 0.2.0');
        expect(await saved()).toBe(id);
        expect(existsSync(host('/yaffs2/content/display/b2.svg'))).toBe(false);
        expect((await installedMods(client)).held).toBeNull();

        // A newer state.json stays byte for byte: the loader reads the numbers in it
        const state = JSON.stringify({ schema: 'open-xy.state', schema_version: 2, numbers, skipped: {} });
        seed(STATE, state);
        await addOpenXyFirmware(client, beta, { name: 'Open-XY' });
        expect(text(STATE)).toBe(state);

        // Another startup choice stays, though its content was in place; a mark to delete it goes
        await setStartup(client, 'opxy-121');
        await savePackChange(client, { id, source: '', where: 'retained' }, 'delete', []);
        const other = await addOpenXyFirmware(client, await build(1, '0.2.0'), { name: 'Open-XY' });
        expect(other).toMatchObject({ id, replaced: true, switched: false });
        const config = await configGet(client);
        expect(config.base).toBe('opxy-121');
        expect(packMarked({ id, source: '' }, config.packs)).toBe(false);
      } finally {
        await tidy();
      }
    });

    test('mods the owner turned off stay off, a switch that waits counted; every other one is turned on, or those asked for', async () => {
      const loader = (version: string, ids: string[]) => ({
        loader: {
          ...Object.fromEntries(ids.map((mod) => [`modules/${mod}.xymod`, xymod(mod, { version })])),
          'settings.json': modSettings(ids),
        },
      });
      const all = ['off', 'on', 'plain', 'to_off', 'to_on'];
      const entry = (enabled: boolean) => ({ enabled });
      const waiting = async () => [...(await configGet(client)).mods].sort();
      const modules = () => read(SETTINGS)['modules'];
      try {
        await addOpenXyFirmware(client, await build(1, '1', loader('1', all)), { name: 'Open-XY' });
        const kept = { off: entry(false), on: entry(true), to_off: entry(true), to_on: entry(false) };
        const mods = { ...kept, gone: entry(false) };
        seed(SETTINGS, JSON.stringify({ schema: 'open-xy.settings', schema_version: 1, modules: mods }));
        const switches: [string, boolean][] = [
          ['gone', false],
          ['to_off', false],
          ['to_on', true],
        ];
        await switchMods(client, new Map(switches));
        const next = await build(2, '2', loader('2', [...all, 'gone', 'new']));
        await addOpenXyFirmware(client, next, { name: 'Open-XY' });
        const on = { gone: entry(true), new: entry(true), plain: entry(true), to_on: entry(true) };
        expect(modules()).toEqual({ ...mods, ...on });
        // off at the next boot, as asked for
        expect((await waiting()).filter(([, enabled]) => !enabled)).toEqual([['to_off', false]]);
        for (const mod of [...all, 'gone', 'new'])
          expect(new Uint8Array(readFileSync(host(`${OPEN_XY}/modules/${mod}.xymod`))), mod).toEqual(
            xymod(mod, { version: '2' }),
          );

        // Those a page's owner chose, off or about to be; one that isn't in the build is not turned on
        await addOpenXyFirmware(client, next, { name: 'Open-XY' }, { turnOn: ['to_off', 'other'] });
        expect(modules()).toEqual({ ...mods, ...on });
        expect((await waiting()).filter(([, enabled]) => !enabled)).toEqual([]);
        await addOpenXyFirmware(client, next, { name: 'Open-XY' }, { turnOn: ['off'] });
        expect(modules()).toEqual({ ...mods, ...on, off: entry(true) });
      } finally {
        await tidy();
      }
    });

    test('which one: said by its record, else shown by a loader that ran; the startup one of several; others stay apart', async () => {
      official();
      try {
        const loader = await build(1, '0.2.0');
        const whole = await build(3, '0.0.8', { loader: {} });
        const entries = async () => (await libraryBases(client)).map((e) => e.id).filter((e) => !e.startsWith('opxy-'));
        const rewrite = (entry: string, change: (record: string) => string) => {
          const path = `/yaffs2/xy-forever/firmware/${entry}/manifest.json`;
          seed(path, change(text(path)));
        };

        // An all-in-one build is no home for it, nor is an entry that doesn't say while no loader has run
        await addOpenXyFirmware(client, whole, { name: 'Whole' });
        await addOpenXyFirmware(client, whole, { name: 'Previous' });
        rewrite('user-previous', (record) => record.replace(/,?\s*"loader":\s*"no"/, ''));
        expect(await findOpenXy(client)).toBeUndefined();
        seed(`${OPEN_XY}/logs/status-audio.json`, '{}');
        expect(await findOpenXy(client)).toMatchObject({ id: 'user-previous', name: 'Previous' });
        expect(await addOpenXyFirmware(client, loader, { name: 'New' })).toMatchObject({
          id: 'user-previous',
          name: 'Previous',
          replaced: true,
        });
        expect(await findOpenXy(client)).toMatchObject({ id: 'user-previous', loader: 'yes', version: '0.2.0' });
        expect(await entries()).toEqual(['user-previous', 'user-whole']);

        // Not made a second one by replacing another firmware with it
        await expect(addOpenXyFirmware(client, loader, { replace: 'user-whole' })).rejects.toThrow(/Previous/);

        // Several: the startup one, else the first. A slot of xyf dev is never it, and can be replaced
        rewrite('user-whole', (record) => record.replace('"no"', '"yes"'));
        expect((await findOpenXy(client))!.id).toBe('user-previous');
        await setStartup(client, 'user-whole');
        expect((await findOpenXy(client))!.id).toBe('user-whole');
        await setStartup(client, 'opxy-121');
        rewrite('user-whole', (record) => record.replace('"name"', '"source": "xyf-persist", "name"'));
        expect((await findOpenXy(client))!.id).toBe('user-previous');
        expect(await addOpenXyFirmware(client, loader, { replace: 'user-whole' })).toMatchObject({ id: 'user-whole' });
      } finally {
        await tidy();
      }
    });

    test('a name that is only Open-XY and a version is a default one again after an update', async () => {
      official();
      try {
        const whole = await build(3, '0.0.8', { loader: {} });
        await addOpenXyFirmware(client, whole, { name: 'Open-XY' });
        const old = await addOpenXyFirmware(client, whole, { name: 'Open-XY 0.0.9' });
        const next = await build(1, '0.0.10');
        const names = async () => (await libraryBases(client)).filter((e) => e.kind === 'open-xy').map(firmwareName);
        for (const target of [{ replace: old.id }, { name: 'Open-XY 3' }]) {
          expect(await addOpenXyFirmware(client, next, target)).toMatchObject({ id: old.id, name: 'Open-XY 2' });
          expect(await names()).toEqual(['Open-XY 0.0.8', 'Open-XY 2 0.0.10']);
        }
      } finally {
        await tidy();
      }
    });

    // Every change of an update is cut once, in four tests: each takes every fourth one.
    const BACK = 'the startup choice back';
    const CUT_TESTS = 4;
    const cutTest =
      (first: number) =>
      async ({ signal }: TestContext) => {
        official();
        const changes =
          /^(file\.(write_begin|write_end|delete|rmdir|mkdir|rename)|config\.set|config\.startup|content\.\w+)$/;
        const real = client.call.bind(client) as (...args: unknown[]) => Promise<unknown>;
        const builds = [await build(1, '0.2.0'), await build(2, '0.3.0')];
        const manifest = `/yaffs2/xy-forever/firmware/${id}/manifest.json`;
        try {
          await addOpenXyFirmware(client, builds[0]!, { name: 'Open-XY' });
          await makeDefault(client, id);
          const steps: string[] = [];
          // what a power cut leaves: the OP-XY takes a choice at once and writes it later, never during an upload
          const stored = () => (read('/yaffs2/xy-forever/config.json')['desired'] as { base: string }).base;
          const settled = () => until(sim!.control, 'the choice stored', () => stored() === id);
          await settled();
          for (let turn = 1, cut = first, done = false; !done; turn++, cut += CUT_TESTS) {
            signal.throwIfAborted();
            const next = builds[turn % 2]!;
            leftovers();
            const newer = text(SETTINGS);
            seed(manifest, text(manifest).replace('"Open-XY"', '"Open-XY 0.0.9"')); // as an older version named it
            expect(text(manifest)).toContain('"Open-XY 0.0.9"');
            const made: string[] = []; // the changes the OP-XY took, in order
            const call = vi.spyOn(client, 'call').mockImplementation((async (name: string, ...rest: unknown[]) => {
              // as an OP-XY does, which has stored the restored firmware as the choice by then
              const back = name === 'config.startup' && (rest[0] as { prepare: number }).prepare === 0;
              if (back) await until(sim!.control, 'the original OS stored', () => stored() === 'opxy-121');
              const change = changes.test(name);
              if (change && made.length === cut) {
                steps.push(back ? BACK : name);
                throw new XyfError('disconnected', 'cut');
              }
              if (change) made.push(back ? BACK : name);
              return real(name, ...rest).catch((error: unknown) => {
                if (change && isXyfError(error, 'busy')) made.pop(); // nothing done: it is sent again
                throw error;
              });
            }) as typeof client.call);
            const result = await addOpenXyFirmware(client, next, { name: 'Open-XY' }).catch((error: unknown) => error);
            call.mockRestore();
            done = !(result instanceof Error);
            if (!done) {
              expect(String(result), steps.at(-1)).toMatch(/cut/);
              // only the cut that keeps the startup choice from going back leaves the original OS chosen
              expect(stored(), steps.at(-1)).toBe(steps.at(-1) === BACK ? 'opxy-121' : id);
              await client.call('file.write_end', undefined).catch(() => {}); // ends a write left open
              // The old build, the new one, or (between its two renames) none: then the menu opens
              if (existsSync(folder()))
                expect([ldrImage(1), ldrImage(2)]).toContainEqual(
                  new Uint8Array(readFileSync(join(folder(), 'os.ldr'))),
                );
              expect(JSON.stringify(read(STATE)['numbers'])).toContain('"gone":');
              expect(['opxy-121', id]).toContain(await saved());
              const again = await addOpenXyFirmware(client, next, { name: 'Open-XY' });
              expect(again).toMatchObject({ id, name: 'Open-XY', mods: 'on' });
            }
            expect(new Uint8Array(readFileSync(join(folder(), 'os.ldr')))).toEqual(next.osLdr);
            expect(read(manifest)['name']).toBe('Open-XY');
            finished(newer);
            const lost = !done && steps.at(-1) === BACK;
            expect(await saved(), steps.at(-1)).toBe(lost ? 'opxy-121' : id);
            rmSync(host(NEWER));
            await makeDefault(client, id); // its content too
            await settled();
            if (!done) continue;
            // the whole update's changes: this test cut every fourth one
            expect(steps).toEqual(made.filter((_, at) => at % CUT_TESTS === first));
            expect(made.length).toBeGreaterThan(20);
            expect(made.filter((step) => step === BACK)).toHaveLength(1);
          }
        } finally {
          vi.restoreAllMocks();
          await tidy();
        }
      };
    for (let first = 0; first < CUT_TESTS; first++)
      test(
        `a cut before any change to the OP-XY leaves one that starts, and the same update finishes it (${first + 1} of ${CUT_TESTS})`,
        cutTest(first),
      );

    test('a startup choice that the OP-XY never writes ends the update before anything is replaced', async () => {
      official();
      const real = client.call.bind(client) as (...args: unknown[]) => Promise<unknown>;
      try {
        await addOpenXyFirmware(client, await build(1, '0.2.0'), { name: 'Open-XY' });
        await makeDefault(client, id);
        const next = await build(2, '0.3.0');
        for (const saving of [1, 2]) {
          let restored = false;
          vi.spyOn(client, 'call').mockImplementation((async (name: string, ...rest: unknown[]) => {
            const reply = await real(name, ...rest);
            if (name === 'config.startup' && (rest[0] as { prepare: number }).prepare === 0) restored = true;
            return restored && name === 'config.get_v2' ? { ...(reply as object), saving } : reply;
          }) as typeof client.call);
          await expect(addOpenXyFirmware(client, next, { name: 'Open-XY' })).rejects.toThrow(/nothing was replaced/);
          vi.restoreAllMocks();
          expect(new Uint8Array(readFileSync(join(folder(), 'os.ldr')))).toEqual(ldrImage(1));
          await makeDefault(client, id);
        }
      } finally {
        vi.restoreAllMocks();
        await tidy();
      }
    });

    test('a content switch that was cut is repaired by the update, not refused', async () => {
      official();
      try {
        await addOpenXyFirmware(client, await build(1, '0.2.0'), { name: 'Open-XY' });
        await makeDefault(client, id);
        const record = '/yaffs2/xy-forever/content-state.json';
        const cut = text(record)
          .replace(/"state":\s*"installed"/, '"state":"switching"')
          .replace('"entry"', '"target"');
        expect(cut).toContain('switching');
        seed(record, cut);
        const next = await addOpenXyFirmware(client, await build(2, '0.3.0'), { name: 'Open-XY' });
        expect(next).toMatchObject({ id, replaced: true, switched: true });
        expect(text('/yaffs2/content/op1_factory.json')).toBe('{"build":2}\n');
        expect(existsSync(host('/yaffs2/content/display/b1.svg'))).toBe(false);
      } finally {
        await tidy();
      }
    });
  });

  test('Mods on the OP-XY: listed from their first bytes, switched alone, a package that fails leaves the rest', async () => {
    const mods = '/yaffs2/open-xy/modules';
    const settings = '/yaffs2/open-xy/settings.json';
    const content = Array.from({ length: 60 }, (_, i) => ({ path: `presets/dust/preset-${i}.json`, bytes: i }));
    try {
      expect(await installedMods(client)).toMatchObject({ files: [], settings: { state: 'ok' }, audio: null });
      const dust = xymod('dust', { name: 'Dust', content }, 100_000); // its manifest is longer than one read
      seed(`${mods}/dust.xymod`, dust);
      seed(`${mods}/halo.xymod`, xymod('halo', { kind: 'effect' }, 100_000));
      seed(`${mods}/torn.xymod`, dust.slice(0, 5000));
      for (const other of ['._dust.xymod', 'halo.xymod.part', 'notes.txt']) seed(`${mods}/${other}`, 'x');
      const own = { note: 'keep', modules: { dust: { enabled: true, pad: 3 } }, options: { dust: { tone: 4 } } };
      seed(settings, modSettings([], own));
      seed('/yaffs2/open-xy/logs/status-audio.json', modStatusFile({ dust: [24, 'crashed'] }));
      const skipped = { dust: { crc32: xymodCrc(dust), reason: 'crashed' } };
      seed('/yaffs2/open-xy/state.json', JSON.stringify({ schema: 'open-xy.state', schema_version: 1, skipped }));

      const range = vi.spyOn(client, 'readRange');
      const listed = await installedMods(client);
      const asked = range.mock.calls.reduce((sum, [, , length]) => sum + length, 0);
      range.mockRestore();
      expect(asked).toBeLessThan(8 * 1024); // of 205,000 bytes
      expect(listed.files.map(({ id, name }) => [id, name]).sort()).toEqual([
        ['dust', 'Dust'],
        ['halo', 'halo'],
        ['torn', 'torn'],
      ]);
      expect(Object.fromEntries(modProblems(listed))).toEqual({
        dust: 'It was skipped after a crash.',
        torn: 'The file is damaged.',
      });

      expect(
        await setMods(
          client,
          new Map([
            ['dust', false],
            ['halo', true],
          ]),
        ),
      ).toBe(true);
      expect(JSON.parse(readFileSync(host(settings), 'utf8'))).toEqual({
        schema: 'open-xy.settings',
        schema_version: 1,
        ...own,
        modules: { dust: { enabled: false, pad: 3 }, halo: { enabled: true } },
      });

      const real = client.writeFile.bind(client);
      const write = vi
        .spyOn(client, 'writeFile')
        .mockImplementation((path, ...rest) =>
          path.endsWith('/rust.xymod') ? Promise.reject(new XyfError('storage', 'full')) : real(path, ...rest),
        );
      const failed: string[] = [];
      const packages = new Map([
        ['rust', xymod('rust')],
        ['silt', xymod('silt')],
      ]);
      await sendMods(client, packages, { onFailed: (id) => failed.push(id) }).finally(() => write.mockRestore());
      expect(failed).toEqual(['rust']);
      expect(existsSync(host(`${mods}/silt.xymod`))).toBe(true);
      await enableMods(client, ['silt']);
      expect([...(await installedMods(client)).settings.on]).toEqual(['halo', 'silt']);

      // Switched for the next boot: the settings stay, the list shows it; mods turned on in them after that stay on
      const before = readFileSync(host(settings), 'utf8');
      const switches = new Map([
        ['halo', false],
        ['dust', true],
      ]);
      expect(await switchMods(client, switches)).toBe(true);
      expect(readFileSync(host(settings), 'utf8')).toBe(before);
      const waits = await installedMods(client);
      expect([[...waits.settings.on].sort(), waits.waiting]).toEqual([['dust', 'silt'], switches]);
      await enableMods(client, ['halo']);
      expect((await installedMods(client)).waiting).toEqual(new Map([['dust', true]]));
      await switchMods(client, new Map([['dust', false]]));
      expect((await installedMods(client)).waiting).toEqual(new Map());

      // Marked in the menu to be deleted (config.get's `-id` and `!+id`): no switch; turning it on, or off, sends one, which keeps it
      const call = client.call.bind(client) as (...args: unknown[]) => Promise<Record<string, unknown>>;
      const sent: unknown[] = [];
      const marks = vi.spyOn(client, 'call').mockImplementation((async (name: string, ...rest: unknown[]) => {
        if (name === 'config.set_v2') sent.push((rest[0] as { mods: string }).mods);
        const reply = await call(name, ...rest);
        return name === 'config.get_v2' ? { ...reply, mods: '-dust,!-dust,-halo,!+halo' } : reply;
      }) as typeof client.call);
      try {
        const marked = await installedMods(client);
        expect([marked.waiting, marked.deleting]).toEqual([
          new Map(),
          new Map([
            ['dust', false],
            ['halo', true],
          ]),
        ]);
        expect([...marked.settings.on].sort()).toEqual(['halo', 'silt']);
        await enableMods(client, ['halo', 'silt']);
        expect(sent).toEqual(['+halo']);
        // off and marked counts as deleted: a build that brings it turns it on, its file last
        const { on, first, last } = await planMods(client, new Map([['dust', xymod('dust')]]), [], {});
        expect([[...on], first.size, last.size]).toEqual([['dust'], 0, 1]);
      } finally {
        marks.mockRestore();
      }
    } finally {
      rmSync(host('/yaffs2/open-xy'), { recursive: true, force: true });
    }
  });

  test('A mod removed: off with its entry gone, then its file; cut in between it is off; newer or damaged settings stay', async () => {
    const at = (id: string) => `/yaffs2/open-xy/modules/${id}.xymod`;
    const settings = '/yaffs2/open-xy/settings.json';
    const saved = () => JSON.parse(readFileSync(host(settings), 'utf8')) as Record<string, unknown>;
    const own = { note: 'keep', options: { dust: { tone: 4 } } };
    try {
      for (const id of ['dust', 'halo', 'silt']) seed(at(id), xymod(id));
      seed(settings, modSettings(['dust', 'gone', 'halo'], own));
      seed('/yaffs2/open-xy/state.json', 'numbers');

      const drop = vi.spyOn(client, 'deleteFile').mockRejectedValueOnce(new XyfError('disconnected', 'the cable'));
      await expect(removeMods(client, ['dust'])).rejects.toMatchObject({ code: 'disconnected' });
      drop.mockRestore();
      expect(existsSync(host(at('dust')))).toBe(true);
      const left = { gone: { enabled: true }, halo: { enabled: true } };
      expect(saved()).toEqual({ schema: 'open-xy.settings', schema_version: 1, ...own, modules: left });

      // again: nothing to write; one without a file, and one the settings don't name
      const write = vi.spyOn(client, 'writeFile');
      expect(await removeMods(client, ['dust', 'silt'])).toBe(true);
      expect(write).not.toHaveBeenCalled();
      expect(await removeMods(client, ['gone'])).toBe(true);
      expect(write).toHaveBeenCalledTimes(1);
      expect(saved()['modules']).toEqual({ halo: { enabled: true } });
      expect(readdirSync(host('/yaffs2/open-xy/modules'))).toEqual(['halo.xymod']);
      expect(readFileSync(host('/yaffs2/open-xy/state.json'), 'utf8')).toBe('numbers');

      write.mockRestore();
      // switches that wait for the next boot go too: a file that comes back before it stays off
      const waiting = async () => (await installedMods(client)).waiting;
      for (const on of [true, false]) {
        await client.writeFile(at('moth'), xymod('moth'));
        await setMods(client, new Map([['moth', !on]]));
        await switchMods(client, new Map([['moth', on]]));
        expect(await waiting()).toEqual(new Map([['moth', on]]));
        await removeMods(client, ['moth']);
        await client.writeFile(at('moth'), xymod('moth'));
        await switchMods(client, new Map([['halo', true]])); // no change: answered once the menu has read the mods again
        const now = await installedMods(client);
        expect([[...now.settings.on], now.waiting]).toEqual([['halo'], new Map()]);
        expect(saved()['modules']).toEqual({ halo: { enabled: true } });
      }
      await removeMods(client, ['moth']);

      const later = vi.spyOn(client, 'writeFile');
      seed(settings, modSettings(['halo'], { schema_version: 2 }));
      expect(await removeMods(client, ['halo'])).toBe(false);
      expect(existsSync(host(at('halo')))).toBe(true);
      seed(settings, '{"schema":');
      expect(await removeMods(client, ['halo'])).toBe(true);
      expect(existsSync(host(at('halo')))).toBe(false);
      expect(later).not.toHaveBeenCalled();
      expect(readFileSync(host(settings), 'utf8')).toBe('{"schema":');
    } finally {
      vi.restoreAllMocks();
      rmSync(host('/yaffs2/open-xy'), { recursive: true, force: true });
    }
  });

  test('library.boot: only with confirm; a missing entry boots nothing; then the link drops', async () => {
    const call = vi.spyOn(client, 'call');
    // @ts-expect-error confirm is required
    await expect(client.libraryBoot('opxy-121', {})).rejects.toThrow(TypeError);
    expect(call).not.toHaveBeenCalled();
    call.mockRestore();
    await expect(client.libraryBoot('no-such-entry', { confirm: true })).rejects.toMatchObject({
      code: 'not_found',
      command: 'library.boot',
    });
    expect(client.connected).toBe(true);
    await client.libraryBoot('opxy-121', { confirm: true });
    expect(client.connected).toBe(false);
    const after = await failure(client.listDir('/yaffs2'));
    expect(isXyfError(after, 'disconnected')).toBe(true);
  });
});
