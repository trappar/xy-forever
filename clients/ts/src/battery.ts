// The battery and which way the power goes over USB-C (battery.get), as the menu last read them.
import type { CallOptions, Client } from './client.ts';
import * as v1 from './v1.ts';

export interface Battery {
  readonly percent: number;
  /** Into the battery; negative while it empties. */
  readonly currentMa: number;
  readonly voltageMv: number;
  readonly temperatureC: number;
  /** The OP-XY powers the computer and empties its battery: unplugging and replugging the cable changes it. */
  readonly powersComputer: boolean;
  /** The most it takes over USB-C; 0 while it powers the computer. */
  readonly limitMa: number;
  /** How old the reading is. */
  readonly ageMs: number;
}

/** Whether the OP-XY's XY Forever answers battery.get. */
export const batterySupported = (client: Client): boolean => client.info.hello.answers(v1.TYPE['battery.get']);

/** The menu's last reading (about once a minute, and after a USB change); null: it has none. The request does not keep
 * the screen saver off. */
export async function readBattery(client: Client, options?: CallOptions): Promise<Battery | null> {
  const r = await client.call('battery.get', { version: 1 }, options);
  if (!r.known) return null;
  return {
    percent: r.percent,
    currentMa: r.current_ma | 0, // signed, sent as u32
    voltageMv: r.voltage_mv,
    temperatureC: r.temperature_c | 0,
    powersComputer: r.direction === 1,
    limitMa: r.limit_ma,
    ageMs: r.age_ms,
  };
}
