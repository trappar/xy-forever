// The Settings page's data: the OP-XY's settings (settings.get).
// A pick is shown at once and sent as the OP-XY's own Settings pages take it: in effect at once, saved by the OP-XY a
// moment later; nothing waits for that. After one the OP-XY refuses the settings are read again, its reason in the notice. USB mode MTP
// asks first: serial goes off, so the app disconnects and can reconnect only once it is changed back on the OP-XY.
// A change made on the OP-XY itself shows when the page opens and when checkDevice (data.ts) sees it.
import { MutationObserver, useQuery } from '@tanstack/react-query';
import { SERIAL_OFF_VALUE, settingsGet, settingsSet } from 'xy-forever';
import type { Client, DeviceSettings, SettingName } from 'xy-forever';
import { SERIAL_OFF_TEXT } from 'xy-forever/app';
import { confirmAction } from '@/app/ask.tsx';
import { useConnection } from '@/link/connection.ts';
import { device, disconnect, queryClient } from '@/link/device.ts';
import { notice } from '@/app/notice.ts';
import { rereadStopped, showChange } from '@/manage/shown.ts';

export const useSettings = () =>
  useQuery({ queryKey: ['settings'], queryFn: () => settingsGet(device()), refetchOnMount: 'always' });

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
        'Settings → USB → USB mode on the OP-XY itself.',
      'Turn serial off',
    ))
  )
    return;
  const save = async (): Promise<void> => {
    try {
      await settingsSet(device(), name, value);
    } catch (error) {
      await rereadStopped('settings'); // (settings.get answers even while the OP-XY boots)
      throw error;
    }
    if (!serialOff) return void rereadStopped();
    await disconnect();
    notice(SERIAL_OFF_TEXT, 'error');
  };
  showChange(
    ['settings'],
    () =>
      queryClient.setQueryData<DeviceSettings>(
        ['settings'],
        (s) => s && { ...s, values: { ...s.values, [name]: value } },
      ),
    () => void new MutationObserver(queryClient, { mutationFn: save }).mutate().catch(() => {}), // (notice)
  );
}

/** What checkDevice (data.ts) found not saved: a change the OP-XY could not write (config.get or settings.get saving 2,
 * after its three tries). Said once, until a write of it works. */
const notSaved = new Set<'inputs' | 'settings'>();
export function sayNotSaved(what: 'inputs' | 'settings', failed: boolean): void {
  if (failed && !notSaved.has(what))
    notice('Not saved: your OP-XY could not write the change. Change it again to try again.', 'error');
  if (failed) notSaved.add(what);
  else notSaved.delete(what);
}

/** checkDevice's part (data.ts): the settings as the OP-XY has them now, shown when a change made there differs. */
export async function checkSettings(client: Client): Promise<void> {
  const shown = queryClient.getQueryData<DeviceSettings>(['settings']);
  if (!shown) return;
  const now = await settingsGet(client, { readMs: 0 });
  sayNotSaved('settings', now.write === 'failed');
  if (useConnection.getState().client !== client || queryClient.isMutating() > 0) return; // a pick of ours meanwhile
  if (JSON.stringify([now.values, now.newer]) !== JSON.stringify([shown.values, shown.newer]))
    queryClient.setQueryData<DeviceSettings>(['settings'], now);
}
