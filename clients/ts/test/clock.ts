// Fake time for the Web Serial specs (chooser and buffer.spec.ts): a wait that is meant to run out (a silent port's
// probe, a reply that never comes) costs no real time. Only setTimeout and Date are fake; the simulator, the relay
// and the streams run in real time. A spec runs fake time forward only while it knows no real reply is on its way
// (a request timer firing early would resend or fail what the simulator was about to answer).
import { vi } from 'vitest';

export function fakeTime(): void {
  vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout', 'Date'] });
}

/** Observe failures immediately. Only a known silent probe or dropped reply lets us advance the clock:
 * unrelated timers can already be pending while getPorts() waits for real loopback I/O. */
export async function advanceWhile<T>(work: Promise<T>, ready: () => boolean | Promise<boolean>): Promise<T> {
  let settled = false;
  work.then(
    () => (settled = true),
    () => (settled = true),
  );
  while (!settled && vi.isFakeTimers()) {
    // Let streams and promise continuations finish before checking which port owns the wait.
    await new Promise((ok) => setImmediate(ok));
    if (!settled && vi.getTimerCount() > 0 && (await ready())) vi.advanceTimersToNextTimer();
  }
  return work;
}
