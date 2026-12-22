// What a change on the Files page has read again (src/manage/data.ts), and nothing more. A found pack's size is kept while
// the connection lasts: only a change to that pack has it read again.
import { afterEach, expect, it } from 'vitest';
import type { Client } from 'xy-forever';
import { useConnection } from '@/link/connection.ts';
import { queryClient } from '@/link/device.ts';
import { filesChanged, foundPacksChanged } from '@/manage/data.ts';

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

it('a change on the Files page has the free space and the folders read again, the packs and firmware where it is theirs', () => {
  const keys = ['space', 'files', 'packs', 'firmware'];
  const system = '/yaffs2/xy-forever';
  for (const [path, lists] of [
    ['/fat32/projects/a.xy', []],
    ['/yaffs2/content/dlc/dc/presets/a.wav', []],
    [`${system}/notes.txt`, []],
    ['/yaffs2/content/dlc/dc', ['packs']],
    ['/yaffs2/content/dlc/dc/manifest.json', ['packs']],
    ['/yaffs2/content', ['packs']],
    [`${system}/firmware/user-mine/os.ldr`, ['firmware']],
    [`${system}/inbox/a.tfw`, ['packs', 'firmware']],
  ] as const) {
    for (const key of keys) queryClient.setQueryData([key], {});
    void filesChanged(path);
    expect(
      keys.filter((key) => queryClient.getQueryState([key])?.isInvalidated),
      path,
    ).toEqual(['space', 'files', ...lists]);
  }
});
