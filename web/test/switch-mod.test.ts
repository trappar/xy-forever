// switchMod (src/manage/mods.ts): mod switches shown at once and saved to settings.json, those made while a save runs
// together in the next one; one that can't be saved is put back with one line. A fake connection holding settings.json.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError } from 'xy-forever';
import type { Client } from 'xy-forever';
import type { InstalledMods } from 'xy-forever/app';
import { modSettings } from 'xy-forever/test/open-xy-build.ts';
import { useConnection } from '@/link/connection.ts';
import { queryClient } from '@/link/device.ts';
import { modChanged, modsAdded, switchMod } from '@/manage/mods.ts';
import { notice } from '@/app/notice.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)

const shown = () => [...(queryClient.getQueryData<InstalledMods>(['mods'])?.settings.on ?? [])].sort();
const settled = () => vi.waitFor(() => expect(queryClient.isMutating()).toBe(0));

/** An OP-XY with dust on; its first write waits for release, and fails with error if given. */
function device(error?: XyfError) {
  let release = (): void => {};
  const held = new Promise<void>((resolve) => (release = resolve));
  let file = modSettings(['dust']);
  const writes: string[][] = [];
  const client = {
    connected: true,
    readFile: async () => file,
    writeFile: async (_path: string, data: Uint8Array) => {
      await held;
      if (error) throw error;
      file = data;
      const { modules } = JSON.parse(new TextDecoder().decode(data)) as {
        modules: Record<string, { enabled: boolean }>;
      };
      writes.push(Object.keys(modules).filter((id) => modules[id]!.enabled));
    },
  };
  useConnection.setState({ client: client as unknown as Client });
  const settings = { state: 'ok', on: new Set(['dust']) } as const;
  queryClient.setQueryData<InstalledMods>(['mods'], {
    files: [],
    settings,
    audio: null,
    gui: null,
    skipped: new Map(),
    held: null,
  });
  return { writes, release: () => release() };
}

afterEach(() => {
  vi.mocked(notice).mockClear();
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('quick switches show at once and are saved in order, the later ones in one write', async () => {
  const { writes, release } = device();
  switchMod('halo', true);
  await vi.waitFor(() => expect(shown()).toEqual(['dust', 'halo']));
  await vi.waitFor(() => expect(queryClient.isMutating()).toBe(1));
  switchMod('dust', false);
  switchMod('silt', true);
  switchMod('halo', false);
  await vi.waitFor(() => expect(shown()).toEqual(['silt']));
  release();
  await settled();
  expect(writes.length).toBeLessThanOrEqual(2);
  expect(writes.at(-1)).toEqual(['silt']);
  expect(shown()).toEqual(['silt']);
});

it('a switch that is not saved goes back, with one line', async () => {
  const { writes, release } = device(new XyfError('booting', 'the device answered booting', { status: 22 }));
  switchMod('halo', true);
  await vi.waitFor(() => expect(shown()).toEqual(['dust', 'halo']));
  release();
  await settled();
  expect([writes, shown()]).toEqual([[], ['dust']]);
  expect(vi.mocked(notice).mock.calls.filter(([, kind]) => kind === 'error')).toHaveLength(1);
});

it("before Open-XY's first start only what was switched here is a change; after one, what differs from it", async () => {
  const { release } = device();
  release();
  const { client } = useConnection.getState();
  const mods = () => queryClient.getQueryData<InstalledMods>(['mods'])!;
  const changed = (from: InstalledMods = mods()) =>
    ['dust', 'halo', 'silt'].filter((id) => modChanged(client, from, id));
  expect(changed()).toEqual([]); // dust: added, no more
  switchMod('dust', false);
  switchMod('halo', true);
  await vi.waitFor(() => expect(changed()).toEqual(['dust', 'halo']));
  switchMod('dust', true);
  await vi.waitFor(() => expect(changed()).toEqual(['halo']));
  await settled();
  const rows = new Map([['silt', { state: 'active', reason: 0, detail: '', crc32: '00000000' }]]);
  expect(changed({ ...mods(), audio: { rows } } as unknown as InstalledMods)).toEqual(['dust', 'halo', 'silt']);
  modsAdded(client!, ['halo']); // its file added again, which turns it on
  expect(changed()).toEqual([]);
});
