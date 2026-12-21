// freeSpace and userSpaceAnswered (src/space.ts) against a fake client: the request each storage sends, and an
// OP-XY before protocol 1.44 (storage.space for system only), which never gets the storage field.
import { expect, test, vi } from 'vitest';
import { freeSpace, userSpaceAnswered } from '../src/space.ts';
import type { Client } from '../src/client.ts';
import * as v1 from '../src/v1.ts';

function fake(proto: string, space = true) {
  const cmds = (space ? 1n << BigInt(v1.TYPE['storage.space']) : 2n).toString(16).padStart(32, '0');
  const call = vi.fn(async () => ({ version: 1, free_low: 5, free_high: 1 }));
  const client = { info: { hello: v1.parseHello(`XYF1;proto=${proto};cmds=${cmds}`) }, call } as unknown as Client;
  return { client, call };
}

test('system sends version 1 alone, user adds storage 1; the 64-bit count is put together', async () => {
  const { client, call } = fake('1.44');
  expect(userSpaceAnswered(client)).toBe(true);
  expect(await freeSpace(client)).toBe(2 ** 32 + 5);
  expect(await freeSpace(client, 'user')).toBe(2 ** 32 + 5);
  expect(call.mock.calls.map((c: unknown[]) => c.slice(0, 2))).toEqual([
    ['storage.space', { version: 1 }],
    ['storage.space', { version: 1, storage: 1 }],
  ]);
});

test('an OP-XY before 1.44, or without storage.space, has no user figure', () => {
  for (const proto of ['1.43', '1.9', '1']) expect(userSpaceAnswered(fake(proto).client)).toBe(false);
  expect(userSpaceAnswered(fake('1.44', false).client)).toBe(false);
  expect(userSpaceAnswered(fake('2.0').client)).toBe(true);
});
