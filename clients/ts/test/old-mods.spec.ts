// The mod files an older Open-XY left in content/ (src/old-mods.ts), against a storage in memory: only files exactly as
// Open-XY published them that no firmware has, found again after a cut. As tests/test_old_mods.py; on the simulator:
// web/e2e/app.e2e.ts.
import { createHash } from 'node:crypto';
import { expect, test } from 'vitest';
import type { Client, DirEntry } from '../src/client.ts';
import { XyfError } from '../src/errors.ts';
import { nativePackageDocument } from '../src/native-json.ts';
import { findOldMods, removeOldMods } from '../src/old-mods.ts';

const sum = (text: string) => createHash('sha256').update(text).digest();
const LIST = {
  files: Object.fromEntries(
    ['display/acid.svg', 'presets/acid/default.json', 'presets/acid/bass.json', 'aux_presets/cv/init.json'].map(
      (path) => [
        path,
        [`${path} 1`, `${path} v2`].map((text) => [text.length, `sha256:${sum(text).toString('hex').slice(0, 32)}`]),
      ],
    ),
  ),
};
const C = '/yaffs2/content/';
const X = '/yaffs2/xy-forever/';
const manifest = (kind: string, more = {}) =>
  new TextDecoder().decode(
    nativePackageDocument({
      type: 'firmware',
      name: kind,
      version: '1',
      kind,
      bytes: 2,
      crc32: '0'.repeat(8),
      ...more,
    }),
  );
const entry = (id: string, kind: string, own: string[] = [], more = {}) => ({
  [`${X}firmware/${id}/os.ldr`]: 'os',
  [`${X}firmware/${id}/manifest.json`]: manifest(kind, more),
  [`${X}firmware/${id}/files.sha256`]: [...own.map((p) => `content/${p}`), 'os.ldr']
    .map((p) => `${sum(p).toString('hex')}  ${p}\n`)
    .join(''),
});
const LEFT = {
  [`${C}display/acid.svg`]: 'display/acid.svg 1',
  [`${C}presets/acid/default.json`]: 'presets/acid/default.json v2',
  [`${C}aux_presets/cv/init.json`]: 'aux_presets/cv/init.json 1',
};
const OTHER = {
  [`${C}display/mixer.svg`]: 'stock',
  [`${C}presets/mine/default.json`]: 'mine',
  [`${C}dlc/pack/presets/acid/default.json`]: 'presets/acid/default.json 1',
};

/** The client's file calls over files (path -> text) and folders; hashed: the paths the OP-XY hashed. */
function storage(seed: Record<string, string>, failAt = Infinity) {
  const files = new Map(Object.entries(seed));
  const folders = new Set<string>();
  const hashed: string[] = [];
  for (const path of files.keys())
    for (let at = path.indexOf('/', 1); at > 0; at = path.indexOf('/', at + 1)) folders.add(path.slice(0, at));
  const missing = () => new XyfError('not_found', 'missing');
  let changes = 0;
  const change = () => {
    changes += 1;
    if (changes > failAt) throw new XyfError('disconnected', 'cut');
  };
  const client = {
    listDir: async (folder: string) => {
      if (!folders.has(folder)) throw missing();
      const inside = (path: string) => path.slice(0, path.lastIndexOf('/')) === folder;
      const row = (path: string, kind: string, size: number) => ({ kind, size, name: path.split('/').at(-1)! });
      return [
        ...[...folders].filter(inside).map((p) => row(p, 'folder', 0)),
        ...[...files].filter(([p]) => inside(p)).map(([p, text]) => row(p, 'file', text.length)),
      ] as DirEntry[];
    },
    readFile: async (path: string) => {
      if (!files.has(path)) throw missing();
      return new TextEncoder().encode(files.get(path));
    },
    fileSha256: async (path: string) => {
      hashed.push(path.slice(C.length));
      return new Uint8Array(sum(files.get(path)!));
    },
    deleteFile: async (path: string) => {
      change();
      files.delete(path);
    },
    removeDir: async (path: string) => {
      change();
      folders.delete(path);
    },
  };
  return { client: client as unknown as Client, files, folders, hashed };
}

