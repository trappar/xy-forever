// readBatteryNow (src/manage/data.ts, the sidebar's battery): nothing asked of an older XY Forever; the last reading
// stays while the OP-XY is busy.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError, protocol as v1 } from 'xy-forever';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { readBatteryNow } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';

function connect({ answers = true, busy = false } = {}) {
  const cmds = (answers ? 1n << BigInt(v1.TYPE['battery.get']) : 0n).toString(16).padStart(32, '0');
  const call = vi.fn(async () => {
    if (busy) throw new XyfError('busy', 'battery.get: the device answered busy', { status: 15 });
    return { version: 1, known: 1, percent: 82, current_ma: 640, direction: 0 };
  });
  const hello = v1.parseHello(`XYF1;proto=${v1.VERSION};cmds=${cmds}`);
  useConnection.setState({ client: { call, connected: true, info: { hello } } as unknown as Client });
  return call;
}

afterEach(() => {
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('reads it', async () => {
  connect();
  expect(await readBatteryNow()).toMatchObject({ percent: 82, currentMa: 640, powersComputer: false });
});

it('asks nothing of an XY Forever without battery.get', async () => {
  const call = connect({ answers: false });
  expect(await readBatteryNow()).toBeNull();
  expect(call).not.toHaveBeenCalled();
});

it('keeps the last reading while the OP-XY is busy', async () => {
  connect({ busy: true });
  expect(await readBatteryNow()).toBeNull();
  queryClient.setQueryData(['battery'], { percent: 40 });
  expect(await readBatteryNow()).toEqual({ percent: 40 });
});
