// Install from the web app, after Track 5: XY Forever sets itself up at its first start, on the OP-XY. That first
// start opens the XY Forever menu and runs the setup there, in steps job.status reports (plan_step of
// plan_steps, plan_label): with no stock entry in its library it adopts the device's own
// /yaffs2/upgrade/firmware/blackfin/bin/os.ldr (hashed on the device, against the stock 1.2.1 SHA-256), copies it into
// library entry opxy-121 and saves it as the base and the default, asking nothing; the menu stays
// (docs/storage/onboarding.md). An earlier XY Forever adopted it the same way, then booted it (target/menu/usb_menu_adopt.cpp;
// docs/storage/jobs.md). It also adds the OS the install page kept (/yaffs2/previous-os.ldr) as library entry
// `previous`, with the content as found, and makes it the default; a stock os.ldr that is missing or not 1.2.1 means no
// OS 1.2.1 entry, not a stop. Nothing in the OS content is removed; xy-forever/found.json says whether OS 1.2.1's
// content as found differs from official. The page sends and reads no stock bytes: it only reads where that setup stands, over Web
// Serial, then hands the owner to the app.
import {
  JOB_ERRORS,
  LIBRARY_ROOT,
  STATUS,
  STOCK_ID,
  XYF_ROOT,
  isXyfError,
  jobStatus,
  parseRecord,
  recoverySupported,
  sequenceReport,
} from 'xy-forever';
import type { Client } from 'xy-forever';
import { FOUND_SCHEMA } from 'xy-forever/app';
import { STOCK_121 } from '@/install/checks.ts';
import type { Verdict } from '@/install/checks.ts';
import { InstallStop } from '@/install/installer.ts';
import type { ReleasePin } from '@/install/release.ts';

export const ENTRY = STOCK_ID;
/** job.status detail of the adoption while it runs or after it failed ('opxy-121' once done). */
export const ADOPT_DETAIL = `adopt ${ENTRY}`;
/** The previous OS's library entry, and its adoption's job.status detail. */
export const PREVIOUS = 'previous';
export const PREVIOUS_DETAIL = `adopt ${PREVIOUS}`;
/** What the first start found ("differs": whether OS 1.2.1's content differs from official). */
export const FOUND_FILE = `${XYF_ROOT}/found.json`;
/** How far the setup got (the device's converge.hpp setup_path). */
export const SETUP_FILE = `${XYF_ROOT}/onboarding.json`;
export const SETUP_SCHEMA = 'xy-forever.onboarding';

/** Where XY Forever's own setup stands. firstStart: what the first start kept and found, in words. */
export type Setup =
  | { readonly kind: 'installed'; readonly firstStart: string | null }
  | { readonly kind: 'adopting'; readonly done: number; readonly total: number }
  /** The first start's setup in the menu: its step of steps (job.status plan_step, plan_steps, plan_label), and
   * the adoption's bytes while it copies (done of total; 0 of 0 otherwise). */
  | {
      readonly kind: 'onboarding';
      readonly step: number;
      readonly steps: number;
      readonly label: string;
      readonly done: number;
      readonly total: number;
    }
  | { readonly kind: 'refused'; readonly verdict: Verdict }
  /** other: the image running is not this page's release (an older one never sets itself up). */
  | { readonly kind: 'waiting'; readonly other: boolean };

/**
 * An adoption that ends this way is no stop: no stock os.ldr, or not OS 1.2.1 (no OS 1.2.1 entry); no OS kept,
 * or stock 1.2.1 or an XY Forever kept (the device's e_info, 9: no previous entry). The setup goes on.
 */
function expected(detail: string, error: string): boolean {
  if (detail === ADOPT_DETAIL) return error === 'open' || error === 'sha256';
  return detail === PREVIOUS_DETAIL && (error === 'open' || error === JOB_ERRORS[9]);
}

/** No OS 1.2.1 in upgrade/ and no other OS kept: the setup stops (the device's words). */
const NO_OS: Verdict = {
  kind: 'reinstall',
  title: 'No OS found',
  detail:
    'Your OP-XY says: "No OS found: put OP-XY 1.2.1 in upgrade/, then start again." Its upgrade/firmware/blackfin/bin/os.ldr ' +
    "is missing or not teenage engineering's OS 1.2.1, and no other OS was kept. Reinstall OS 1.2.1 with its own updater " +
    '(te-boot\'s "1. upload firmware"), then start again here. Use exactly this 1.2.1 file, not the newest update on ' +
    "teenage engineering's site: 1.2.5 cannot be undone.",
};

