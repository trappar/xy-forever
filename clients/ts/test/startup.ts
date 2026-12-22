// Opt-in clean-startup fixture: HELLO alone does not finish background recovery.
import * as v1 from '../src/v1.ts';

export async function waitStartupReady(
  probe: (remainingMs: number) => Promise<number>,
  timeoutMs = 5000,
  now = Date.now,
): Promise<void> {
  const deadline = now() + timeoutMs;
  for (;;) {
    const remaining = deadline - now();
    if (remaining <= 0) throw new Error('startup readiness: storage.space stayed busy until the deadline');
    const status = await probe(remaining);
    if (status === v1.STATUS.ok) return;
    if (status !== v1.STATUS.busy) throw new Error(`startup readiness: storage.space: ${v1.statusName(status)}`);
  }
}
