import { LIBRARY_ROOT as LIBRARY, STATUS, STOCK_ID, isXyfError, jobStatus, protocol } from 'xy-forever';
import type { Client, RestoreChoice } from 'xy-forever';
import { orMissing } from 'xy-forever/app';
import { UNINSTALL_MS, barFraction, uninstallStage } from '@/lib/job-bar.ts';

interface UsbDevice {
  vendorId: number;
  productId: number;
  serialNumber?: string;
}
interface Usb {
  getDevices(): Promise<UsbDevice[]>;
}

/** A serial disconnect alone cannot distinguish a stock reboot from an unplugged cable. Stock OS
 * enumerates as 2367:8021. WebUSB can see it only when the owner has granted access to that identity. */
export async function stockVisible(serial: string, usb: Usb | undefined): Promise<boolean> {
  if (!serial || !usb?.getDevices) return false;
  const devices = await usb.getDevices().catch(() => []);
  return devices.some(
    (d) => d.vendorId === protocol.TRANSPORT.usbVendorId.value && d.productId === 0x8021 && d.serialNumber === serial,
  );
}

/** The copies an OP-XY that cannot preview its restore (before protocol 1.51) may restore, in its order: OS 1.2.1 from
 * upgrade/ (any os.ldr there counts: only its bytes say whether it is OS 1.2.1) or the library's OS 1.2.1 entry, then
 * the previous OS's entry, then the upgrade entry's. */
const STOCK_COPIES = ['/yaffs2/upgrade/firmware/blackfin/bin', `${LIBRARY}/${STOCK_ID}`];
const OTHER_ENTRIES = ['previous', 'upgrade'];

/** Whether folder holds an os.ldr (a missing folder: no). */
async function holdsOs(client: Client, folder: string): Promise<boolean> {
  const files = await orMissing(client.listDir(folder), []);
  return files.some((f) => f.kind === 'file' && f.name === 'os.ldr');
}

/** A library entry's name as the OP-XY's Firmware page shows it (its name and version, in full), else fallback. */
async function entryName(client: Client, id: string, fallback: string): Promise<string> {
  const { name, version } = await orMissing(client.libraryEntry(id), { name: '', version: '' });
  return name ? (version ? `${name} ${version}` : name) : fallback;
}

/**
 * The OS the uninstall will restore, named only when it is certain: the OP-XY restores the first of its copies whose
 * bytes check, which the page cannot know ahead when there is more than one kind. OS 1.2.1 when there is no other
 * OS's entry, the one other OS when there is no copy of OS 1.2.1; else null.
 */
async function restoredOs(client: Client): Promise<string | null> {
  try {
    let stock = false;
    for (const folder of STOCK_COPIES) stock ||= await holdsOs(client, folder);
    const others: string[] = [];
    for (const id of OTHER_ENTRIES) if (await holdsOs(client, `${LIBRARY}/${id}`)) others.push(id);
    if (stock && others.length === 0) return await entryName(client, STOCK_ID, 'OP-XY 1.2.1');
    if (!stock && others.length === 1) return await entryName(client, others[0]!, 'Previous OS');
    return null;
  } catch {
    return null; // unreadable: no name rather than a guess
  }
}

export const NOT_CHECKED =
  "The OS was written but did not check. Don't switch your OP-XY off or restart it. Choose Uninstall again.";

/** The page's own words for a failed uninstall's status code (job.status code; protocol statuses), with the OS it
 * restores when that is known; the OP-XY's own line (at most 31 characters over USB) only for a code not here. */
const FAILURES: Record<number, (os: string | null, detail: string) => string> = {
  [STATUS.sha]: () => 'An OS copy on your OP-XY did not verify',
  [STATUS.storage]: () => 'Your OP-XY could not read or write its storage',
  [STATUS.not_found]: () =>
    'A file needed to uninstall is missing. Choose Uninstall again to supply the original 1.2.1 .tfw, then restart',
  // the OP-XY's line has the amount: "Free 62.4 MiB for stock files"
  [STATUS.too_large]: (os, detail) =>
    `Not enough free space. ${/^Free \d/.test(detail) ? detail : `Free some space for ${os ?? 'the OS to restore'}`}, then choose Uninstall again`,
  [STATUS.image]: (os) => `${os ?? 'The OS to restore'} is not a valid OS image`,
  [STATUS.install]: (os) => (os ? `${os}: boot partition check failed` : 'Boot partition check failed'),
  [STATUS.link]: () => 'Your OP-XY lost the link to its storage',
  [STATUS.refused]: () => 'Files on your OP-XY are not as the uninstall expects',
};

/** An uninstall that ended after the OS was written did its work: only the clean-up or the last save failed. stage: the
 * last seen (uninstallStage; 10: removing XY Forever's files), for an OS whose name hides the end of the line. null: it
 * ended before. */
function writtenNote(os: string | null, stage: number, detail: string): string | null {
  if (stage < 10 && !detail.includes(' written;')) return null;
  const left = detail.includes(' written; close') ? 'may be' : 'are';
  return `${os ?? 'The OS'} is installed, but some XY Forever files ${left} left. Switch your OP-XY off and on to start it.`;
}

/** Whether its uninstall leaves the system drive as before XY Forever (protocol 1.57): the ones before keep the dev menu,
 * mods and logs. */
export const leavesNothing = (proto: string): boolean => Number(proto.split('.')[1]) >= 57;

