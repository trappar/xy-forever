// A found pack's size (src/manage/data.ts) is kept while the connection lasts: only a change to that pack has it read
// again.
import { afterEach, expect, it } from 'vitest';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { queryClient } from '@/link/device.ts';
import { foundPacksChanged } from '@/manage/data.ts';

const stale = () =>
  ['dc', 'snaps'].filter((id) => queryClient.getQueryState(['found-size', id])?.isInvalidated !== false);
const read = () => ['dc', 'snaps'].forEach((id, i) => queryClient.setQueryData(['found-size', id], i + 1));

afterEach(() => useConnection.setState({ client: null }));

it('a change on the Files page marks the found packs it touches, no other', () => {
  const dlc = '/yaffs2/content/dlc';
  for (const [path, expected] of [
    ['/yaffs2/content/user/a.wav', []],
    [`${dlc}/dc2/a.wav`, []],
    [`${dlc}/dc/presets/a.wav`, ['dc']],
    [`${dlc}/snaps`, ['snaps']],
    [dlc, ['dc', 'snaps']],
    [undefined, ['dc', 'snaps']],
  ] as const) {
    read();
    foundPacksChanged(path);
    expect(stale(), path).toEqual(expected);
  }
});

it('a new connection reads them again', () => {
  read();
  useConnection.setState({ client: {} as Client });
  expect(queryClient.getQueryData(['found-size', 'dc'])).toBeUndefined();
});