test('only files exactly as published go, with the folders they leave empty', async () => {
  const changed = { [`${C}presets/acid/bass.json`]: 'my own bass' };
  const s = storage({ ...LEFT, ...OTHER, ...changed, ...entry('opxy-121', 'official') });
  const found = await findOldMods(s.client, LIST);
  expect([...found.files].sort()).toEqual(Object.keys(LEFT).map((p) => p.slice(C.length)).sort()); // prettier-ignore
  expect(found).toMatchObject({ folders: [], changed: 1 });
  expect(s.hashed).not.toContain('presets/acid/bass.json'); // another size: not read
  const progress: number[] = [];
  await removeOldMods(s.client, LIST, { onProgress: (done) => progress.push(done) });
  expect(progress).toEqual([1, 2, 3]);
  const content = [...s.files.keys()].filter((p) => p.startsWith(C));
  expect(content.sort()).toEqual([...Object.keys(OTHER), ...Object.keys(changed)].sort());
  expect(s.folders.has(`${C}aux_presets`)).toBe(false);
  expect(s.folders.has(`${C}presets/acid`)).toBe(true);
  expect(await findOldMods(s.client, LIST)).toEqual({ files: [], folders: [], changed: 1 });
});

test('a cut after any change: running it again finishes', async () => {
  for (let cut = 0; cut < 6; cut += 1) {
    const s = storage({ ...LEFT, ...OTHER, ...entry('opxy-121', 'official') }, cut);
    await expect(removeOldMods(s.client, LIST)).rejects.toThrow('cut');
    const again = storage(Object.fromEntries(s.files));
    for (const folder of s.folders) again.folders.add(folder);
    await removeOldMods(again.client, LIST);
    expect([...again.files.keys()].filter((p) => p.startsWith(C)).sort()).toEqual(Object.keys(OTHER).sort());
    expect(again.folders.has(`${C}presets/acid`)).toBe(false);
  }
});

test('what a firmware has, or may use, stays', async () => {
  const state = (head: object, files: string[] = []) => ({
    [`${X}content-state.json`]: `${JSON.stringify({ schema: 'xy-forever.content-state', schema_version: 1, ...head }).slice(0, -1)},"files":[\n${files.map((p) => JSON.stringify([p])).join(',\n')}\n]}\n`,
  });
  const find = async (more: Record<string, string>) =>
    (await findOldMods(storage({ ...LEFT, ...entry('opxy-121', 'official'), ...more }).client, LIST)).files;
  expect(await find({})).toHaveLength(3);
  // a build in the library, the previous OS kept by the first start, the installed content
  expect(await find(entry('old', 'open-xy', ['display/acid.svg']))).toHaveLength(2);
  expect(await find(entry('previous', 'unverified', ['display/acid.svg'], { content: 'found' }))).toHaveLength(2);
  const installed = state({ state: 'installed', entry: 'opxy-121' }, ['display/acid.svg']);
  expect(await find(installed)).toHaveLength(2);
  // not known: a firmware that starts with the files as they are, a damaged list, an unfinished switch
  expect(await find(entry('mine', 'custom'))).toEqual([]);
  expect(await find(entry('upgrade', 'unverified'))).toEqual([]);
  expect(await find({ ...entry('old', 'open-xy'), [`${X}firmware/old/files.sha256`]: 'torn' })).toEqual([]);
  expect(await find(state({ state: 'switching', target: 'old' }))).toEqual([]);
  expect(await find({ [`${X}job.json`]: '{}' })).toEqual([]);
});

test('nothing left behind: only folder listings, no library read', async () => {
  const s = storage(OTHER); // (no xy-forever/ folder: reading it would throw)
  expect(await findOldMods(s.client, LIST)).toEqual({ files: [], folders: [], changed: 0 });
});
