// The menu's tutorial as the install page follows it (menu.tutorial): offered once the first setup ended, on the OP-XY.
import type { CallOptions, Client } from './client.ts';
import * as v1 from './v1.ts';

const STATES = ['none', 'offered', 'running', 'last page'] as const;
/** How far the tutorial is; none: it was ended, skipped or never offered. */
export type TutorialState = (typeof STATES)[number];

/** Whether the OP-XY's XY Forever answers menu.tutorial. */
export const tutorialSupported = (client: Client): boolean => client.info.hello.answers(v1.TYPE['menu.tutorial']);

/** How far it is now. Asked about once a second, its last page sends the owner back to the computer. */
export async function tutorialState(client: Client, options?: CallOptions): Promise<TutorialState> {
  const { state } = await client.call('menu.tutorial', { version: 1, action: 0 }, options);
  return STATES[state] ?? 'none';
}

/** Ends it on the OP-XY, as STOP there does. Without one: nothing happens. */
export async function endTutorial(client: Client, options?: CallOptions): Promise<void> {
  await client.call('menu.tutorial', { version: 1, action: 1 }, options);
}
