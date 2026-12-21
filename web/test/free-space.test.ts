// readSpace (src/data.ts, the sidebar's free space, #524): both storages from an OP-XY at protocol 1.44 or later; an
// older one gets storage.space for system alone (no storage field: it would refuse one) and shows that figure only.
// While a job holds the storage (busy), the last figures read stay.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError, protocol as v1 } from 'xy-forever';
import type { Client } from 'xy-forever';
import { useConnection } from '../src/connection.ts';
import { readSpace } from '../src/data.ts';
import { queryClient } from '../src/device.ts';

function connect(proto: string, busy = false) {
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

it('reads both storages from protocol 1.44', async () => {
  const call = connect('1.44');
  expect(await readSpace()).toEqual({ system: 1000, user: 2000 });
  expect(call.mock.calls.map(([, request]) => request)).toEqual([{ version: 1 }, { version: 1, storage: 1 }]);
});

it('reads system alone from an older OP-XY', async () => {
  const call = connect('1.43');
  expect(await readSpace()).toEqual({ system: 1000, user: null });
  expect(call.mock.calls.map(([, request]) => request)).toEqual([{ version: 1 }]);
});

it('keeps the last figures while the storage is busy', async () => {
  connect('1.44', true);
  expect(await readSpace()).toBeNull();
  queryClient.setQueryData(['space'], { system: 1, user: 2 });
  expect(await readSpace()).toEqual({ system: 1, user: 2 });
});
