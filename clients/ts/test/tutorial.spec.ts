// src/tutorial.ts against a fake client: the reply in the page's words, the requests, an XY Forever without it.
import { expect, test, vi } from 'vitest';
import type { Client } from '../src/client.ts';
import { TUTORIAL_STEP, beginTutorial, endTutorial, followTutorial, tutorialSupported } from '../src/tutorial.ts';
import * as v1 from '../src/v1.ts';

const IDLE = {
  version: 2,
  state: 0,
  step: 0,
  page: 0,
  line: 0,
  chosen: 0,
  seen: 0,
  control: 0,
  worked: 0,
  uses: 0,
  opened: 0,
};
function fake(reply: Partial<typeof IDLE> = {}, proto: string = v1.VERSION, cmds = 1n << 0x53n) {
  const hello = v1.parseHello(`XYF1;proto=${proto};cmds=${cmds.toString(16).padStart(32, '0')}`);
  const call = vi.fn(async () => ({ ...IDLE, ...reply }));
  return { call, client: { info: { hello, proto }, call } as unknown as Client };
}

test('what the OP-XY says, in words', async () => {
  const told = (reply: Partial<typeof IDLE>) => followTutorial(fake(reply).client);
  expect(await told({})).toEqual({
    state: 'none',
    step: 0,
    page: 'waiting',
    line: null,
    openXy: false,
    tapeLoop: false,
    changes: [],
    seen: [],
    control: null,
    uses: 0,
    opened: 0,
  });
  expect(
    await told({ state: 1, step: 1, page: 1, line: 4, seen: 0b11011, control: 1, worked: 1, uses: 7 }),
  ).toMatchObject({
    state: 'open',
    page: 'home',
    line: 'device',
    seen: ['firmware', 'sound packs', 'settings', 'device'],
    control: { kind: 'turn', number: 1, worked: true },
    uses: 7,
  });
  const changes = [0, 1, 2, 3].map(async (chosen) => (await told({ page: 4, chosen })).changes);
  expect(await Promise.all(changes)).toEqual([[], ['Open-XY'], [], ['Open-XY', 'Tape Loop']]);
  const lines = [0, 1, 3].map(async (chosen) => (await told({ page: 4, chosen, line: chosen && 0 })).line);
  expect(await Promise.all(lines)).toEqual([null, 'Open-XY', 'Open-XY']);
  expect((await told({ page: 4, chosen: 3, line: 1 })).line).toBe('Tape Loop');
  const controls = [4, 5, 9, 12, 13, 14, 15].map(async (control) => (await told({ control })).control);
  expect((await Promise.all(controls)).map((c) => c && `${c.kind} ${c.number}`)).toEqual([
    'turn 4',
    'push 1',
    'button 1',
    'button 4',
    'play 1',
    'stop 1',
    null,
  ]);
});

test('a step begun, and the end', async () => {
  const { call, client } = fake();
  await beginTutorial(client, TUTORIAL_STEP.turnMod, { timeoutMs: 9 });
  await endTutorial(client);
  expect(call.mock.calls).toEqual([
    ['menu.tutorial', { version: 2, action: 2, step: 5 }, { timeoutMs: 9, beside: true }],
    ['menu.tutorial', { version: 2, action: 1, step: 0 }, { beside: true }],
  ]);
});

test('an XY Forever without it, or with one that no page can follow, has to be updated', () => {
  expect(tutorialSupported(fake().client)).toBe(true);
  expect(tutorialSupported(fake({}, '1.61').client)).toBe(false);
  expect(tutorialSupported(fake({}, v1.VERSION, 0n).client)).toBe(false);
});
