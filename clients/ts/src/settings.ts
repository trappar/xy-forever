// The device settings over USB (protocol 1.43; 0.4.0 speaks 1.42): settings.get reads them, settings.set changes one as picking a
// value on the OP-XY's own Settings pages does: in effect at once, shown on those pages, and saved by the device a
// moment later. The settings, their values and a few words on what each does are the spec's (`SETTINGS`, generated
// from protocol/v1.json): the device's own names, the same words xyf shows. USB mode MTP only turns serial off: the
// set answers ok, then every request but hello answers serial_off until it is changed back on the device.
import type { CallOptions, Client } from './client.ts';
import { XyfError, isXyfError } from './errors.ts';
import { COMMANDS, SETTINGS } from './v1.ts';
import type { SettingName } from './v1.ts';

export { SETTINGS };
export type { SettingName, SettingSpec, SettingValue } from './v1.ts';

export interface DeviceSettings {
  /** Each setting's value: its index in SETTINGS[i].values. */
  readonly values: Readonly<Record<SettingName, number>>;
  /** settings.json is from a newer XY Forever: values are the defaults and nothing can be changed. */
  readonly newer: boolean;
  /** 'saved': what settings.json holds; 'writing': a change waits for its quiet moment; 'failed': its write failed. */
  readonly write: 'saved' | 'writing' | 'failed';
}

/** The value that turns serial off (USB mode MTP only): an app warns before it sends it. */
export const SERIAL_OFF_VALUE: { readonly name: SettingName; readonly value: number } = { name: 'usb', value: 1 };

/** The device answers settings.get and settings.set (protocol 1.43 and later). */
export const settingsAnswered = (client: Client): boolean =>
  client.info.hello.answers(COMMANDS['settings.get'].type) && client.info.hello.answers(COMMANDS['settings.set'].type);

type Wait = CallOptions & { readMs?: number; pollMs?: number };

/** call, asked again while the device answers busy (before its one read of settings.json a boot) for up to readMs. */
async function patient<T>(client: Client, options: Wait, call: (o: CallOptions) => Promise<T>): Promise<T> {
  const { readMs = 10000, pollMs = 100, ...rest } = options;
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  for (let waited = 0; ; waited += pollMs) {
    try {
      return await call(rest);
    } catch (error) {
      if (!isXyfError(error, 'busy') || waited >= readMs) throw error;
      await client.pause(pollMs, rest.signal);
    }
  }
}

/** The settings as the OP-XY's Settings pages show them now (settings.get). */
export async function settingsGet(client: Client, options: Wait = {}): Promise<DeviceSettings> {
  const r = await patient(client, options, (o) => client.call('settings.get', { version: 1 }, o));
  return {
    values: { power_on: r.power_on, usb: r.usb, confirm: r.confirm, saver: r.saver, workspaces: r.workspaces },
    newer: r.newer === 1,
    write: r.saving === 0 ? 'saved' : r.saving === 1 ? 'writing' : 'failed',
  };
}

/**
 * Changes one setting (settings.set) as its knob on the OP-XY does: in effect at once, saved by the device a moment
 * later. value: an index in the setting's SETTINGS values. A settings.json from a newer XY Forever is an XyfError
 * 'refused' whose message is the device's reason. Ask first before SERIAL_OFF_VALUE: after it this client's next call
 * fails with serial_off.
 */
export async function settingsSet(client: Client, name: SettingName, value: number, options: Wait = {}): Promise<void> {
  const setting = SETTINGS.findIndex((s) => s.name === name);
  if (setting < 0 || !Number.isInteger(value) || value < 0 || value >= SETTINGS[setting]!.values.length)
    throw new TypeError(`settingsSet: ${name} has no value ${value}`);
  try {
    await patient(client, options, (o) => client.call('settings.set', { version: 1, setting, value }, o));
  } catch (error) {
    if (!isXyfError(error, 'refused')) throw error;
    const reason = String(error.fields?.['reason'] ?? '') || 'the OP-XY did not change it';
    throw new XyfError('refused', reason, {
      command: 'settings.set',
      status: error.status,
      fields: error.fields,
      cause: error,
    });
  }
}
