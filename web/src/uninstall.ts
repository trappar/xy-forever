import { LIBRARY_ROOT as LIBRARY, STATUS, STOCK_ID, TYPE, isXyfError, jobStatus, protocol } from 'xy-forever';
import type { Client, DeviceInfo } from 'xy-forever';

export const UNINSTALL_PROTOCOL = '1.38';

export function uninstallAvailable(info: DeviceInfo): boolean {
  return (
    info.serial &&
    !info.hello.preV1 &&
    info.hello.answers(TYPE['boot.uninstall_start']) &&
    info.hello.answers(TYPE['job.status'])
  );
}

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

/** #417: the copies the OP-XY may restore, in its order (target/usb_service_adopt.ipp check_sources): OS 1.2.1 from
 * upgrade/ (any os.ldr there counts: only its bytes say whether it is OS 1.2.1) or the library's OS 1.2.1 entry, then
 * the previous OS's entry, then the upgrade entry's. */
const STOCK_COPIES = ['/yaffs2/upgrade/firmware/blackfin/bin', `${LIBRARY}/${STOCK_ID}`];
const OTHER_ENTRIES = ['previous', 'upgrade'];

/** Whether folder holds an os.ldr (a missing folder: no). */
async function holdsOs(client: Client, folder: string): Promise<boolean> {
  try {
    return (await client.listDir(folder)).some((f) => f.kind === 'file' && f.name === 'os.ldr');
  } catch (error) {
    if (isXyfError(error, 'not_found')) return false;
    throw error;
  }
}

/** A library entry's name as the OP-XY's Firmware page shows it (its name and version, in full), else fallback. */
async function entryName(client: Client, id: string, fallback: string): Promise<string> {
  try {
    const { name, version } = await client.libraryEntry(id);
    return name ? (version ? `${name} ${version}` : name) : fallback;
  } catch (error) {
    if (isXyfError(error, 'not_found')) return fallback;
    throw error;
  }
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

/** The page's own words for a failed uninstall's status code (job.status code; protocol statuses), with the OS it
 * restores when that is known; the OP-XY's own line (at most 31 characters over USB) only for a code not here. */
const FAILURES: Record<number, (os: string | null) => string> = {
  [STATUS.sha]: () => 'An OS copy on your OP-XY did not verify',
  [STATUS.storage]: () => 'Your OP-XY could not read or write its storage',
  [STATUS.not_found]: () => 'A file the uninstall needs is missing on your OP-XY',
  [STATUS.too_large]: (os) => `${os ?? 'The OS to restore'} is too large to restore`,
  [STATUS.image]: (os) => `${os ?? 'The OS to restore'} is not a valid OS image`,
  [STATUS.install]: (os) => (os ? `${os}: boot partition check failed` : 'Boot partition check failed'),
  [STATUS.link]: () => 'Your OP-XY lost the link to its storage',
  [STATUS.refused]: () => 'Files on your OP-XY are not as the uninstall expects',
};

/** Starts the OP-XY's job once, after confirmation. USB only carries its receipt and progress: step gets what the
 * OP-XY does now and how far (#369's bar: null, no measure). os: the OS it restored, when certain (restoredOs). */
export async function uninstallXyf(
  client: Client,
  step: (label: string, fraction: number | null) => void,
): Promise<{ serial: string; completed: boolean; os: string | null }> {
  if (!uninstallAvailable(client.info)) throw new Error('Update XY Forever to use on-device uninstall.');
  step('Starting uninstall on your OP-XY…', null);
  const os = await restoredOs(client);
  const { job, serial } = await client.call('boot.uninstall_start', { confirm: 1 }).catch((error: unknown) => {
    if (isXyfError(error, 'disconnected', 'timeout'))
      throw new Error(
        'The browser lost contact before your OP-XY acknowledged the uninstall. Check its screen to see whether it started.',
        { cause: error },
      );
    throw error;
  });
  if (!job) throw new Error('The OP-XY did not return an uninstall job.');
  const unit = new TextDecoder().decode(serial).replace(/\0+$/, '');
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
      step(os ? `Waiting for your OP-XY to start ${os}…` : 'Waiting for your OP-XY to restart…', null);
      return { serial: unit, completed: true, os };
    }
    if (status.final) {
      const words = FAILURES[status.code]?.(os) ?? (status.detail || status.error);
      throw new Error(`Uninstall ${status.phase}: ${words}.`);
    }
    step(status.detail || 'Restoring your OS', status.total ? status.done / status.total : null);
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
