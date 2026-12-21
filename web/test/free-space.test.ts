// readSpace (src/manage/data.ts, the sidebar's free space): both storages (system alone before protocol 1.44: 0.4.0).
// While a job holds the storage (busy), the last figures read stay.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError, protocol as v1 } from 'xy-forever';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { readSpace } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';

function connect(busy = false, proto: string = v1.VERSION) {
  const cmds = (1n << BigInt(v1.TYPE['storage.space'])).toString(16).padStart(32, '0');
  const call = vi.fn(async (_name: string, request: { storage?: number }) => {
    if (busy) throw new XyfError('busy', 'storage.space: the device answered busy', { status: 15 });
    return { version: 1, free_low: request.storage === 1 ? 2000 : 1000, free_high: 0 };
  });
  const hello = v1.parseHello(`XYF1;proto=${proto};cmds=${cmds}`);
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

it('reads the system storage alone from 0.4.0 (protocol 1.42), which refuses the user storage', async () => {
  const call = connect(false, '1.42');
  expect(await readSpace()).toEqual({ system: 1000, user: null });
  expect(call.mock.calls.map(([, request]) => request)).toEqual([{ version: 1 }]);
});

it('keeps the last figures while the storage is busy', async () => {
  connect(true);
  expect(await readSpace()).toBeNull();
  queryClient.setQueryData(['space'], { system: 1, user: 2 });
  expect(await readSpace()).toEqual({ system: 1, user: 2 });
});
