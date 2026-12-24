// readBattery (src/battery.ts) against a fake client: signed numbers, the power's direction, no reading.
import { expect, test, vi } from 'vitest';
import { batterySupported, readBattery } from '../src/battery.ts';
import type { Client } from '../src/client.ts';
import * as v1 from '../src/v1.ts';

const reply = {
  version: 1,
  known: 1,
  percent: 61,
  current_ma: 2 ** 32 - 970,
  voltage_mv: 3900,
  temperature_c: 2 ** 32 - 2,
  direction: 1,
  limit_ma: 0,
  age_ms: 40,
};

function fake(fields: object, cmds = 1n << BigInt(v1.TYPE['battery.get'])) {
  const hello = v1.parseHello(`XYF1;proto=${v1.VERSION};cmds=${cmds.toString(16).padStart(32, '0')}`);
  return { info: { hello }, call: vi.fn(async () => ({ ...reply, ...fields })) } as unknown as Client;
}

test('a reading: signed current and temperature, the direction', async () => {
  expect(await readBattery(fake({}))).toEqual({
    percent: 61,
    currentMa: -970,
    voltageMv: 3900,
    temperatureC: -2,
    powersComputer: true,
    limitMa: 0,
    ageMs: 40,
  });
  expect(await readBattery(fake({ direction: 0, current_ma: 640 }))).toMatchObject({
    currentMa: 640,
    powersComputer: false,
  });
});

test('nothing read yet: null; an older XY Forever does not answer it', async () => {
  expect(await readBattery(fake({ known: 0 }))).toBeNull();
  expect(batterySupported(fake({}))).toBe(true);
  expect(batterySupported(fake({}, 0n))).toBe(false);
});
