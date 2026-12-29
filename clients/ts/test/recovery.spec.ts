import { expect, test, vi } from 'vitest';
import type { Client } from '../src/client.ts';
import {
  backupStockOs,
  checkRecovery,
  previewRestore,
  readStockOs,
  recoverySupported,
  supplyRecovery,
} from '../src/recovery.ts';
import { STOCK_ARCHIVE_SHA256, STOCK_LIST_SHA256, addFirmwareTfw } from '../src/firmware.ts';
import * as library from '../src/library.ts';
import { STOCK_SHA256 } from '../src/open-xy-zip.ts';
import { TYPE } from '../src/v1.ts';
import { XyfError } from '../src/errors.ts';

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
  await expect(checkRecovery(client, { refresh: true })).rejects.toThrow(/can’t check/);
  c.call.mockReturnValueOnce({ job: 0, checked: 0, os: 1, content: 1 });
  await expect(checkRecovery(client, { refresh: true })).rejects.toThrow(/unfinished/);
  c.readFile.mockReturnValueOnce(new Uint8Array(1024));
  await expect(backupStockOs(client)).rejects.toThrow(/failed its check/);
});

test('OS 1.2.1 is never a file that is another one: both places are tried, then null', async () => {
  const c = peer();
  c.readFile.mockRejectedValueOnce(new XyfError('not_found', 'none')).mockResolvedValueOnce(new Uint8Array(1024));
  expect(await readStockOs(c as unknown as Client)).toBeNull();
  expect(c.readFile.mock.calls.map(([path]) => path)).toEqual([
    '/yaffs2/xy-forever/recovery/os.ldr',
    '/yaffs2/xy-forever/firmware/opxy-121/os.ldr',
  ]);
  c.readFile.mockRejectedValueOnce(new XyfError('disconnected', 'cut'));
  await expect(readStockOs(c as unknown as Client)).rejects.toMatchObject({ code: 'disconnected' });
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
    if (enabled) {
      await expect(supplyRecovery(client, pack, { archiveOnly: true })).rejects.toThrow(
        'Select the original OP-XY 1.2.1 .tfw file. Nothing was sent.',
      );
      expect(c.writeFile).not.toHaveBeenCalled();
    }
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

test('verifies the restore target from the device before confirmation and never treats a failed check as legacy', async () => {
  const c = {
    ...peer(),
    pause: vi.fn(),
    info: { hello: { answers: (id: number) => id === TYPE['boot.restore_status'] } },
  };
  const client = c as unknown as Client;
  const label = 'My long custom firmware build for the XY 0.0.8';
  const result = {
    checked: 1,
    job: 0,
    target: 2,
    os: 0,
    content: 1,
    token: 22,
    label: new TextEncoder().encode(label + '\0\0'),
  };
  c.call
    .mockResolvedValueOnce({ job: 22 })
    .mockRejectedValueOnce(new XyfError('busy', 'checking'))
    .mockResolvedValueOnce(result);
  expect(await previewRestore(client)).toEqual({ target: 'previous', label, os: false, content: true, token: 22 });
  expect(c.call.mock.calls).toEqual([
    ['boot.restore_status', { mode: 2 }],
    ['boot.restore_status', { mode: 0 }],
    ['boot.restore_status', { mode: 0 }],
  ]);
  c.call.mockResolvedValueOnce({ ...result, target: 0, token: 0 });
  await expect(previewRestore(client)).rejects.toMatchObject({
    os: false,
    content: true,
    message: expect.stringContaining('no checked OS'),
  });
  c.call.mockResolvedValueOnce({ ...result, target: 0, os: 1, content: 0, token: 0 });
  await expect(previewRestore(client)).rejects.toMatchObject({
    os: true,
    content: false,
    message: expect.stringContaining('needs its factory files'),
  });
  c.call.mockResolvedValueOnce({ ...result, os: 1, content: 0 });
  await expect(previewRestore(client)).resolves.toMatchObject({ target: 'previous', os: true, content: false });
  for (const bad of [{ token: 0 }, { checked: 0 }, { target: 4 }, { target: 1 }, { label: new Uint8Array(96) }]) {
    c.call.mockResolvedValueOnce({ ...result, ...bad });
    await expect(previewRestore(client)).rejects.toThrow('Can’t check what the uninstall would restore');
  }
  // A version without the look: its whole check.
  c.call.mockClear();
  c.call.mockRejectedValueOnce(new XyfError('bad_request', 'mode')).mockResolvedValueOnce(result);
  await expect(previewRestore(client)).resolves.toMatchObject({ target: 'previous' });
  expect(c.call.mock.calls).toEqual([
    ['boot.restore_status', { mode: 2 }],
    ['boot.restore_status', { mode: 1 }],
  ]);
  // A check that could not finish: the job's own reason, not a generic failure.
  const failed = { job: 23, phase: 9, code: 9, detail: new TextEncoder().encode('Free 62.4 MiB for stock files\0') };
  c.call.mockClear();
  c.call
    .mockResolvedValueOnce({ job: 23 })
    .mockResolvedValueOnce({ ...result, checked: 0, target: 0, token: 0 })
    .mockResolvedValueOnce(failed);
  await expect(previewRestore(client)).rejects.toThrow(
    'Uninstall can’t start: Free 62.4 MiB for stock files. Then select Uninstall again.',
  );
  expect(c.call).toHaveBeenLastCalledWith('job.status', { job: 23 }, {});
  const old = peer();
  expect(await previewRestore(old as unknown as Client)).toBeNull();
  expect(old.call).not.toHaveBeenCalled();
});
