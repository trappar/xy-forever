// src/tutorial.ts against a fake client: the states in words, ending it, an XY Forever without the command.
import { expect, test, vi } from 'vitest';
import type { Client } from '../src/client.ts';
import { endTutorial, tutorialState, tutorialSupported } from '../src/tutorial.ts';
import * as v1 from '../src/v1.ts';

function fake(state: number, cmds = 1n << BigInt(v1.TYPE['menu.tutorial'])) {
  const hello = v1.parseHello(`XYF1;proto=${v1.VERSION};cmds=${cmds.toString(16).padStart(32, '0')}`);
  const call = vi.fn(async () => ({ version: 1, state }));
  return { call, client: { info: { hello }, call } as unknown as Client };
}

test('how far it is, and its end', async () => {
  const states = [0, 1, 2, 3, 9].map((state) => tutorialState(fake(state).client));
  expect(await Promise.all(states)).toEqual(['none', 'offered', 'running', 'last page', 'none']);
  const { call, client } = fake(0);
  await endTutorial(client);
  expect(call).toHaveBeenCalledExactlyOnceWith('menu.tutorial', { version: 1, action: 1 }, undefined);
});

test('an XY Forever from before it does not answer', () => {
  expect(tutorialSupported(fake(0).client)).toBe(true);
  expect(tutorialSupported(fake(0, 0n).client)).toBe(false);
});
