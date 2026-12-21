import { expect, test, vi } from 'vitest';
import type { Client } from '../src/client.ts';
import { backupStockOs, checkRecovery, recoverySupported, supplyRecovery } from '../src/recovery.ts';
import { TYPE } from '../src/v1.ts';

const peer = (enabled = true) => ({
  info: { hello: { answers: (id: number) => enabled && id === TYPE['boot.recovery'] } },
  call: vi.fn(),
  readFile: vi.fn(),
  writeFile: vi.fn(),
});

test('checks unknown recovery once, then reads the result for each independent source', async () => {
  const c = peer();
  const client = c as unknown as Client;
  for (const os of [0, 1])
    for (const content of [0, 1]) {
      const result = { job: 0, checked: 1, os, content, total: 839 };
      c.call
        .mockReturnValueOnce({ checked: 0, job: 0 })
        .mockReturnValueOnce({ job: 8 })
        .mockReturnValueOnce({ job: 8, phase: 8, detail: new Uint8Array(32) })
        .mockReturnValueOnce(result)
        .mockReturnValueOnce(result);
      expect(await checkRecovery(client)).toEqual({ os: !!os, content: !!content, total: 839 });
      expect((await checkRecovery(client)).os).toBe(!!os);
      expect(c.call.mock.calls).toEqual([
        ['boot.recovery', { mode: 0 }],
        ['boot.recovery', { mode: 1 }],
        ['job.status', { job: 8 }, {}],
        ['boot.recovery', { mode: 0 }],
        ['boot.recovery', { mode: 0 }],
      ]);
      c.call.mockClear();
    }
});

test('a failed check, unknown result or corrupt backup never implies readiness', async () => {
  const c = peer();
  const client = c as unknown as Client;
  c.call.mockReturnValueOnce({ job: 8 }).mockReturnValueOnce({ job: 8, phase: 9, detail: new Uint8Array(32) });
  await expect(checkRecovery(client, { refresh: true })).rejects.toThrow(/could not check/);
  c.call.mockReturnValueOnce({ job: 0, checked: 0, os: 1, content: 1 });
  await expect(checkRecovery(client, { refresh: true })).rejects.toThrow(/unfinished/);
  c.readFile.mockReturnValueOnce(new Uint8Array(1024));
  await expect(backupStockOs(client)).rejects.toThrow(/did not verify/);
});

test('rejects a wrong file before any transfer, even with a plausible firmware header', async () => {
  const pack = new Uint8Array(500);
  pack.set([0xba, 0xbe, 0xca, 0xfe, 0, 0, 0, 0, 1, 0, 2, 0, 1]);
  pack.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
  for (const enabled of [true, false]) {
    const c = peer(enabled);
    const client = c as unknown as Client;
    expect(recoverySupported(client)).toBe(enabled);
    await expect(supplyRecovery(client, pack)).rejects.toThrow(enabled ? /Nothing was sent/ : /Update XY Forever/);
    expect(c.call).not.toHaveBeenCalled();
    expect(c.writeFile).not.toHaveBeenCalled();
  }
});
