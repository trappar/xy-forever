// A file command answered `busy`: what the OP-XY is busy with, and a bounded wait while that is only its
// write window closing. `busy` is decided before a command runs (the device's busy rule), so sending it again is
// safe.
// job.status is answered while busy: `busy` itself while a package session holds the storage; a job that has not
// ended (phase below 8) is a content job; else (no job, or one that ended) B
// is still closing A's write window (a yaffs checkpoint: 0.3 s to about 17 s on the device), or an idle collection,
// which the command stops, yields.
import type { CallOptions, Client } from './client.ts';
import { XyfError, isXyfError } from './errors.ts';

/** What a `busy` answer meant, in the error's `fields.busy`: fileReason words it. */
type BusyCause = 'job' | 'session' | 'closing';

/** How long a closing write window is waited out, in all, and the first and longest pause between tries. */
const BUSY_WAIT = { totalMs: 30_000, firstMs: 50, longestMs: 1_000 } as const;

/** Asks job.status what a `busy` answer meant. An outdated OP-XY is not asked (it is sent only its update): its `busy`
 * is waited out as a closing write window, whatever it is. Before 1.48 too, `busy` to the update's commands is decided
 * before they run, and no job writes over the staged image. */
export async function busyCause(client: Client, options: CallOptions = {}): Promise<BusyCause> {
  if (client.info.outdated) return 'closing';
  try {
    const status = await client.call('job.status', { job: 0 }, { signal: options.signal });
    return status.phase < 8 ? 'job' : 'closing';
  } catch (error) {
    if (isXyfError(error, 'busy')) return 'session';
    if (isXyfError(error, 'not_found')) return 'closing';
    throw error;
  }
}

/**
 * Runs send; while it answers `busy` only because the write window is closing, waits (doubling pauses, BUSY_WAIT)
 * and sends again. Any other `busy` (a job, a package session), or one that outlasts the wait, is thrown with its
 * cause in `fields.busy`.
 */
export async function retryBusy<T>(client: Client, send: () => Promise<T>, options: CallOptions = {}): Promise<T> {
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  let waited = 0;
  for (let pause: number = BUSY_WAIT.firstMs; ; pause = Math.min(pause * 2, BUSY_WAIT.longestMs)) {
    try {
      return await send();
    } catch (error) {
      if (!isXyfError(error, 'busy') || error.status === null) throw error;
      const cause = await busyCause(client, options);
      if (cause !== 'closing' || waited + pause > BUSY_WAIT.totalMs) {
        throw new XyfError('busy', error.message, {
          command: error.command,
          status: error.status,
          fields: { ...error.fields, busy: cause },
          cause: error,
        });
      }
      await client.pause(pause, options.signal);
      waited += pause;
    }
  }
}

/** How long a job of the OP-XY's own may show no progress (job.status steps unchanged) before afterJob gives up. */
const JOB_STALL_MS = 90_000;

/**
 * Runs send; while it answers `busy` for a job (fields.busy 'job', from retryBusy: a job the OP-XY runs on its own,
 * such as reading a .tfw just sent to the inbox, then saving what it found), follows job.status until that job ends
 * and sends again. For reads that can wait for the device: a job with no progress for JOB_STALL_MS, or any other
 * `busy`, is thrown.
 */
async function afterJob<T>(client: Client, send: () => Promise<T>, options: CallOptions = {}): Promise<T> {
  for (;;) {
    try {
      return await send();
    } catch (error) {
      if (!isXyfError(error, 'busy') || error.fields?.['busy'] !== 'job') throw error;
      await jobEnd(client, error, options);
    }
  }
}

/** Follows job.status (the running job) until it ends; busy is thrown when it makes no progress for JOB_STALL_MS. */
async function jobEnd(client: Client, busy: XyfError, options: CallOptions): Promise<void> {
  let job = -1,
    steps = -1,
    still = 0; // paused since the job last moved on (Client.pause: device time on the simulator)
  for (let pause: number = BUSY_WAIT.firstMs; ; pause = Math.min(pause * 2, BUSY_WAIT.longestMs)) {
    const status = await client.call('job.status', { job: 0 }, { signal: options.signal });
    if (status.phase >= 8) return;
    if (status.job !== job || status.steps !== steps) {
      job = status.job;
      steps = status.steps;
      still = 0;
    } else if (still > JOB_STALL_MS) throw busy;
    await client.pause(pause, options.signal);
    still += pause;
  }
}

/** Runs send, with a closing write window (retryBusy) and, unless options.awaitJobs is false, a job of the OP-XY's own
 * (afterJob) waited out. */
export function whenFree<T>(client: Client, send: () => Promise<T>, options: CallOptions = {}): Promise<T> {
  const free = () => retryBusy(client, send, options);
  return options.awaitJobs === false ? free() : afterJob(client, free, options);
}

/** Runs send again every pollMs while it answers `busy`, whatever the cause, for up to readMs. */
export async function patient<T>(
  client: Client,
  { readMs, pollMs, signal }: { readMs: number; pollMs: number; signal?: AbortSignal | undefined },
  send: () => Promise<T>,
): Promise<T> {
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  for (let waited = 0; ; waited += pollMs) {
    try {
      return await send();
    } catch (error) {
      if (!isXyfError(error, 'busy') || waited >= readMs) throw error;
      await client.pause(pollMs, signal);
    }
  }
}
