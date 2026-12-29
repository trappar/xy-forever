// Install from the web app, the device steps before XY Forever runs: te-boot over Web MIDI (identity, then
// switching the dev menu on) and the dev menu's Mac MTP over WebUSB (checks, then keeping the OS at the top level
// and copying our os.ldr). Both through
// Open-XY's modules (vendor/open-xy, MIT). The dev menu is only ever switched on, never off: nothing here can remove
// /yaffs2/bootloader.dev; only the OP-XY's own uninstall does (the vendored Ferret copy has no disable command).
import { Session } from '@/vendor/open-xy/ferret.mjs';
import type { Identity } from '@/vendor/open-xy/ferret.mjs';
import { BUSY, Device } from '@/vendor/open-xy/mtp.mjs';
export { BUSY };
import {
  BACKUP_PATH,
  OS_MAX_BYTES,
  PREVIOUS_PATH,
  STOCK_121,
  STOCK_PATH,
  bootVerdict,
  needBytes,
  sha256Hex,
  spaceVerdict,
  topOs,
} from '@/install/checks.ts';
import type { Verdict } from '@/install/checks.ts';

export type MidiAccess = (options: { sysex: boolean }) => Promise<unknown>;

/** A Verdict that stops the install; the page shows its title and detail. */
export class InstallStop extends Error {
  readonly verdict: Verdict;
  constructor(verdict: Verdict) {
    super(`${verdict.title}: ${verdict.detail}`);
    this.verdict = verdict;
  }
}

/** How long the browser's MIDI question may stay open: time to read it. */
const ACCESS_MS = 120_000;

/** te-boot over Web MIDI: read the identity and judge it; switch the dev menu on only for an accepted device. */
export class TeBoot {
  private session: Session | null = null;
  private identity: Identity | null = null;
  private readonly access: MidiAccess;
  constructor(access: MidiAccess) {
    this.access = access;
  }

  /** Connects (MIDI permission with SysEx), reads te-boot's identity and judges it. Changes nothing. */
  async check(): Promise<{ identity: Identity; verdict: Verdict }> {
    this.close();
    const session = new Session(
      this.access,
      () => {
        this.session = null;
      },
      undefined,
      { accessTimeout: ACCESS_MS },
    );
    const identity = await session.connect();
    const verdict = bootVerdict(identity);
    if (verdict.kind === 'ok') {
      this.session = session;
      this.identity = identity;
    } else session.close();
    return { identity, verdict };
  }

  /**
   * Switches the dev menu on (te-boot's command 0xac; it creates /yaffs2/bootloader.dev). Only when the owner says
   * te-boot shows no "3. dev menu": an existing marker is left as it is. Checks the device again first.
   */
  async enableDevMenu(): Promise<void> {
    if (!this.session || !this.identity) {
      const { verdict } = await this.check();
      if (verdict.kind !== 'ok') throw new InstallStop(verdict);
    }
    await this.session!.enable();
  }

  close(): void {
    this.session?.close();
    this.session = null;
    this.identity = null;
  }
}

export interface CopyProgress {
  (text: string, fraction?: number): void;
}

/** A verified copy of each OS must exist before replacing its old name. If two different
 * non-stock images would compete for previous-os.ldr, let the owner decide which to move. */
async function preflight(device: Device) {
  async function read(path: string) {
    const size = await device.size(path);
    if (!size) return new Uint8Array();
    if (size > OS_MAX_BYTES)
      throw new Error(`${path} is too large to check. Move it to your computer. Then try again.`);
    return device.read(path, { maxBytes: OS_MAX_BYTES });
  }
  const root = await read('os.ldr');
  const top = await topOs(root);
  const kept = await read(PREVIOUS_PATH);
  const prior = await topOs(kept);
  const upgrade =
    (await device.size(STOCK_PATH)) === STOCK_121.bytes && (await topOs(await read(STOCK_PATH))) === 'stock';
  const stock = upgrade || top === 'stock' || prior === 'stock';
  let previous: Uint8Array | null = null;
  let backup: Uint8Array | null = null;
  if (top === 'other') {
    if (prior === 'other') {
      if ((await sha256Hex(root)) !== (await sha256Hex(kept)))
        throw new Error(
          'There are two different OS files. Move previous-os.ldr from your OP-XY to your computer. Then try again.',
        );
    } else {
      if (prior === 'stock' && !upgrade) backup = kept;
      previous = root;
    }
  } else if (top === 'stock' && !upgrade && prior !== 'stock') {
    if (prior === 'other') backup = root;
    else previous = root;
  }
  if (backup) {
    const saved = await topOs(await read(BACKUP_PATH));
    if (saved === 'stock') backup = null;
    else if (saved !== 'none')
      throw new Error(`${BACKUP_PATH} has a different file in it. Move it to your computer. Then try again.`);
  }
  return { root, kept, stock, previous, backup };
}

/** The web copy replaces os.ldr only after preserving any originals. False means the device still
 * needs to check for another recovery source after Track 5. The installer can continue either way. */
export async function copyOverMtp(
  usb: unknown,
  image: Uint8Array,
  progress: CopyProgress = () => {},
): Promise<boolean> {
  const device = await Device.request(usb);
  try {
    progress('Checking your OP-XY...');
    await device.open();
    const { root, kept, stock, previous, backup } = await preflight(device);
    const { free } = await device.space();
    // Any prior image must fit alongside the old root while it is being verified.
    const extra = (backup?.length ?? 0) + (previous ? previous.length - kept.length : 0);
    const space = spaceVerdict(
      free,
      Math.max(backup?.length ?? 0, extra, needBytes(image.length) + extra - root.length),
    );
    if (space.kind !== 'ok') throw new InstallStop(space);
    async function preserve(path: string, bytes: Uint8Array) {
      progress('Saving your current OS...', 0);
      await device.send(path, bytes, {
        replace: async () => true,
        onProgress: (f) => progress('Saving your current OS...', f),
      });
      const back = await device.read(path, { maxBytes: bytes.length });
      if ((await sha256Hex(back)) !== (await sha256Hex(bytes)))
        throw new Error('The copy of your current OS is different from the original. Try again.');
    }
    if (backup) await preserve(BACKUP_PATH, backup);
    if (previous) await preserve(PREVIOUS_PATH, previous);
    progress('Copying XY Forever to your OP-XY...', 0);
    await device.send('os.ldr', image, {
      replace: async () => true,
      onProgress: (f) => progress('Copying XY Forever to your OP-XY...', f),
    });
    progress('Checking the copy...', 0);
    const back = await device.read('os.ldr', {
      maxBytes: image.length,
      onProgress: (f) => progress('Checking the copy...', f),
    });
    if ((await sha256Hex(back)) !== (await sha256Hex(image)))
      throw new Error("The copy on your OP-XY is different from XY Forever's file. Try again.");
    return stock;
  } finally {
    await device.close();
  }
}
