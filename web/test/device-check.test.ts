// checkDevice (src/data.ts): a change made on the OP-XY itself (its Content or Firmware page, an undo in its changes
// list) shows on the site; a fake connection whose config.get answers the OP-XY's saved inputs.
import { expect, it, vi } from 'vitest';
import type { Client, ContentPack, SavedInputs } from 'xy-forever-client';
import { useConnection } from '../src/connection.ts';
import { checkDevice } from '../src/data.ts';
import type { Library, Packs } from '../src/data.ts';
import { queryClient } from '../src/device.ts';

const saved = (on: string[], base = 'opxy-121') => ({ base, packs: { on, deleted: [] } }) as unknown as SavedInputs;
const snaps: ContentPack = { id: 'snaps', name: 'Snaps', where: 'enabled', source: 'snaps.tfw', bytes: 1 };
const tes: ContentPack = { id: 'tes', name: 'tes', where: 'retained', source: 'tes.tfw', bytes: 1 };

/** A connected OP-XY whose config.get answers packs (on) and base; the pages show snaps and tes on. */
function device(packs: string, base = 'opxy-121') {
  const call = vi.fn(async (name: string) => {
    if (name !== 'config.get_v2') throw new Error(name);
    return { record: 1, count: 0, flags: 0, saving: 0, base, generation: '', mods: '', packs: `packs=${packs}\n` };
  });
  useConnection.setState({ client: { call, connected: true } as unknown as Client });
  queryClient.setQueryData<Packs>(['packs'], { packs: [snaps, tes], saved: saved(['snaps', 'tes']) });
  queryClient.setQueryData<Library>(['firmware'], { entries: [], saved: saved(['snaps', 'tes']), running: null });
  return call;
}
const stale = (key: string) => queryClient.getQueryState([key])?.isInvalidated ?? false;

it("reads the packs again once the OP-XY's saved packs differ from the ones shown (an undo on the OP-XY)", async () => {
  const call = device('snaps');
  await checkDevice();
  expect(call).toHaveBeenCalledTimes(1); // one small request
  expect([stale('packs'), stale('firmware')]).toEqual([true, true]);
});

it('reads nothing again while the OP-XY has what the pages show, in any order', async () => {
  device('tes,snaps');
  await checkDevice();
  expect([stale('packs'), stale('firmware')]).toEqual([false, false]);
});

it('reads the firmware again when what boots next changed on the OP-XY', async () => {
  device('snaps,tes', 'user-mine');
  await checkDevice();
  expect([stale('packs'), stale('firmware')]).toEqual([false, true]);
});