/** A legacy menu has no verified preview. Never present a folder name as a checked restore target. all: leavesNothing. */
export function uninstallWarning(choice: RestoreChoice | null, all = true): string {
  let restore: string;
  if (!choice) {
    restore =
      'This version of XY Forever can’t preview the result. It tries OS 1.2.1, then a previous OS. Update XY Forever first to verify what it can restore.';
  } else if (choice.target !== 'stock') {
    const source = choice.target === 'previous' ? 'previous OS' : 'OS saved from the upgrade folder';
    const reason = choice.os ? 'OS 1.2.1 needs its factory files.' : 'Stock OS 1.2.1 is unavailable.';
    restore = `${reason} Your OP-XY will restore the ${source}, ${choice.label}. This won’t return it to stock.`;
  } else if (!choice.content) {
    restore = `Your OP-XY will restore ${choice.label} without a verified factory set. Edits may remain and missing files could stop uninstall.`;
  } else {
    restore = `Your OP-XY will restore ${choice.label} and its original factory files. Edits and extra files in the factory area will be lost.`;
  }
  const stock = all && choice?.target === 'stock';
  return [
    restore,
    'Back up anything you want to keep. Uninstall removes other firmware, parked workspaces, disabled sound packs, queued uploads and XY Forever settings.',
    ...(stock ? ['It also removes Open-XY’s mods and their settings, and the logs.'] : []),
    `Your projects and active sound packs stay. The developer menu ${
      stock && choice.content ? 'is switched off' : 'setting stays the same'
    }. Keep your OP-XY powered until it restarts.`,
  ].join('\n\n');
}

const changed = 'The restore check is no longer valid. Choose Uninstall again to check what your OP-XY can restore.';

const BLUETOOTH =
  'Uninstall needs Bluetooth 1.0.1. On your OP-XY, open Settings, then uninstall. It installs Bluetooth 1.0.1 first.';

/** Why it refused to start the job. Its check still holds: then not the check but the Bluetooth chip is why. */
async function refusedWhy(client: Client, choice: RestoreChoice): Promise<string> {
  for (let n = 0; n < 20; n++) {
    try {
      const now = await client.call('boot.restore_status', { mode: 0 });
      return now.checked === 1 && now.token === choice.token ? BLUETOOTH : changed;
    } catch (error) {
      if (!isXyfError(error, 'busy')) break;
      await client.pause(250);
    }
  }
  return changed;
}

/** Starts the OP-XY's job once, after confirmation. USB only carries its receipt and progress: step gets what the
 * OP-XY does now and how far (null: no measure). os: the OS it restored, when certain (restoredOs). */
export async function uninstallXyf(
  client: Client,
  step: (label: string, fraction: number | null) => void,
  choice: RestoreChoice | null,
): Promise<{ serial: string; completed: boolean; os: string | null }> {
  step('Starting uninstall on your OP-XY…', null);
  if (!choice && client.info.hello.answers(protocol.TYPE['boot.restore_status'])) throw new Error(changed);
  const os = choice?.label ?? (await restoredOs(client));
  const request = choice ? { confirm: 1, token: choice.token } : { confirm: 1 };
  const { job, serial } = await client.call('boot.uninstall_start', request).catch(async (error: unknown) => {
    if (choice && isXyfError(error, 'refused')) throw new Error(await refusedWhy(client, choice), { cause: error });
    if (isXyfError(error, 'disconnected', 'timeout'))
      throw new Error(
        'The browser lost contact before your OP-XY acknowledged the uninstall. Check its screen to see whether it started.',
        { cause: error },
      );
    throw error;
  });
  if (!job) throw new Error('The OP-XY did not return an uninstall job.');
  const unit = new TextDecoder().decode(serial).replace(/\0+$/, '');
  let stage = 0,
    bar = 0; // of the whole uninstall, never back
  for (;;) {
    // The stock writer can occupy B during a poll. A suspended tab can miss its final status before reboot.
    const status = await jobStatus(client, job, { timeoutMs: 900_000 }).catch((error: unknown) => {
      if (isXyfError(error, 'disconnected', 'timeout')) return null;
      throw error;
    });
    if (!status) {
      step('The OP-XY is handling the uninstall. Follow its screen while the browser waits for it to restart.', null);
      return { serial: unit, completed: false, os };
    }
    if (status.job !== job) throw new Error('The OP-XY returned progress for another job.');
    if (status.phase === 'done') {
      step(os ? `Waiting for your OP-XY to start ${os}…` : 'Waiting for your OP-XY to restart…', 1);
      return { serial: unit, completed: true, os };
    }
    if (status.final) {
      if (choice && status.code === STATUS.refused) throw new Error(changed);
      if (status.code === STATUS.uninstall_again) throw new Error(NOT_CHECKED);
      const written = writtenNote(os, stage, status.detail);
      if (written) throw new Error(written);
      const words = FAILURES[status.code]?.(os, status.detail) ?? (status.detail || status.error);
      throw new Error(`Uninstall ${status.phase}: ${words}.`);
    }
    stage = uninstallStage(stage, status.phase, status.detail);
    bar = Math.max(bar, barFraction(UNINSTALL_MS, stage, status.done, status.total));
    step(status.detail || 'Restoring your OS', bar);
    await client.pause(400);
  }
}

/** Prefer the stock identity of this unit. A browser without a grant can confirm the physical screen instead. */
export async function confirmStockBoot(serial: string, confirmScreen: () => Promise<boolean>): Promise<boolean> {
  const usb = (navigator as Navigator & { usb?: Usb }).usb;
  if (serial && usb?.getDevices) {
    for (let n = 0; n < 20; n++) {
      if (await stockVisible(serial, usb)) return true;
      await new Promise((resolve) => setTimeout(resolve, 500));
    }
  }
  return confirmScreen();
}
