// Install from the web app: the pure checks, in plain words. No DOM, no device: unit tested in
// test/install.test.ts. The stock pins equal pins/stock.json (tests/test_web.py checks that).

import { STOCK_SHA256, XYF_ROOT, hex, sha256 } from 'xy-forever';
import { bytesText } from '@/lib/size.ts';

/** The official stock os.ldr every OP-XY keeps, relative to the dev menu's MTP top level (/yaffs2). */
export const STOCK_PATH = 'upgrade/firmware/blackfin/bin/os.ldr';
/** The stock 1.2.1 os.ldr: the only firmware XY Forever installs over, and the library entry it becomes. */
export const STOCK_121 = {
  sha256: STOCK_SHA256,
  bytes: 2373336,
  crc32: '89d08ddd',
} as const;
/** te-boot's bl_version of the 1.2.1 bootloader (also shipped with 1.1.33), and of 1.2.5's (never supported). */
const BOOTLOADER_121 = 20;
const BOOTLOADER_125 = 23;
/** teenage engineering's own 1.2.1 update: named exactly, never "the latest" (1.2.5 cannot be undone). */
export const OFFICIAL_121_TFW = 'https://teenage.engineering/_software/op-xy/opxy_firmware_1_2_1.tfw';
/** The previous OS is adopted on first boot. Preserve a second copy of 1.2.1 separately if necessary. */
export const PREVIOUS_PATH = 'previous-os.ldr';
export const BACKUP_PATH = 'xy-forever/recovery/backup.ldr';
/** The largest os.ldr the page reads to keep it (the device's own bound). */
export const OS_MAX_BYTES = 16 * 1024 * 1024;
/** A text every XY Forever image holds (its library's path): such an image is not kept. */
const XYF_MARK = new TextEncoder().encode(`${XYF_ROOT}/`);

/** The top-level os.ldr found (its bytes): none, stock 1.2.1, an XY Forever, or another OS. */
export type TopOs = 'none' | 'stock' | 'xyf' | 'other';
export async function topOs(os: Uint8Array): Promise<TopOs> {
  if (!os.length) return 'none';
  if ((await sha256Hex(os)) === STOCK_121.sha256) return 'stock';
  for (let i = 0; i + XYF_MARK.length <= os.length; i++) {
    let j = 0;
    while (j < XYF_MARK.length && os[i + j] === XYF_MARK[j]) j++;
    if (j === XYF_MARK.length) return 'xyf';
  }
  return 'other';
}
/** Room kept free beyond our os.ldr and the stock entry's copy: reports, the boot state, the menu's files. */
export const HEADROOM = 1024 * 1024;

/**
 * What a check decided. ok: go on. refuse: this OP-XY cannot take XY Forever (nothing was changed).
 * update: older than 1.2.1, install official 1.2.1 first. reinstall: the stock os.ldr is missing, reinstall
 * official 1.2.1 first. space: not enough free storage.
 */
type VerdictKind = 'ok' | 'refuse' | 'update' | 'reinstall' | 'space';
export interface Verdict {
  readonly kind: VerdictKind;
  readonly title: string;
  readonly detail: string;
}

const ok = (title: string, detail = ''): Verdict => ({ kind: 'ok', title, detail });
const NOTHING = 'Nothing on your OP-XY was changed.';
const NOT_125 =
  "Use exactly this 1.2.1 file, not the newest update on teenage engineering's site: 1.2.5 cannot be undone, and XY Forever cannot run on it.";

/** major.minor.patch from a version text such as 1.2.1+0@483bb625 or 1000.0.20+0; null when there is none. */
function versionParts(text: string | undefined): [number, number, number] | null {
  const m = /(\d+)\.(\d+)\.(\d+)/.exec(text ?? '');
  return m ? [Number(m[1]), Number(m[2]), Number(m[3])] : null;
}

function compare(a: readonly number[], b: readonly number[]): number {
  for (let i = 0; i < 3; i++) if (a[i] !== b[i]) return a[i]! - b[i]!;
  return 0;
}

