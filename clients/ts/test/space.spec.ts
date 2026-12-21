// freeSpace (src/space.ts) against a fake client: the request each storage sends.
import { expect, test, vi } from 'vitest';
import { freeSpace } from '../src/space.ts';
import type { Client } from '../src/client.ts';
import * as v1 from '../src/v1.ts';

function fake() {
  const cmds = (1n << BigInt(v1.TYPE['storage.space'])).toString(16).padStart(32, '0');
  const call = vi.fn(async () => ({ version: 1, free_low: 5, free_high: 1 }));
  const client = { info: { hello: v1.parseHello(`XYF1;proto=${v1.VERSION};cmds=${cmds}`) }, call } as unknown as Client;
  return { client, call };
}

test('system sends version 1 alone, user adds storage 1; the 64-bit count is put together', async () => {
  const { client, call } = fake();
  expect(await freeSpace(client)).toBe(2 ** 32 + 5);
  expect(await freeSpace(client, 'user')).toBe(2 ** 32 + 5);
  expect(call.mock.calls.map((c: unknown[]) => c.slice(0, 2))).toEqual([
    ['storage.space', { version: 1 }],
    ['storage.space', { version: 1, storage: 1 }],
  ]);
});
