import { isXyfError } from 'xy-forever';
import type { Client, DeviceInfo } from 'xy-forever';
import { channelOf, fetchRelease, releaseImage, releaseName } from '@/install/release.ts';
import type { ReleasePin } from '@/install/release.ts';

// Three byte-sized components match xyf_dev/build/release.py.
function releaseCode(version: string | null): number | null {
  if (!version) return null;
  if (!/^\d{1,3}\.\d{1,3}\.\d{1,3}$/.test(version)) return null;
  const parts = version.split('.').map(Number);
  if (parts.some((part) => part > 255)) return null;
  return parts.reduce((code, part) => code * 256 + part, 0);
}

/**
 * Whether the connected OP-XY can move to target: 'update' (a newer version, or a newer canary of the same version),
 * 'switch' (a channel switch: from the stable image to a canary, or from another image of stable's version to
 * stable), or null. Builds between releases share a version, so the image tells them apart. Never older versions.
 */
export function updateOffer(
  info: DeviceInfo,
  target: ReleasePin,
  stable: ReleasePin | null,
): 'update' | 'switch' | null {
  const installed = releaseCode(info.version);
  const available = releaseCode(target.version);
  if (installed === null || available === null || available < installed || info.image === target.image || !info.serial)
    return null;
  if (channelOf(target) !== 'stable') return stable && info.image === stable.image ? 'switch' : 'update';
  return available > installed ? 'update' : 'switch';
}

/** The row's words when nothing is offered (the OP-XY has what the site offers, or something newer; outdated: the site
 * has no release for it yet), else null. */
export const upToDateNote = (info: DeviceInfo, target: ReleasePin, stable: ReleasePin | null): string | null =>
  updateOffer(info, target, stable) !== null ? null : info.outdated ? 'No update available yet' : 'Up to date';

/** An update or channel switch the page may start. */
const updateAvailable = (info: DeviceInfo, target: ReleasePin, stable: ReleasePin | null): boolean =>
  updateOffer(info, target, stable) !== null;

type UpdateClient = Pick<Client, 'info' | 'stage' | 'bootInstall' | 'reboot' | 'reconnect' | 'onLog' | 'onProgress'>;

/** The update's five steps, in order. */
export const UPDATE_STEPS = [
  'Downloading and checking',
  'Sending to your OP-XY',
  'Writing and reading back',
  'Restarting into the XY Forever menu',
  'Checking the version',
] as const;

/** Where an update stands: its step (an index into UPDATE_STEPS), the bar (null: no measure) with its words, and,
 * while the OP-XY does not come back by itself, what to do. */
export interface UpdateStep {
  readonly step: number;
  readonly fraction: number | null;
  readonly detail: string;
  readonly waiting?: string;
}

/** How long the restart is waited for before the owner is asked to switch on holding PLAY; each later try's bound. */
const RESTART_MS = 20_000;
export const NOT_BACK =
  'Your OP-XY did not come back by itself. The update is written and checked. Switch your OP-XY off, then on while holding PLAY: this page reconnects by itself.';

export const NOT_CHECKED =
  "The update was written but did not check. Don't switch your OP-XY off or restart it. Install the update again.";

/**
 * Installs the chosen release (Stable or Canary) and confirms its image from HELLO after a restart into the menu.
 * report: each step and its progress; alive: every sign of the OP-XY while it works (a staged piece, a log line, a
 * progress event), so the page can say when it stops answering. A restart that does not come back within RESTART_MS
 * asks for PLAY at power-on and reconnects once the OP-XY answers (until signal fires).
 */
export async function updateXyf(
  client: UpdateClient,
  release: ReleasePin,
  stable: ReleasePin | null,
  report: (step: UpdateStep) => void,
  get?: Parameters<typeof fetchRelease>[1],
  options: { alive?: () => void; signal?: AbortSignal } = {},
): Promise<DeviceInfo> {
  if (!updateAvailable(client.info, release, stable))
    throw new Error('This update is unavailable for the connected OP-XY.');
  const alive = options.alive ?? (() => {});
  report({ step: 0, fraction: null, detail: '' });
  const image = await (get ? fetchRelease(release, get) : releaseImage(release));
  report({ step: 1, fraction: 0, detail: '' });
  alive();
  const staged = await client.stage(image, {
    onProgress: (done) => {
      alive();
      report({ step: 1, fraction: done / image.length, detail: '' });
    },
  });
  report({ step: 2, fraction: null, detail: 'Keep your OP-XY powered and connected.' });
  alive();
  const stopLog = client.onLog(alive);
  const stopProgress = client.onProgress(({ phase, done, total }) => {
    alive();
    // the bar: written in its first half, read back in its second
    const part = total > 0 ? Math.min(1, done / total) : 0;
    report({
      step: 2,
      fraction: phase === 'written' ? part / 2 : 0.5 + part / 2,
      detail: `${phase === 'written' ? 'Written' : 'Read back'} ${done} of ${total} sectors`,
    });
  });
  let reply;
  try {
    reply = await client.bootInstall(staged.sha256);
  } catch (error) {
    // The whole image written, then its check failed: no other version is left on the OP-XY. An early refusal wrote 0.
    const late = isXyfError(error, 'install') && error.fields?.['written'] === image.length;
    throw late ? new Error(NOT_CHECKED, { cause: error }) : error;
  } finally {
    stopLog();
    stopProgress();
  }
  const { written, partition, sectors } = reply;
  if (
    written !== image.length ||
    (partition !== 1 && partition !== 2) ||
    sectors !== Math.floor(image.length / 512) + 1
  ) {
    throw new Error('The OP-XY did not confirm a complete read-back of the update.');
  }

  report({ step: 3, fraction: null, detail: '' });
  let info: DeviceInfo;
  try {
    await client.reboot('menu');
    info = await client.reconnect({ timeoutMs: RESTART_MS });
  } catch {
    // not back by itself: the owner switches it on holding PLAY; this page tries again until it answers
    report({ step: 3, fraction: null, detail: '', waiting: NOT_BACK });
    for (;;) {
      if (options.signal?.aborted)
        throw new Error(
          'The update was written and checked. Connect to your OP-XY again to check which version is running.',
        );
      const tried = Date.now();
      try {
        info = await client.reconnect({ timeoutMs: RESTART_MS, ...(options.signal ? { signal: options.signal } : {}) });
        break;
      } catch {
        // not yet: a try that failed at once (no port at all) is not repeated in a tight loop
        if (Date.now() - tried < 1000) await new Promise((resolve) => setTimeout(resolve, 1000));
      }
    }
  }
  report({ step: 4, fraction: null, detail: '' });
  if (info.image !== release.image || info.version !== release.version) {
    throw new Error(`The OP-XY restarted, but did not report ${releaseName(release)} (image ${release.image}).`);
  }
  return info;
}
