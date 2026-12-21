// readSpace (src/manage/data.ts, the sidebar's free space, #524): both storages. While a job holds the storage (busy), the last
// figures read stay.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError, protocol as v1 } from 'xy-forever';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { readSpace } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';

function connect(busy = false) {
  const cmds = (1n << BigInt(v1.TYPE['storage.space'])).toString(16).padStart(32, '0');
  const call = vi.fn(async (_name: string, request: { storage?: number }) => {
    if (busy) throw new XyfError('busy', 'storage.space: the device answered busy', { status: 15 });
    return { version: 1, free_low: request.storage === 1 ? 2000 : 1000, free_high: 0 };
  });
  const hello = v1.parseHello(`XYF1;proto=${v1.VERSION};cmds=${cmds}`);
  useConnection.setState({ client: { call, connected: true, info: { hello } } as unknown as Client });
  return call;
}

afterEach(() => {
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('reads both storages', async () => {
  const call = connect();
  expect(await readSpace()).toEqual({ system: 1000, user: 2000 });
  expect(call.mock.calls.map(([, request]) => request)).toEqual([{ version: 1 }, { version: 1, storage: 1 }]);
});

it('keeps the last figures while the storage is busy', async () => {
  connect(true);
  expect(await readSpace()).toBeNull();
  queryClient.setQueryData(['space'], { system: 1, user: 2 });
  expect(await readSpace()).toEqual({ system: 1, user: 2 });
});
