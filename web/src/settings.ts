// The Settings page's data (#516): the OP-XY's settings (settings.get), and Mod memory while mods are on (config.get).
// A pick is shown at once and sent as the OP-XY's own Settings pages take it: in effect at once, saved by the OP-XY a
// moment later; nothing waits for that. One the OP-XY refuses is put back, with its reason in the notice. USB mode MTP
// asks first: serial goes off, so the app disconnects and can reconnect only once it is changed back on the OP-XY.
// A change made on the OP-XY itself shows when the page opens and when checkDevice (data.ts) sees it.
import { MutationObserver, useQuery } from '@tanstack/react-query';
import { SERIAL_OFF_VALUE, configGet, configSend, settingsAnswered, settingsGet, settingsSet } from 'xy-forever';
import type { Client, DeviceSettings, SavedInputs, SettingName } from 'xy-forever';
import { SERIAL_OFF_TEXT } from 'xy-forever/app';
import { confirmAction } from './ask.tsx';
import { useConnection } from './connection.ts';
import { device, disconnect, queryClient } from './device.ts';
import { modsOn } from './flags.ts';
import { notice } from './notice.ts';

export interface Settings {
  /** null: this OP-XY's XY Forever cannot change settings over USB (before protocol 1.43). */
  readonly device: DeviceSettings | null;
  /** Mod memory while mods are on (config.get); else null. */
  readonly saved: SavedInputs | null;
}

/** Mod memory, the Mods section's one setting (config.set): the device's names, with what each does. */
export const MEMORY = {
  label: 'mod memory',
  doc: 'How much memory mods get; a change applies from the next start.',
  values: [
    { label: '2 MiB', doc: 'Mods get 2 MiB, from the next start.' },
    { label: '4 MiB', doc: 'Mods get 4 MiB (experimental), from the next start.' },
  ],
} as const;

export async function readSettings(client: Client = device()): Promise<Settings> {
  return {
    device: settingsAnswered(client) ? await settingsGet(client) : null,
    saved: modsOn() ? await configGet(client) : null,
  };
}

export const useSettings = () =>
  useQuery({ queryKey: ['settings'], queryFn: () => readSettings(), refetchOnMount: 'always' });

const show = (change: (s: Settings) => Settings): void => {
  queryClient.setQueryData<Settings>(['settings'], (s) => s && change(s));
};

/** Sends work in the device scope, after any earlier action; a failure puts before back and says why. */
function send(before: Settings | undefined, work: () => Promise<void>): Promise<void> {
  return new MutationObserver(queryClient, { mutationFn: work }).mutate().catch(() => {
    if (before) queryClient.setQueryData(['settings'], before); // (the notice: device.ts's mutation cache)
  });
}

/**
 * A value picked for a setting: shown at once and sent. USB mode MTP first asks; once sent, the app disconnects (the
 * OP-XY answers no serial request until it is changed back there) and says how to come back.
 */
export async function pickSetting(name: SettingName, value: number): Promise<void> {
  const serialOff = name === SERIAL_OFF_VALUE.name && value === SERIAL_OFF_VALUE.value;
  if (
    serialOff &&
    !(await confirmAction(
      'Turn serial off?',
      'With USB mode MTP your OP-XY stops answering this site and xyf. To connect again, pick MTP + serial in ' +
        'Settings > USB mode on the OP-XY itself.',
      'Turn serial off',
      true,
    ))
  )
    return;
  const before = queryClient.getQueryData<Settings>(['settings']);
  show((s) => (s.device ? { ...s, device: { ...s.device, values: { ...s.device.values, [name]: value } } } : s));
  await send(before, async () => {
    await settingsSet(device(), name, value);
    if (!serialOff) return;
    await disconnect();
    notice(SERIAL_OFF_TEXT, 'error');
  });
}

/** Mod memory picked (config.set with the saved selection, as the OP-XY's Mods page flips it): shown at once. */
export async function pickMemory(expanded: boolean): Promise<void> {
  const before = queryClient.getQueryData<Settings>(['settings']);
  const saved = before?.saved;
  if (!saved) return;
  show((s) => ({ ...s, saved: { ...saved, expanded } }));
  await send(before, () => configSend(device(), { mods: saved.mods, expanded, unverified: saved.unverified }));
}

/** checkDevice's part (data.ts): the settings as the OP-XY has them now, shown when a change made there differs. */
export async function checkSettings(client: Client): Promise<void> {
  const shown = queryClient.getQueryData<Settings>(['settings'])?.device;
  if (!shown || !settingsAnswered(client)) return;
  const now = await settingsGet(client, { readMs: 0 });
  if (useConnection.getState().client !== client || queryClient.isMutating() > 0) return; // a pick of ours meanwhile
  if (JSON.stringify([now.values, now.newer]) !== JSON.stringify([shown.values, shown.newer]))
    show((s) => ({ ...s, device: now }));
}
