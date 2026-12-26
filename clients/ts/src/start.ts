// Starting the startup firmware from the menu, followed until the OP-XY leaves it (menu.continue, then menu.converge
// mode 0: docs/protocol).
import type { CallOptions, Client } from './client.ts';
import { sequenceReport } from './config.ts';
import { isXyfError } from './errors.ts';
import { jobStatus } from './library.ts';

/** How long the menu may take to close once nothing is left to do before the start. */
const CLOSE_MS = 10_000;
const POLL_MS = 250;

/**
 * Starts the startup firmware (setStartup), as m4 in the menu does, and resolves once the OP-XY has left the menu: the
 * link is closed, and only a power-on holding PLAY brings XY Forever back. What is saved for the next start is done first
 * (the firmware's content put in place). Throws, still connected, when that stops, with the OP-XY's reason. Ask first.
 * onProgress: 0 to 1 of that work, null while unknown.
 */
export async function startFirmware(
  client: Client,
  options: CallOptions & { onProgress?: ((fraction: number | null) => void) | undefined } = {},
): Promise<void> {
  const { onProgress, ...call } = options;
  onProgress?.(null);
  await client.continueBoot(call);
  for (let idle = 0; client.connected && idle < CLOSE_MS; idle += POLL_MS) {
    try {
      const { state, reason } = await sequenceReport(client, call);
      if (state === 'stopped') throw new Error(reason || 'The OP-XY stayed in its menu.');
      if (state === 'booting') break;
      if (state === 'running') {
        idle = 0;
        const { done, total, planStep, planSteps } = await jobStatus(client, 0, call);
        onProgress?.(total && planStep ? (planStep - 1 + done / total) / planSteps : null);
      }
    } catch (error) {
      if (isXyfError(error, 'disconnected', 'booting')) break;
      if (!isXyfError(error, 'busy', 'not_found')) throw error; // between two steps
    }
    await client.pause(POLL_MS, call.signal);
  }
  if (!(await client.link.waitClosed(CLOSE_MS))) await client.close();
}
