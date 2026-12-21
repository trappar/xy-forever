import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { expect, test } from 'vitest';
import type { Client } from '../src/client.ts';
import { XyfError } from '../src/errors.ts';
import { nativePackageDocument } from '../src/native-json.ts';
import { parseManifest } from '../src/package-manifest.ts';
import { readLibraryEntry, recordName } from '../src/package-records.ts';
import { REPO } from './simulators.ts';

const encode = (text: string): Uint8Array => new TextEncoder().encode(text);

test('host metadata selection and admission share native and legacy fixtures', () => {
  const cases = JSON.parse(readFileSync(join(REPO, 'tests/package-records.json'), 'utf8')) as {
    name: string;
    files: Record<string, string>;
    record: string;
    fields: Record<string, string> | null;
  }[];
  for (const item of cases) {
    const name = recordName(Object.keys(item.files));
    expect(name, item.name).toBe(item.record);
    const data = encode(item.files[name!]!),
      before = data.slice();
    if (item.fields === null) expect(() => parseManifest(data, name), item.name).toThrow();
    else expect(parseManifest(data, name), item.name).toEqual(item.fields);
    expect(data).toEqual(before);
  }
  expect(recordName([])).toBeUndefined();
});

test('a library entry is read from its manifest.json only (an absent one is not_found)', async () => {
  const paths: string[] = [];
  let native: Uint8Array | Error = new XyfError('not_found', 'absent');
  const client = {
    readFile: async (path: string): Promise<Uint8Array> => {
      paths.push(path);
      if (path.endsWith('manifest.json')) {
        if (native instanceof Error) throw native;
        return native;
      }
      return encode(' name = Old \nkind=unverified\n');
    },
  } as Client;
  await expect(readLibraryEntry(client, 'entry', {})).rejects.toThrow('absent');
  expect(paths).toHaveLength(1);
  paths.length = 0;
  native = nativePackageDocument({ type: 'firmware', name: 'New' });
  expect((await readLibraryEntry(client, 'entry', {}))['name']).toBe('New');
  expect(paths).toHaveLength(1);
  for (const failure of [
    encode('{'),
    encode('{"schema":"xy-forever.package","schema_version":2}'),
    new XyfError('storage', 'read error'),
  ]) {
    native = failure;
    paths.length = 0;
    await expect(readLibraryEntry(client, 'entry', {})).rejects.toThrow();
    expect(paths).toHaveLength(1);
  }
});