/**
 * The device's refusal (job.status error and code) as the page shows it, with the words its menu shows. Removing the
 * entry is advised only when the device says it is incomplete (rename with code state: an entry its library lists).
 */
function adoptVerdict(error: string, code: number, entry: string): Verdict {
  const what = entry === ENTRY ? 'OS 1.2.1' : 'Your previous OS';
  if (error === 'list') {
    return {
      kind: 'refuse',
      title: 'The library could not be read',
      detail:
        'Your OP-XY says: "Failed: the library could not be read." Nothing was changed. Switch it off and on to try again; if it fails again, report it on GitHub.',
    };
  }
  if (error === 'rename' && code === STATUS.state) {
    return {
      kind: 'refuse',
      title: `Library entry ${entry} is incomplete`,
      detail: `Your OP-XY says: "Failed: library entry ${entry} is incomplete: remove it." Remove ${LIBRARY_ROOT}/${entry} (the Files page), then switch your OP-XY off and on.`,
    };
  }
  return {
    kind: 'refuse',
    title: `${what} could not be added to the library`,
    detail: `Your OP-XY could not add ${entry === ENTRY ? what : 'your previous OS'} to its library (${error}). Switch it off and on to try again; if it fails again, report it on GitHub.`,
  };
}

/** The setup ended without its record "done" (menu.converge's reason): the next start runs it again. */
const stoppedVerdict = (reason: string): Verdict => ({
  kind: 'refuse',
  title: 'The setup stopped',
  detail: `Your OP-XY says: "${reason}" Switch it off and on to try again; if it fails again, report it on GitHub.`,
});

/** The setup's own record: 'running' from its first write, 'done' once it ended, null before it began. */
async function setupRecord(client: Client): Promise<unknown> {
  try {
    return parseRecord(await client.readFile(SETUP_FILE), SETUP_SCHEMA)?.['state'];
  } catch (error) {
    if (isXyfError(error, 'not_found')) return null;
    throw error;
  }
}

/** found.json in words, or null when OS 1.2.1's content is official (or nothing was found). */
export function foundWords(data: Uint8Array): string | null {
  if (parseRecord(data, FOUND_SCHEMA)?.['differs'] !== true) return null;
  return "OS 1.2.1's content differs from official: OS 1.2.1 keeps it as found.";
}

/** A library entry's manifest fields, or null when it is not there. */
async function entryInfo(client: Client, id: string): Promise<Record<string, string> | null> {
  try {
    return await client.libraryEntry(id);
  } catch (error) {
    if (isXyfError(error, 'not_found')) return null;
    throw error;
  }
}

/** What the first start kept (the previous OS, the default) and found (FOUND_FILE), in words. */
async function firstStart(client: Client): Promise<string> {
  const previous = (await entryInfo(client, PREVIOUS))?.['name'];
  const stock = (await entryInfo(client, ENTRY)) !== null;
  let found: string | null = null;
  try {
    found = foundWords(await client.readFile(FOUND_FILE));
  } catch (error) {
    if (!isXyfError(error, 'not_found')) throw error;
  }
  const boots = !previous
    ? "Your OP-XY's OS 1.2.1 is the firmware it starts."
    : stock
      ? `Your previous OS, ${previous}, is kept as the startup firmware; OS 1.2.1 is one pick away on the Firmware page.`
      : `Your previous OS, ${previous}, is kept as the startup firmware (no OS 1.2.1 in upgrade/).`;
  return found ? `${boots} ${found}` : boots;
}

/** Whether the library has no opxy-121 entry (false while a job holds the storage). */
async function stockMissing(client: Client): Promise<boolean> {
  try {
    return (await entryInfo(client, ENTRY)) === null;
  } catch (error) {
    if (isXyfError(error, 'busy')) return false;
    throw error;
  }
}

