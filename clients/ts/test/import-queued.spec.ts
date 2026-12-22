// A queued firmware unpacked at the menu (src/firmware.ts importQueuedFirmware): what each answer means. The device's
// side runs in tests/test_sim_import_now.py.
import { expect, it } from 'vitest';
import type { Client } from '../src/client.ts';
import { XyfError } from '../src/errors.ts';
import { importQueuedFirmware } from '../src/firmware.ts';

/** An OP-XY that answers the start with an error or none, then these states in turn. */
function device(proto: string, refused: 'state' | null, states: readonly { state: number; reason?: string }[] = []) {
  const left = [...states];
  const modes: number[] = [];
  const client = {
    info: { proto },
    pause: async () => {},
    call: async (name: string, fields: { mode: number }) => {
      if (name === 'job.status') return { job: 1, phase: 4, done: 3, total: 4, detail: new Uint8Array(1) };
      modes.push(fields.mode);
      if (fields.mode && refused) throw new XyfError(refused, 'no', { command: 'menu.converge', status: 3 });
      return fields.mode ? {} : { reason: '', ...left.shift()! };
    },
  } as unknown as Client;
  return { client, modes };
}

it('is ready once the menu is idle again', async () => {
  const { client, modes } = device('1.53', null, [{ state: 1 }, { state: 0 }]);
  const seen: (number | null)[] = [];
  expect(await importQueuedFirmware(client, 'opxy-126', { onProgress: (f) => seen.push(f) })).toEqual({
    ready: true,
    reason: '',
  });
  expect(modes).toEqual([4, 0, 0]);
  expect(seen).toEqual([null, 0.75]);
});

it('stays queued on an older OP-XY, when refused, and when stopped', async () => {
  const old = device('1.52', null);
  expect(await importQueuedFirmware(old.client, 'opxy-126')).toEqual({ ready: false, reason: '' });
  expect(old.modes).toEqual([]);
  expect(await importQueuedFirmware(device('1.53', 'state').client, 'opxy-126')).toEqual({ ready: false, reason: '' });
  const stopped = device('1.53', null, [{ state: 2, reason: 'Stopped: the next start imports it.' }]);
  expect(await importQueuedFirmware(stopped.client, 'opxy-126')).toEqual({
    ready: false,
    reason: 'Stopped: the next start imports it.',
  });
});