/**
 * te-boot's identity (Web MIDI, before anything is changed): its bootloader must be 1.2.1's (1000.0.20) and its
 * firmware 1.2.1. A 1.2.5 bootloader, a newer or unknown one, or unknown firmware: refuse. Older: update to 1.2.1.
 */
export function bootVerdict(identity: Readonly<Record<string, string>>): Verdict {
  const bl = versionParts(identity['bl_version']);
  const blText = identity['bl_version'] ?? 'none';
  if (!bl || bl[0] !== 1000 || bl[1] !== 0) {
    return {
      kind: 'refuse',
      title: 'Unknown bootloader',
      detail: `This OP-XY reports bootloader version ${blText}, which XY Forever does not know. ${NOTHING}`,
    };
  }
  if (bl[2] === BOOTLOADER_125) {
    return {
      kind: 'refuse',
      title: 'This OP-XY has the 1.2.5 bootloader',
      detail: `XY Forever cannot run on it: the 1.2.5 bootloader has no dev menu, and it cannot be taken back to 1.2.1. ${NOTHING}`,
    };
  }
  if (bl[2] > BOOTLOADER_121) {
    return {
      kind: 'refuse',
      title: 'Unknown bootloader',
      detail: `This OP-XY reports bootloader version ${blText}, newer than 1.2.1's. XY Forever supports only 1.2.1. ${NOTHING}`,
    };
  }
  const osText = identity['os_version'] || identity['sw_version'];
  const os = versionParts(osText);
  if (bl[2] < BOOTLOADER_121 || (os && compare(os, [1, 2, 1]) < 0)) {
    return {
      kind: 'update',
      title: 'Update to official OS 1.2.1 first',
      detail: `This OP-XY runs ${os ? os.join('.') : 'an OS'} older than 1.2.1. Install teenage engineering's OS 1.2.1 with its own updater, then start again here. ${NOT_125}`,
    };
  }
  if (!os || compare(os, [1, 2, 1]) !== 0) {
    return {
      kind: 'refuse',
      title: 'Unknown firmware',
      detail: `This OP-XY reports firmware ${osText ?? 'none'}. XY Forever installs only over teenage engineering's OS 1.2.1. ${NOTHING}`,
    };
  }
  return ok('Bootloader 1.2.1 and OS 1.2.1: XY Forever can be installed.');
}

/**
 * Free bytes needed: our os.ldr at the top level, the stock entry's copy (made on the device), the previous OS kept
 * (previous-os.ldr, which the first start moves into its entry: no second copy), and HEADROOM.
 */
export function needBytes(imageBytes: number, previousBytes = 0): number {
  return imageBytes + STOCK_121.bytes + previousBytes + HEADROOM;
}

export function spaceVerdict(free: number, need: number): Verdict {
  const available = bytesText(free);
  const required = bytesText(need);
  if (free >= need) return ok(`${available} free. XY Forever needs ${required}.`);
  const reason =
    available === required
      ? `Your OP-XY needs ${bytesText(need - free)} more free space for XY Forever.`
      : `Your OP-XY has ${available} free on its internal storage, and XY Forever needs ${required}.`;
  return {
    kind: 'space',
    title: 'Not enough free storage',
    detail: `${reason} Remove files you added there (an earlier mod install, for example), then try again. ${NOTHING}`,
  };
}

export async function sha256Hex(data: Uint8Array): Promise<string> {
  return hex(await sha256(data));
}

/** Which computer: decides how our os.ldr reaches the OP-XY (WebUSB on a Mac; Explorer by hand on Windows). */
export type Computer = 'mac' | 'windows';

/** The computer from the browser's platform: a Mac, else Windows (the page supports only these two). */
export function computerOf(nav: { userAgentData?: { platform?: string }; platform?: string }): Computer {
  const platform = (nav.userAgentData?.platform || nav.platform || '').toLowerCase();
  return platform.includes('mac') ? 'mac' : 'windows';
}
