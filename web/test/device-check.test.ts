// checkDevice (src/manage/data.ts): a change made on the OP-XY itself (its Sound packs or Firmware page, an undo in its changes
// list) shows on the site; a fake connection whose config.get answers the OP-XY's saved inputs.
import { afterAll, beforeEach, expect, it, vi } from 'vitest';
import { XyfError } from 'xy-forever';
import type { Client, ContentPack, SavedInputs } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { checkDevice, pageAway } from '@/manage/data.ts';
import type { Library, Packs } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)

const saved = (on: string[], base = 'opxy-121') => ({ base, packs: { on, deleted: [] } }) as unknown as SavedInputs;
const snaps: ContentPack = { id: 'snaps', name: 'Snaps', where: 'enabled', source: 'snaps.tfw', bytes: 1 };
const tes: ContentPack = { id: 'tes', name: 'tes', where: 'enabled', source: 'tes.tfw', bytes: 1 };

const DLC = '/yaffs2/content/dlc',
  KEPT = '/yaffs2/xy-forever/packs',
  INBOX = '/yaffs2/xy-forever/inbox',
  FIRMWARE = '/yaffs2/xy-forever/firmware';
/** What the OP-XY's folders hold. */
let folders: Record<string, string[]>;
let clock = 1_800_000_000_000;
beforeEach(() => {
  vi.useFakeTimers({ toFake: ['Date'], now: (clock += 60_000) }); // the repeated reads are due
  folders = { [DLC]: ['snaps', 'tes'], [FIRMWARE]: ['user-mine'] };
});
afterAll(() => void vi.useRealTimers());

/** A connected OP-XY whose config.get answers packs (on), base and saving; the pages show snaps and tes on. */
function device(packs: string, base = 'opxy-121', saving = 0) {
  const call = vi.fn(async (name: string) => {
    if (name !== 'config.get_v2') throw new Error(name);
    return { record: 1, count: 0, flags: 0, saving, base, generation: '', mods: '', packs: `packs=${packs}\n` };
  });
  const listDir = vi.fn(async (path: string) => (folders[path] ?? []).map((name) => ({ name })));
  const client = { call, listDir, connected: true, info: { hello: { proto: '1.60' } } };
  useConnection.setState({ client: client as unknown as Client });
  queryClient.setQueryData<Packs>(['packs'], { packs: [snaps, tes], held: 2, saved: saved(['snaps', 'tes']) });
  queryClient.setQueryData<Library>(['firmware'], { entries: [], saved: saved(['snaps', 'tes']) });
  return client;
}
const mine = { id: 'user-mine', name: 'Mine', kind: 'custom', own: true, source: '', contentList: false };
const stale = (key: string) => queryClient.getQueryState([key])?.isInvalidated ?? false;

