// deleteMod (src/manage/delete-mod.ts): what the notice says when a mod can't be deleted, whether it is off by then or
// nothing changed. A fake connection; the deletion itself: clients/ts/test/files.spec.ts and e2e/app.e2e.ts.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError } from 'xy-forever';
import type { Client, InstalledMods, ModFile } from 'xy-forever';
import { modSettings } from 'xy-forever/test/open-xy-build.ts';
import { useConnection } from '@/link/connection.ts';
import { queryClient } from '@/link/device.ts';
import { deleteMod } from '@/manage/delete-mod.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)

const mod = (id: string, name: string, problem: string | null = null) => ({ id, name, problem }) as ModFile;

/** An OP-XY with dust on; fails: the command that fails, with error. */
function device(fails?: 'file.write_staged' | 'file.delete', code: 'storage' | 'disconnected' = 'storage') {
  const fail = (command: typeof fails) => {
    if (command !== fails) return;
    client.connected = code !== 'disconnected';
    throw new XyfError(code, code, { command: command!, fields: { error: 5 } });
  };
  const done: string[] = [];
  const client = {
    connected: true,
    settings: modSettings(['dust']),
    waits: '',
    info: { hello: { proto: '1.58' } },
    call: async (name: string, { mods }: { mods: string }) => {
      if (name === 'config.get_v2')
        return { record: 1, flags: 0, saving: 0, base: 'oxy', generation: '', mods: client.waits, packs: '' };
      done.push(mods);
      return {};
    },
    readFile: async () => client.settings,
    writeFile: async () => {
      fail('file.write_staged');
      done.push('settings');
    },
    deleteFile: async (path: string) => {
      fail('file.delete');
      done.push(path);
    },
  };
  useConnection.setState({ client: client as unknown as Client });
  const settings = { state: 'ok', on: new Set(['dust']) };
  queryClient.setQueryData(['mods'], { files: [], settings } as unknown as InstalledMods);
  return { client, done };
}
const said = (work: Promise<void>) => work.then(String, (error: Error) => error.message);

afterEach(() => {
  useConnection.setState({ client: null });
  queryClient.clear();
});

it('turns the mod off, then deletes its file; one the settings do not name only loses its file', async () => {
  const { done } = device();
  await deleteMod(mod('dust', 'Dust'));
  await deleteMod(mod('torn', 'torn', 'The file is damaged.'));
  const files = ['dust', 'torn'].map((id) => `/yaffs2/open-xy/modules/${id}.xymod`);
  expect(done).toEqual(['settings', ...files]);
});

it('a switch that waits to turn it on goes first', async () => {
  const { client, done } = device();
  client.waits = '+dust,-halo';
  await deleteMod(mod('dust', 'Dust'));
  expect(done).toEqual(['-dust', 'settings', '/yaffs2/open-xy/modules/dust.xymod']);
});

it('a failure says whether the mod is off by then', async () => {
  const why = "The device's file system failed (error 5).";
  device('file.delete');
  expect(await said(deleteMod(mod('dust', 'Dust')))).toBe(`Dust is off, but couldn't be deleted. ${why}`);
  expect(await said(deleteMod(mod('torn', 'torn', 'damaged')))).toBe(`torn.xymod couldn't be deleted. ${why}`);
  device('file.write_staged');
  expect(await said(deleteMod(mod('dust', 'Dust')))).toBe(`Dust couldn't be deleted. ${why}`);
  device('file.delete', 'disconnected');
  expect(await said(deleteMod(mod('dust', 'Dust')))).toBe('The connection to your OP-XY was lost while deleting Dust.');
});

it("a newer Open-XY's settings: nothing is deleted", async () => {
  const { client, done } = device();
  client.settings = modSettings(['dust'], { schema_version: 2 });
  expect(await said(deleteMod(mod('dust', 'Dust')))).toBe(
    "Dust couldn't be deleted. These mod settings are from a newer Open-XY.",
  );
  expect(done).toEqual([]);
});
