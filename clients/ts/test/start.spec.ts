// startFirmware (src/start.ts): what the OP-XY's answers mean. A start on the simulator: open-xy-page.spec.ts.
import { expect, test } from 'vitest';
import type { Client } from '../src/client.ts';
import { XyfError } from '../src/errors.ts';
import { startFirmware } from '../src/start.ts';

type Answer = { state: number; reason?: string } | XyfError;

/** An OP-XY that reports these states in turn, its job half done; closes: the menu closes by itself. */
function device(answers: Answer[], closes = true) {
  const client = {
    connected: true,
    closed: 0,
    continueBoot: async () => {},
    pause: async () => {},
    call: async (name: string) => {
      if (name === 'job.status')
        return { phase: 4, done: 1, total: 2, plan_step: 2, plan_steps: 2, detail: new Uint8Array(32) };
      const next = answers.shift()!;
      if (next instanceof XyfError) throw next;
      return { reason: '', job: 0, ...next };
    },
    link: { waitClosed: async () => closes },
    close: async () => void client.closed++,
  };
  return client;
}
const start = (client: ReturnType<typeof device>, onProgress?: (fraction: number | null) => void) =>
  startFirmware(client as unknown as Client, { onProgress });

test('followed through its work until the menu closes; a link that stays open is closed', async () => {
  const seen: (number | null)[] = [];
  const answers = () => [new XyfError('busy', ''), { state: 1 }, { state: 3 }];
  const client = device(answers());
  await start(client, (fraction) => seen.push(fraction));
  expect(seen).toEqual([null, 0.75]);
  expect(client.closed).toBe(0);
  const stuck = device(answers(), false);
  await start(stuck);
  expect(stuck.closed).toBe(1);
  await start(device([{ state: 1 }, new XyfError('disconnected', '')]));
});

test('staying in the menu is an error with its reason, and so is any other failure', async () => {
  const stopped = device([{ state: 1 }, { state: 2, reason: 'Not enough space' }]);
  await expect(start(stopped)).rejects.toThrow('Not enough space');
  expect(stopped.closed).toBe(0);
  await expect(start(device([new XyfError('declined', 'no')]))).rejects.toMatchObject({ code: 'declined' });
});