it('shows a switch from the device without rescanning either list', async () => {
  const { call, listDir } = device('snaps');
  await checkDevice();
  expect(call).toHaveBeenCalledTimes(1);
  expect(listDir).not.toHaveBeenCalled();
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
        entries: [mine],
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

/** What the pages show: packs and firmware with these saved inputs, the free space and the folders. */
function shown(packs: ContentPack[], inputs: SavedInputs['packs'], entries: Library['entries'] = []) {
  const was = { ...saved([]), packs: inputs };
  queryClient.setQueryData<Packs>(['packs'], { packs, held: packs.length, saved: was });
  queryClient.setQueryData<Library>(['firmware'], { entries, saved: was });
  for (const key of ['space', 'files']) queryClient.setQueryData([key], {});
}
const everything = () => ['packs', 'firmware', 'space', 'files'].map(stale);
const ALL = [true, true, true, true],
  NOTHING = [false, false, false, false];

// SHIFT + m4 in the OP-XY's menu: the changes carried out, no restart, the connection kept
it.each<[string, string, Record<string, string[]>, () => void]>([
  [
    'a pack deleted',
    'tes',
    { [DLC]: ['tes'] },
    () => shown([snaps, tes], { on: ['snaps', 'tes'], deleted: ['snaps'] }),
  ],
  [
    'a firmware deleted',
    'snaps,tes',
    { [FIRMWARE]: [] },
    () => shown([snaps, tes], { on: ['snaps', 'tes'], deleted: ['user-mine'] }, [mine]),
  ],
  [
    'a pack turned off',
    'tes',
    { [DLC]: ['tes'], [KEPT]: ['snaps'] },
    () => shown([snaps, tes], { on: ['tes'], deleted: [] }),
  ],
  [
    'a pack turned on',
    'snaps,tes',
    {},
    () => shown([{ ...snaps, where: 'retained' }, tes], { on: ['snaps', 'tes'], deleted: [] }),
  ],
  [
    'a queued firmware imported',
    'snaps,tes',
    { [INBOX]: [] },
    () =>
      shown([snaps, tes], { on: ['snaps', 'tes'], deleted: [] }, [
        { ...mine, id: 'opxy-126', source: 'opxy-126.tfw', pending: true },
      ]),
  ],
])('reads everything again once the OP-XY applied a change by itself: %s', async (_what, on, now, show) => {
  device(on);
  show();
  Object.assign(folders, now);
  await checkDevice();
  expect(everything()).toEqual(ALL);
});

it('reads nothing again while changes wait, or when a pack mark is undone', async () => {
  device('tes');
  folders[INBOX] = ['opxy-126.tfw'];
  shown([snaps, tes], { on: ['tes'], deleted: ['tes'] }, [
    { ...mine, id: 'opxy-126', source: 'opxy-126.tfw', pending: true },
  ]);
  await checkDevice();
  expect(everything()).toEqual(NOTHING);
  expect(queryClient.getQueryData<Packs>(['packs'])?.saved.packs.deleted).toEqual([]);
});

it('keeps the mark while the OP-XY is too busy to say whether the pack is gone, then reads again', async () => {
  const { listDir } = device('tes');
  shown([snaps, tes], { on: ['snaps', 'tes'], deleted: ['snaps'] });
  folders[DLC] = ['tes'];
  listDir.mockRejectedValueOnce(new XyfError('busy', 'busy'));
  await checkDevice();
  expect(everything()).toEqual(NOTHING);
  expect(queryClient.getQueryData<Packs>(['packs'])?.saved.packs.deleted).toEqual(['snaps']);
  await checkDevice();
  expect(everything()).toEqual(ALL);
});

it('finds what was marked and deleted while the page was hidden, looking once', async () => {
  const { listDir } = device('tes');
  shown([{ ...snaps, where: 'retained' }, tes], { on: ['tes'], deleted: [] }, [mine]);
  folders[KEPT] = ['snaps'];
  pageAway();
  await checkDevice();
  expect(everything()).toEqual(NOTHING);
  expect(listDir).toHaveBeenCalledTimes(3);
  await checkDevice();
  expect(listDir).toHaveBeenCalledTimes(3);
  folders[KEPT] = [];
  pageAway();
  await checkDevice();
  expect(everything()).toEqual(ALL);
});

it('reads the free space again now and then: a deleted pack frees it later', async () => {
  const { call } = device('snaps,tes');
  const free = (n: number) => ({ version: 1, free_low: n, free_high: 0 });
  queryClient.setQueryData(['space'], { system: 1, user: 1 });
  const inputs = await call('config.get_v2');
  call
    .mockResolvedValueOnce(inputs)
    .mockResolvedValueOnce(free(5) as never)
    .mockResolvedValueOnce(free(6) as never);
  await checkDevice();
  expect(queryClient.getQueryData(['space'])).toEqual({ system: 5, user: 6 });
  call.mockClear();
  await checkDevice();
  expect(call).toHaveBeenCalledTimes(1);
});

it('leaves the OP-XY its quiet seconds while a change waits: the repeated reads go out together, 12 s apart or more', async () => {
  const { call, listDir } = device('tes');
  shown([snaps, tes], { on: ['tes'], deleted: [] });
  queryClient.setQueryData(['space'], { system: 1, user: 1 });
  const inputs = await call('config.get_v2');
  const at = new Set<number>();
  call.mockImplementation(async (name: string) => {
    if (name === 'config.get_v2') return inputs;
    at.add(Date.now());
    return { version: 1, free_low: 1, free_high: 0 } as never;
  });
  listDir.mockImplementation(async (path: string) => {
    at.add(Date.now());
    return (folders[path] ?? []).map((name) => ({ name }));
  });
  for (let n = 0; n < 20; n++) {
    await checkDevice();
    vi.advanceTimersByTime(3000);
  }
  const times = [...at];
  expect(times).toHaveLength(4);
  expect(Math.min(...times.slice(1).map((t, i) => t - times[i]!))).toBeGreaterThanOrEqual(12_000);
  expect(listDir).toHaveBeenCalledTimes(4);
});

it('looks at once after the OP-XY was busy, as while it applies changes', async () => {
  const { call } = device('tes');
  shown([snaps, tes], { on: ['tes'], deleted: [] });
  await checkDevice(); // the repeated look: still waiting
  folders[DLC] = ['tes'];
  await checkDevice();
  expect(everything()).toEqual(NOTHING);
  call.mockRejectedValueOnce(new XyfError('busy', 'busy'));
  await checkDevice();
  await checkDevice();
  expect(everything()).toEqual(ALL);
});
