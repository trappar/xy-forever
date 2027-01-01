// A queued firmware unpacked at the menu (src/firmware.ts importQueuedFirmware): what each answer means. The device's
// side runs in tests/test_sim_import_now.py.
import { expect, it } from 'vitest';
import type { Client } from '../src/client.ts';
import { XyfError } from '../src/errors.ts';
import { importQueuedFirmware } from '../src/firmware.ts';

/** The head of an official 1.2.6 .tfw. */
const HEAD = new Uint8Array(400);
HEAD.set([0xba, 0xbe, 0xca, 0xfe]);
HEAD.set([0xbe, 0xef, 0xca, 0xfe, 1], 64);
HEAD.set([1, 0, 2, 0, 6], 8);

/** An OP-XY that answers the start with an error or none, then these states in turn. */
function device(
  proto: string,
  refused: 'state' | null,
  states: readonly { state: number; reason?: string; plan?: readonly [number, number] }[] = [],
  inbox: readonly string[] = ['opxy-126.tfw'],
  code = 0,
  lost = 0,
) {
  const left = [...states];
  let plan: readonly [number, number] = [1, 1];
  const modes: number[] = [];
  const client = {
    info: { proto },
    pause: async () => {},
    listDir: async () => inbox.map((name) => ({ name, kind: 'file', size: HEAD.length })),
    readRange: async () => HEAD,
    call: async (name: string, fields: { mode: number; job: number }) => {
      if (name === 'job.status')
        // 7: the import; the latest is a startup choice's save
        return {
          job: fields.job || 8,
          phase: 4,
          done: 3,
          total: 4,
          error: 0,
          code: fields.job === 7 ? code : 0,
          detail: new Uint8Array(1),
          plan_step: plan[0],
          plan_steps: plan[1],
        };
      modes.push(fields.mode);
      if (fields.mode && lost-- > 0) throw new XyfError('timeout', 'no reply');
      if (fields.mode && refused) throw new XyfError(refused, 'no', { command: 'menu.converge', status: 3 });
      if (fields.mode) return {};
      const { plan: now, ...report } = left.shift()!;
      plan = now ?? plan;
      return { reason: '', job: 7, ...report };
    },
  } as unknown as Client;
  return { client, modes };
}

it('is ready once the menu is idle again', async () => {
  const { client, modes } = device('1.54', null, [{ state: 1 }, { state: 0 }]);
  const seen: (number | null)[] = [];
  expect(await importQueuedFirmware(client, 'opxy-126', { onProgress: (f) => seen.push(f) })).toEqual({
    ready: true,
    queued: false,
    reason: '',
  });
  expect(modes).toEqual([4, 0, 0]);
  expect(seen).toEqual([null, 0.75]);
});

it('counts the factory files saved before the first import as half of it', async () => {
  const states = [
    { state: 1, plan: [0, 0] }, // no step yet: the job of status is an earlier one
    { state: 1, plan: [1, 2] },
    { state: 1, plan: [2, 2] },
    { state: 0 },
  ] as const;
  const seen: (number | null)[] = [];
  await importQueuedFirmware(device('1.56', null, states).client, 'opxy-126', { onProgress: (f) => seen.push(f) });
  expect(seen).toEqual([null, null, 0.375, 0.875]);
});

it('stays queued on an older OP-XY, when refused, and when stopped', async () => {
  const old = device('1.53', null);
  expect(await importQueuedFirmware(old.client, 'opxy-126')).toEqual({ ready: false, queued: true, reason: '' });
  expect(old.modes).toEqual([]);
  expect(await importQueuedFirmware(device('1.54', 'state').client, 'opxy-126')).toEqual({
    ready: false,
    queued: true,
    reason: '',
  });
  const stopped = device('1.54', null, [{ state: 2, reason: 'Stopped: the next start imports it.' }]);
  expect(await importQueuedFirmware(stopped.client, 'opxy-126')).toEqual({
    ready: false,
    queued: true,
    reason: 'Stopped: the next start imports it.',
  });
});

it('is not queued once the file can never be imported, and names it if the OP-XY kept it', async () => {
  const reason = "The .tfw can't be used: it may be damaged.";
  const answer = async (file: string) => {
    const { client } = device('1.54', null, [{ state: 2, reason }], [file], 5); // crc
    return importQueuedFirmware(client, 'opxy-126');
  };
  expect(await answer('opxy-126.tfw.failed')).toEqual({ ready: false, queued: false, reason });
  expect(await answer('os.tfw')).toEqual({ ready: false, queued: false, reason, remove: 'os.tfw' });
});

it('a lost answer to the start: followed while it runs, started again only when it had not begun', async () => {
  const run = async (states: readonly { state: number }[], inbox?: readonly string[]) => {
    const { client, modes } = device('1.54', null, states, inbox, 0, 1);
    return [(await importQueuedFirmware(client, 'opxy-126')).ready, modes];
  };
  expect(await run([{ state: 1 }, { state: 1 }, { state: 0 }])).toEqual([true, [4, 0, 0, 0]]);
  expect(await run([{ state: 0 }, { state: 0 }], [])).toEqual([true, [4, 0, 0]]); // already imported
  expect(await run([{ state: 0 }, { state: 1 }, { state: 0 }])).toEqual([true, [4, 0, 4, 0, 0]]);
});
