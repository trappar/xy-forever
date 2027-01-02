// OP-XY 1.2.6 beside an install (../pages/install.tsx shows it): the owner downloads its .tfw from teenage engineering
// and gives it to the page while XY Forever sets itself up. Once the setup is over the checklist has it sent and unpacked, with the
// Firmware page's code, at the menu (protocol 1.54). The startup firmware stays as it is. The file is kept in this page
// only: after a reload it is asked for again, unless the OP-XY has it already.
import { LIBRARY_ROOT, addFirmwareTfw, firmwareTfw, importQueuedFirmware, isXyfError, libraryBases } from 'xy-forever';
import type { CallOptions, Client, FileSender } from 'xy-forever';
import { speaks } from '@/install/release.ts';
import { NO_ANSWER, errorText } from '@/link/device.ts';

/** The file itself: teenage engineering's download page tells how to install it with TE Boot. */
export const NEWER_TFW = 'https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_6.tfw';
const ID = 'opxy-126',
  NAME = 'OP-XY 1.2.6';
/** Enough of a .tfw to name it (firmwareTfw). */
const HEAD_BYTES = 512;
/** The share of the bar for sending: unpacking takes most of the time. */
const SENDING = 0.1;

export interface NewerOs {
  /** ask: for the file; ready: added as soon as the setup is over; failed: reason says why, the owner tries again or
   * skips it. */
  readonly state: 'ask' | 'ready' | 'adding' | 'failed';
  /** adding: 0-1, null until known. */
  readonly fraction: number | null;
  /** ask: what is wrong with the file chosen, if any. */
  readonly reason: string;
}

/** changed: after every change. over: it was before a reload. */
export function newerOs(changed: () => void, sender: () => Promise<FileSender | undefined>, over: boolean) {
  // unknown: no OP-XY asked yet (never taken for over); over: added, there already, skipped, or an XY Forever that
  // can't import it
  let state: NewerOs['state'] | 'unknown' | 'over' = over ? 'over' : 'unknown';
  let file: File | null = null;
  /** Its .tfw is in the OP-XY's inbox: only the import is left. */
  let queued = false;
  let fraction: number | null = null;
  let reason = '';
  const to = (next: typeof state, why = ''): void => {
    if (next !== 'adding') fraction = null;
    if (next === state && why === reason) return;
    state = next;
    reason = why;
    changed();
  };
  const waits = (): void => to(file || queued ? 'ready' : 'ask');
  /** The library is read, and it is not there. What the owner did during the read stands: skipped it, or chose a wrong
   * file, whose reason shows. */
  const known = (): void => {
    if (state === 'unknown' || state === 'ready' || (state === 'ask' && queued)) waits();
  };
  const moved = (now: number | null): void => {
    if (now === null || now <= (fraction ?? 0)) return; // it never goes back
    fraction = now;
    changed();
  };

  /** Reads the library: true once it has it. */
  async function there(client: Client, options: CallOptions): Promise<boolean> {
    const entry = (await libraryBases(client, options)).find((e) => e.id === ID);
    queued = !!entry?.pending;
    return !!entry && !entry.pending;
  }

  async function sendAndUnpack(client: Client, signal: AbortSignal): Promise<void> {
    if (await there(client, { signal })) return to('over');
    if (!queued) {
      if (!file) return to('ask');
      const data = await file.arrayBuffer().catch(() => null);
      if (!data) {
        const { name } = file;
        file = null;
        return to('failed', `Your browser can’t read ${name} any more.`);
      }
      const { outcome } = await addFirmwareTfw(client, new Uint8Array(data), {
        signal,
        sender: await sender(),
        onProgress: (done, total) => moved(total ? (SENDING * done) / total : null),
      });
      if (outcome === 'installed' || outcome === 'repair') return to('over');
      queued = true;
    }
    const result = await importQueuedFirmware(client, ID, {
      signal,
      onProgress: (part) => moved(part === null ? null : SENDING + (1 - SENDING) * part),
    });
    // refused without a reason: the import ran before this page asked (a reload), or the next start does it
    if (result.ready || (!result.reason && (await there(client, { signal })))) return to('over');
    if (!result.queued) {
      queued = false;
      file = null; // it can't be unpacked: another one
    }
    to('failed', result.reason || 'Your OP-XY adds it the next time it starts.');
  }

  return {
    view: (): NewerOs | null => (state === 'unknown' || state === 'over' ? null : { state, fraction, reason }),
    /** Neither added, there already nor skipped, as far as known. */
    open: (): boolean => state !== 'over',
    is: (which: NewerOs['state'] | 'over'): boolean => state === which,
    /** Being added, or maybe so: after a reload, until the OP-XY has said what it has (busy while it unpacks). */
    adds: (): boolean => state === 'adding' || state === 'ready' || state === 'unknown',
    /** Whether the OP-XY takes it, and has it already. setsUp: its setup runs, so one look that waits for nothing. True
     * once that is certain: false during the setup, and while a job keeps the library from being read (ask again). */
    async check(client: Client, setsUp: boolean): Promise<boolean> {
      if (state !== 'over' && !speaks(client.info.proto, 54)) to('over');
      if (state === 'over') return true;
      if (!setsUp) {
        try {
          if (await there(client, { awaitJobs: false })) to('over');
          else known();
          return true;
        } catch (error) {
          if (isXyfError(error, 'busy')) return false;
          throw error;
        }
      }
      if (state !== 'unknown') return false;
      try {
        await client.call('file.read', { path: `${LIBRARY_ROOT}/${ID}/os.ldr`, offset: 0, length: 1 });
        to('over');
      } catch (error) {
        if (!isXyfError(error)) throw error;
        if (isXyfError(error, 'not_found', 'busy')) to('ask');
      }
      return false;
    },
    async choose(chosen: File): Promise<void> {
      if (state !== 'ask') return;
      const refuse = (why: string): void => to('ask', `${why}. Choose the ${NAME} file.`);
      const head = await chosen
        .slice(0, HEAD_BYTES)
        .arrayBuffer()
        .catch(() => null); // a dropped folder
      if (!head) return refuse(`Your browser can’t read ${chosen.name}`);
      const entry = firmwareTfw(new Uint8Array(head));
      if (entry?.id !== ID) return refuse(`${chosen.name} ${entry ? `is ${entry.name}` : 'isn’t OP-XY firmware'}`);
      // a drop is not limited to .tfw files, as the file chooser is: a download under way (.crdownload) has the right head
      if (!/\.tfw$/i.test(chosen.name)) return refuse(`${chosen.name} isn’t a .tfw file`);
      file = chosen;
      to('ready');
    },
    /** Sends and unpacks it; ends when it is over, or stopped with a reason. signal: the page was left. */
    async add(client: Client, signal: AbortSignal): Promise<void> {
      to('adding');
      try {
        await sendAndUnpack(client, signal);
      } catch (error) {
        if (signal.aborted) return waits();
        to('failed', client.connected ? errorText(error) : 'Your OP-XY disconnected.');
      }
    },
    /** Again after a failure; while asking, without what was wrong with the last file. */
    retry: (): void => void ((state === 'failed' || state === 'ask') && waits()),
    /** The OP-XY gives no answer: its file is asked for, or not added. check corrects that once it is back. */
    gone: (): void => {
      if (state === 'unknown') to('ask');
      else if (state === 'ready') to('failed', NO_ANSWER);
    },
    skip: (): void => {
      file = null;
      to('over');
    },
    reset: (): void => {
      file = null;
      queued = false;
      to('unknown');
    },
  };
}
