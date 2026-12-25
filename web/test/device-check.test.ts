// checkDevice (src/manage/data.ts): a change made on the OP-XY itself (its Content or Firmware page, an undo in its changes
// list) shows on the site; a fake connection whose config.get answers the OP-XY's saved inputs.
import { expect, it, vi } from 'vitest';
import type { Client, ContentPack, SavedInputs } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { checkDevice } from '@/manage/data.ts';
import type { Library, Packs } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)

const saved = (on: string[], base = 'opxy-121') => ({ base, packs: { on, deleted: [] } }) as unknown as SavedInputs;
const snaps: ContentPack = { id: 'snaps', name: 'Snaps', where: 'enabled', source: 'snaps.tfw', bytes: 1 };
const tes: ContentPack = { id: 'tes', name: 'tes', where: 'retained', source: 'tes.tfw', bytes: 1 };

/** A connected OP-XY whose config.get answers packs (on), base and saving; the pages show snaps and tes on. */
function device(packs: string, base = 'opxy-121', saving = 0) {
  const call = vi.fn(async (name: string) => {
    if (name !== 'config.get_v2') throw new Error(name);
    return { record: 1, count: 0, flags: 0, saving, base, generation: '', mods: '', packs: `packs=${packs}\n` };
  });
  const client = { call, connected: true };
  useConnection.setState({ client: client as unknown as Client });
  queryClient.setQueryData<Packs>(['packs'], { packs: [snaps, tes], held: 2, saved: saved(['snaps', 'tes']) });
  queryClient.setQueryData<Library>(['firmware'], { entries: [], core: null, saved: saved(['snaps', 'tes']) });
  return client;
}
const stale = (key: string) => queryClient.getQueryState([key])?.isInvalidated ?? false;

it('shows a switch from the device without rescanning either list', async () => {
  const { call } = device('snaps');
  await checkDevice();
  expect(call).toHaveBeenCalledTimes(1);
  expect([stale('packs'), stale('firmware')]).toEqual([false, false]);
  for (const key of ['packs', 'firmware'])
    expect(queryClient.getQueryData<Packs | Library>([key])?.saved.packs?.on).toEqual(['snaps']);
});

it('shows a known firmware delete mark and its undo', async () => {
  const { call } = device('snaps.tfw,tes\ndeleted=user-mine');
  queryClient.setQueryData<Library>(
    ['firmware'],
    (lib) =>
      lib && {
        ...lib,
        entries: [{ id: 'user-mine', name: 'Mine', kind: 'custom', own: true, source: '', contentList: false }],
      },
  );
  const library = () => queryClient.getQueryData<Library>(['firmware']);
  await checkDevice();
  expect(library()?.saved.packs?.deleted).toEqual(['user-mine']);
  call.mockResolvedValueOnce({
    record: 1,
    count: 0,
    flags: 0,
    saving: 0,
    base: 'opxy-121',
    generation: '',
    mods: '',
    packs: 'packs=snaps,tes\n',
  });
  await checkDevice();
  expect(library()?.saved.packs?.deleted).toEqual([]);
  expect([stale('packs'), stale('firmware')]).toEqual([false, false]);
});

it('does not clear a pending refresh when the device reports a switch', async () => {
  device('snaps');
  await queryClient.invalidateQueries({ queryKey: ['packs'] });
  await checkDevice();
  expect(stale('packs')).toBe(true);
});

it('keeps both refreshes when a switch and a base change arrive together', async () => {
  device('snaps', 'user-mine');
  await checkDevice();
  expect([stale('packs'), stale('firmware')]).toEqual([true, true]);
});

it('keeps the full refresh for an unknown pack', async () => {
  device('snaps,new');
  await checkDevice();
  expect([stale('packs'), stale('firmware')]).toEqual([true, true]);
});

it('reads nothing again while the OP-XY has what the pages show, in any order', async () => {
  device('tes,snaps');
  await checkDevice();
  expect([stale('packs'), stale('firmware')]).toEqual([false, false]);
});

it('reads the firmware again when the startup firmware changed on the OP-XY', async () => {
  device('snaps,tes', 'user-mine');
  await checkDevice();
  expect([stale('packs'), stale('firmware')]).toEqual([false, true]);
});

it('combines checks for the same connection while a reply is pending', async () => {
  const { call } = device('snaps,tes');
  await Promise.all([checkDevice(), checkDevice()]);
  expect(call).toHaveBeenCalledTimes(1);
  await checkDevice();
  expect(call).toHaveBeenCalledTimes(2);
});

it('a late failure from an old connection cannot disconnect its replacement', async () => {
  const old = device('snaps');
  old.call.mockRejectedValueOnce(new Error('disconnected'));
  const pending = checkDevice();
  old.connected = false;
  const current = device('snaps,tes');
  await Promise.all([pending, checkDevice()]);
  expect(current.call).toHaveBeenCalledTimes(1);
  expect(useConnection.getState().client).toBe(current);
  expect([stale('packs'), stale('firmware')]).toEqual([false, false]);
});

it('still clears the current connection when its link is lost', async () => {
  const current = device('snaps');
  current.call.mockRejectedValueOnce(new Error('disconnected'));
  current.connected = false;
  await checkDevice();
  expect(useConnection.getState().client).toBeNull();
});

it('allows the next check after a transient failure', async () => {
  const current = device('snaps');
  current.call.mockRejectedValueOnce(new Error('busy'));
  await checkDevice();
  expect(useConnection.getState().client).toBe(current);
  expect(stale('packs')).toBe(false);
  await checkDevice();
  expect(queryClient.getQueryData<Packs>(['packs'])?.saved.packs?.on).toEqual(['snaps']);
});

it('says once that the OP-XY could not write a change, until a write of it works', async () => {
  vi.mocked(notice).mockClear();
  const failures = () =>
    vi
      .mocked(notice)
      .mock.calls.filter(([, kind]) => kind === 'error')
      .map(([text]) => text);
  device('snaps,tes', 'opxy-121', 2);
  await checkDevice();
  await checkDevice();
  expect(failures()).toEqual(['Not saved: your OP-XY could not write the change. Change it again to try again.']);
  device('snaps,tes');
  await checkDevice();
  device('snaps,tes', 'opxy-121', 2);
  await checkDevice();
  expect(failures()).toHaveLength(2);
});
