// folderSource (./node): a package set's paths relative to the folder however the folder is named (`./gen` lost
// its first characters before, as the readdir entries name it without the `./`). No simulator.
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, relative } from 'node:path';
import { afterAll, expect, test } from 'vitest';
import { folderSource } from '../src/folder.ts';

const root = mkdtempSync(join(tmpdir(), 'xyf-folder-'));
mkdirSync(join(root, 'base', 'lib'), { recursive: true });
writeFileSync(join(root, 'base', 'files.sha256'), 'x');
writeFileSync(join(root, 'base', 'lib', 'a.bin'), 'y');
afterAll(() => rmSync(root, { recursive: true, force: true }));

test.each([root, `${root}/`, `./${relative(process.cwd(), root)}`])('paths under %s', async (dir) => {
  const source = folderSource(dir);
  const paths = [...(await source.paths())].sort();
  expect(paths).toEqual(['base/files.sha256', 'base/lib/a.bin']);
  expect(new TextDecoder().decode(await source.read('base/lib/a.bin'))).toBe('y');
});
