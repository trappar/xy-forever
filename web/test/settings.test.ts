// The Settings page's picks (src/manage/settings.ts, #516): shown at once and sent as the OP-XY's own knob; one the OP-XY
// refuses goes back with its reason; USB mode MTP asks first and, once sent, ends the connection with the way back; a
// change made on the OP-XY shows at the next check. A fake connection whose settings.get answers what settings.set set.
import { afterEach, expect, it, vi } from 'vitest';
import { XyfError } from 'xy-forever';
import type { Client } from 'xy-forever';
import { SERIAL_OFF_TEXT } from 'xy-forever/app';
import { confirmAction } from '@/app/ask.tsx';
import { useConnection } from '@/link/connection.ts';
import { queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';
import { checkSettings, pickSetting, readSettings } from '@/manage/settings.ts';
import type { Settings } from '@/manage/settings.ts';

vi.mock('@/app/notice.ts', () => ({ notice: vi.fn() })); // (the toasts need a page)
vi.mock('@/app/ask.tsx', () => ({ confirmAction: vi.fn() }));
const failures = () =>
  vi
    .mocked(notice)
    .mock.calls.filter(([, kind]) => kind === 'error')
    .map(([text]) => text);
const shown = () => queryClient.getQueryData<Settings>(['settings'])?.device?.values;
const settled = () => vi.waitFor(() => expect(queryClient.isMutating()).toBe(0));
const NEWER = 'settings.json is from a newer XY Forever: kept unchanged.';

/** A connected OP-XY (confirm on, the rest the defaults); refuse: settings.set answers refused, as with a newer file. */
async function connected(refuse = false) {
  const values = { power_on: 0, usb: 0, confirm: 1, saver: 0, workspaces: 1 };
  const sets: number[][] = [];
  const call = vi.fn(async (name: string, request: { setting: number; value: number }) => {
    if (name === 'settings.get') return { version: 1, ...values, newer: 0, saving: 0 };
    if (name !== 'settings.set') throw new Error(name);
    sets.push([request.setting, request.value]);
    if (refuse) throw new XyfError('refused', 'settings.set: refused', { status: 14, fields: { reason: NEWER } });
    values[(['power_on', 'usb', 'confirm', 'saver', 'workspaces'] as const)[request.setting]!] = request.value;
    return { version: 1, reason: '' };
  });
  const client = {
    call,
    close: vi.fn(async () => {}),
    connected: true,
    pause: async () => {},
    info: { hello: { answers: () => true } },
  } as unknown as Client;
  useConnection.setState({ client });
  queryClient.setQueryData(['settings'], await readSettings(client));
  return { sets, values, client };
}

afterEach(() => {
  vi.mocked(notice).mockClear();
  vi.mocked(confirmAction).mockReset();
  useConnection.setState({ client: null, held: false });
  queryClient.clear();
});

it('a pick shows at once and is sent as the setting and its value', async () => {
  const { sets } = await connected();
  const picking = pickSetting('saver', 4);
  expect(shown()?.saver).toBe(4);
  await picking;
  await settled();
  expect(sets).toEqual([[3, 4]]);
  expect(confirmAction).not.toHaveBeenCalled();
  expect(failures()).toEqual([]);
});

it('one the OP-XY refuses goes back, and the notice says why', async () => {
  await connected(true);
  await pickSetting('confirm', 0);
  await settled();
  expect(shown()?.confirm).toBe(1);
  expect(failures()).toEqual([NEWER]);
});

it('USB mode MTP asks first: cancelled, nothing is sent; confirmed, it is sent and the app disconnects', async () => {
  const { sets, client } = await connected();
  vi.mocked(confirmAction).mockResolvedValue(false);
  await pickSetting('usb', 1);
  expect((confirmAction as ReturnType<typeof vi.fn>).mock.calls[0]![0]).toBe('Turn serial off?');
  expect([sets, shown()?.usb]).toEqual([[], 0]);
  vi.mocked(confirmAction).mockResolvedValue(true);
  await pickSetting('usb', 1);
  await settled();
  expect(sets).toEqual([[1, 1]]);
  expect(client.close).toHaveBeenCalled();
  expect(useConnection.getState()).toMatchObject({ client: null, held: true });
  expect(failures()).toEqual([SERIAL_OFF_TEXT]);
});

it('a change made on the OP-XY shows at the next check', async () => {
  const { values, client } = await connected();
  values.power_on = 1;
  await checkSettings(client);
  expect(shown()?.power_on).toBe(1);
});
