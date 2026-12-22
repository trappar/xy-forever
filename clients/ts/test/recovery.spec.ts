import { expect, test, vi } from 'vitest';
import type { Client } from '../src/client.ts';
import { backupStockOs, checkRecovery, recoverySupported, supplyRecovery } from '../src/recovery.ts';
import { STOCK_ARCHIVE_SHA256, STOCK_LIST_SHA256, addFirmwareTfw } from '../src/firmware.ts';
import * as library from '../src/library.ts';
import { STOCK_SHA256 } from '../src/open-xy-zip.ts';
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

test('the original 1.2.1 .tfw is sent again only for a damaged or changed 1.2.1', async () => {
  const data = new Uint8Array(500);
  data.set([0xba, 0xbe, 0xca, 0xfe, 0, 0, 0, 0, 1, 0, 2, 0, 1]);
  data.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
  const bytes = (text: string) => Uint8Array.from(text.match(/../g)!, (b) => parseInt(b, 16));
  const root = '/yaffs2/xy-forever';
  const digest = vi.spyOn(crypto.subtle, 'digest').mockResolvedValue(bytes(STOCK_ARCHIVE_SHA256).buffer);
  const bases = vi.spyOn(library, 'libraryBases');
  const add = async (files: Record<string, string>, kind = 'official') => {
    bases.mockResolvedValue([{ id: 'opxy-121', name: '', contentList: true, kind, source: '' }]);
    const writeFile = vi.fn();
    const client = {
      info: { proto: '1.50', hello: { answers: () => true } },
      call: vi.fn(async () => ({})),
      listDir: vi.fn(async () => (files['inbox'] ? [{ name: 'opxy-121.tfw', kind: 'file', size: data.length }] : [])),
      fileSha256: async (path: string) =>
        bytes(path.startsWith(`${root}/inbox/`) ? files['inbox']! : files[path.split('/').pop()!]!),
      writeFile,
    } as unknown as Client;
    const { outcome } = await addFirmwareTfw(client, data);
    expect(writeFile.mock.calls.map((c) => c[0] as string)).toEqual(
      outcome === 'queued' ? [`${root}/inbox/opxy-121.tfw`] : [],
    );
    return outcome;
  };
  const good = { 'os.ldr': STOCK_SHA256, 'content.sha256': STOCK_LIST_SHA256 };
  const bad = '00'.repeat(32);
  expect(await add(good)).toBe('installed');
  expect(await add({ ...good, 'os.ldr': bad })).toBe('queued');
  expect(await add({ ...good, 'content.sha256': bad })).toBe('queued');
  expect(await add(good, '')).toBe('queued'); // an unreadable record
  expect(await add({ ...good, 'os.ldr': bad, inbox: STOCK_ARCHIVE_SHA256 })).toBe('pending');
  digest.mockResolvedValue(bytes(bad).buffer);
  expect(await add({ ...good, 'os.ldr': bad })).toBe('installed'); // not the original: never sent over it
  vi.restoreAllMocks();
});