/** InstallStop when entry opxy-121 holds other firmware. `busy` (the setup runs) is thrown. */
async function checkEntry(client: Client): Promise<void> {
  const info = await entryInfo(client, ENTRY);
  if (info && info['sha256'] !== STOCK_121.sha256) {
    throw new InstallStop({
      kind: 'refuse',
      title: `Library entry ${ENTRY} is not the stock OS 1.2.1`,
      detail: `Your OP-XY already has a library entry named ${ENTRY} holding other firmware. Nothing was changed.`,
    });
  }
}

/** Whether the default names a library entry (the stock one, the previous OS, or another firmware). */
async function defaultListed(client: Client): Promise<boolean> {
  const id = (await client.readState())?.default;
  if (!id) return false;
  if (id === ENTRY) return true;
  try {
    await client.libraryEntry(id);
    return true;
  } catch (error) {
    if (isXyfError(error, 'not_found')) return false;
    throw error;
  }
}

/**
 * Where the setup stands on an OP-XY running XY Forever. Reads only. installed: the setup's record says done (an XY
 * Forever with stock recovery, whatever the library holds), or the default names a library entry (OS 1.2.1, the
 * previous OS, or one with mods; any XY Forever) and no setup step runs. onboarding: the first start's setup
 * runs in the menu. adopting: the device's setup job runs (file
 * reads answer busy meanwhile). refused: it stopped, with the device's reason. waiting: the setup has not started
 * (yet). InstallStop: an opxy-121 entry holding other firmware.
 */
export async function installState(client: Client, release: ReleasePin): Promise<Setup> {
  const job = await jobStatus(client).catch((error: unknown) => {
    if (isXyfError(error, 'not_found')) return null;
    throw error;
  });
  if (
    (job?.detail === ADOPT_DETAIL || job?.detail === PREVIOUS_DETAIL) &&
    job.phase === 'failed' &&
    !expected(job.detail, job.error)
  )
    return { kind: 'refused', verdict: adoptVerdict(job.error, job.code, job.detail.slice('adopt '.length)) };
  // Older menus stopped if they could not find any OS.
  if (
    !recoverySupported(client) &&
    job?.detail === PREVIOUS_DETAIL &&
    job.phase === 'failed' &&
    (await stockMissing(client))
  )
    return { kind: 'refused', verdict: NO_OS };
  if (job && job.planSteps > 0) {
    const copying = (job.detail === ADOPT_DETAIL || job.detail === PREVIOUS_DETAIL) && !job.final;
    return {
      kind: 'onboarding',
      step: job.planStep,
      steps: job.planSteps,
      label: job.planLabel,
      done: copying ? job.done : 0,
      total: copying ? job.total : 0,
    };
  }
  // an older XY Forever, before the setup in the menu: the adoption, then it boots the OS
  if (job?.detail === ADOPT_DETAIL && !job.final) return { kind: 'adopting', done: job.done, total: job.total };
  try {
    if (recoverySupported(client)) {
      const setup = await setupRecord(client);
      // This menu runs without any startup OS: once the setup ended, the owner can reach Device and Firmware.
      if (setup === 'done')
        return { kind: 'installed', firstStart: (await defaultListed(client)) ? await firstStart(client) : null };
      if (setup === 'running') {
        const { state, reason } = await sequenceReport(client);
        if (state === 'stopped') return { kind: 'refused', verdict: stoppedVerdict(reason) };
        return state === 'running' ? { kind: 'adopting', done: 0, total: 0 } : { kind: 'waiting', other: false };
      }
    }
    await checkEntry(client);
    if (await defaultListed(client)) return { kind: 'installed', firstStart: await firstStart(client) };
  } catch (error) {
    if (isXyfError(error, 'busy')) return { kind: 'adopting', done: 0, total: 0 };
    throw error;
  }
  return { kind: 'waiting', other: client.info.image !== release.image };
}

/** A setup that never starts under another image: that XY Forever predates it. */
export function otherImage(image: string | null, release: ReleasePin): Verdict {
  return {
    kind: 'refuse',
    title: 'Another XY Forever is running',
    detail: `Your OP-XY runs XY Forever image ${image ?? 'unknown'}, not ${release.image} from this page, and its library has no default. Go back to the dev menu step, copy and write this page's XY Forever (Track 5), then switch your OP-XY off and on.`,
  };
}
