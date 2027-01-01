// savePack (src/manage/data.ts): pack switches shown at once and saved in the order made; the ones made while a save runs go
// together in the next one; a read under way when one is made never puts the row back; one the OP-XY refuses because
// it started booting is put back at once with one line. A fake connection whose config.get answers what config.set
// saved, its first config.set held until the test lets it go.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError, packInputs } from 'xy-forever';
import type { Client, ContentPack, SavedInputs } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { savePack } from '@/manage/data.ts';
import type { Packs } from '@/manage/data.ts';
import { queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)
const failures = () => vi.mocked(notice).mock.calls.filter(([, kind]) => kind === 'error');

const pack = (id: string): ContentPack => ({ id, name: id, where: 'retained', source: `${id}.tfw`, bytes: 1 });
const [snaps, tes] = [pack('snaps'), pack('tes')];
const shown = () => [...(queryClient.getQueryData<Packs>(['packs'])?.saved.packs?.on ?? [])].sort();
const settled = () => vi.waitFor(() => expect(queryClient.isMutating()).toBe(0));

/** A connected OP-XY with snaps and tes on; sets: the pack lists config.set saved, in order; booted: from the second
 * config.set on, the OP-XY has started booting. */
function device(booted = false) {
  let packs = 'packs=snaps,tes\n';
  let hold: (() => void) | null = null;
  const held = new Promise<void>((resolve) => (hold = resolve));
  const sets: string[] = [];
  const call = vi.fn(async (name: string, request: { packs?: string }) => {
    if (name === 'config.get_v2')
      return { record: 1, count: 0, flags: 0, saving: 0, base: 'opxy-121', generation: '', mods: '', packs };
    if (name !== 'config.set_v2') throw new Error(name);
    if (!sets.length) await held;
    else if (booted) throw new XyfError('booting', 'config.set_v2: the device answered booting', { status: 22 });
    sets.push(request.packs!);
    packs = request.packs!;
    return { reason: '' };
  });
  useConnection.setState({
    client: { call, connected: true, pause: async () => {}, info: { hello: { proto: '1.60' } } } as unknown as Client,
  });
  const saved = { base: 'opxy-121', packs: packInputs(packs) } as unknown as SavedInputs;
  queryClient.setQueryData<Packs>(['packs'], { packs: [snaps, tes], held: 2, saved });
  return { sets, release: () => hold!() };
}

afterEach(() => {
  expect(failures()).toEqual([]); // no false failure (a test that wants one clears it)
  vi.mocked(notice).mockClear();
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('switches made quickly, on one pack and another, all show at once and end saved in order', async () => {
  const { sets, release } = device();
  savePack(snaps, 'off');
  savePack(snaps, 'on');
  savePack(tes, 'off');
  savePack(snaps, 'off');
  await vi.waitFor(() => expect(shown()).toEqual([]));
  release();
  await settled();
  // the first as made; the three made while it was saved, together in the next, the last one winning
  expect(sets).toEqual(['packs=tes\n', 'packs=\n']);
  expect(shown()).toEqual([]);
});

it('a read of the packs under way when a switch is made does not put the switch back; they are read again after', async () => {
  const { release } = device();
  let answer: (data: Packs) => void = () => {};
  const old = queryClient.getQueryData<Packs>(['packs'])!;
  const reading = queryClient.fetchQuery({
    queryKey: ['packs'],
    queryFn: () => new Promise<Packs>((resolve) => (answer = resolve)),
    staleTime: 0,
  });
  savePack(tes, 'off');
  await vi.waitFor(() => expect(shown()).toEqual(['snaps']));
  answer(old); // read before the switch reached the OP-XY
  await reading.catch(() => {}); // (stopped)
  expect(shown()).toEqual(['snaps']);
  release();
  await settled();
  expect(queryClient.getQueryState(['packs'])?.isInvalidated).toBe(true); // read again
});

it('switches the OP-XY refuses because it started booting are put back at once, with one line', async () => {
  const { sets, release } = device(true);
  savePack(snaps, 'off');
  savePack(tes, 'off'); // made while the first is saved: the next save, which the booting OP-XY refuses
  await vi.waitFor(() => expect(shown()).toEqual([]));
  release();
  await settled();
  expect(sets).toEqual(['packs=tes\n']);
  expect(shown()).toEqual(['tes']); // the first saved, the refused one back
  expect(failures()).toEqual([['Not saved: your OP-XY was already starting up.', 'error']]);
  vi.mocked(notice).mockClear();
});
