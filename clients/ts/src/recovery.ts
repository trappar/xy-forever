// An OS file and a complete set of factory files are independent recovery sources. The OP-XY
// verifies and preserves both. No local firmware leaves the browser except over the device link.
import { whenFree } from './busy.ts';
import { hex, sha256 } from './client.ts';
import { isXyfError, orMissing } from './errors.ts';
import type { Client, TransferOptions } from './client.ts';
import type { FileSender } from './aside.ts';
import { STOCK_ARCHIVE_SHA256, STOCK_ID, sendFirmwareFile } from './firmware.ts';
import { INBOX, inboxFiles } from './firmware-tfw.ts';
import { follow, JobError, jobStatus } from './library.ts';
import type { FollowOptions } from './library.ts';
import { STOCK_SHA256 } from './open-xy-zip.ts';
import { LIBRARY_ROOT, XYF_ROOT } from './paths.ts';
import { TYPE } from './v1.ts';

const RECOVERY = `${XYF_ROOT}/recovery`;
const UPLOAD = 'recovery-121.tfw';

export interface RecoveryStatus {
  readonly os: boolean;
  readonly content: boolean;
  readonly total: number;
}

export const recoverySupported = (client: Client): boolean => client.info.hello.answers(TYPE['boot.recovery']);

/** Read a completed check, running one if needed. refresh forces a new check and preserves verified
 * files on the device. Neither a missing OS nor missing factory files are an error. */
export async function checkRecovery(
  client: Client,
  options: FollowOptions & { refresh?: boolean } = {},
): Promise<RecoveryStatus> {
  const request = (mode: number) => whenFree(client, () => client.call('boot.recovery', { mode }));
  let result = options.refresh ? await request(1) : await request(0);
  if (!options.refresh && !result.checked && !result.job) result = await request(1);
  if (result.job) {
    try {
      await follow(client, result.job, options);
    } catch (error) {
      if (!(error instanceof JobError)) throw error;
      throw new Error(error.status.detail || 'The OP-XY could not check its recovery files.', { cause: error });
    }
    result = await request(0);
  }
  if (!result.checked) throw new Error('Recovery check unfinished. Check again on the Device page.');
  return { os: result.os === 1, content: result.content === 1, total: result.total };
}

/** Accept only the exact original OS or complete archive. The archive is imported at the next
 * start, even when 1.2.1 is already in the library; one queued already is not sent again. Neither changes startup or
 * the previous OS. */
export async function supplyRecovery(
  client: Client,
  data: Uint8Array,
  options: TransferOptions & { sender?: FileSender | undefined; archiveOnly?: boolean } = {},
) {
  if (!recoverySupported(client)) throw new Error('Update XY Forever to add recovery files.');
  const hash = hex(await sha256(data));
  if (hash !== STOCK_ARCHIVE_SHA256 && options.archiveOnly)
    throw new Error('Choose the original OP-XY 1.2.1 .tfw file. Nothing was sent.');
  if (hash !== STOCK_ARCHIVE_SHA256 && hash !== STOCK_SHA256)
    throw new Error('Choose the original OP-XY 1.2.1 .tfw or a verified OS 1.2.1 .ldr backup. Nothing was sent.');
  const { sender, archiveOnly: _archiveOnly, ...transfer } = options;
  if (hash === STOCK_ARCHIVE_SHA256) {
    const { onProgress: _progress, onCheck, ...call } = transfer;
    const queued = (await inboxFiles(client, call)).find((f) => f.name.toLowerCase() === UPLOAD);
    if (queued) {
      onCheck?.();
      if (
        queued.kind !== 'file' ||
        queued.size !== data.length ||
        hex(await client.fileSha256(`${INBOX}/${queued.name}`, data.length, call)) !== hash
      )
        throw new Error(
          `A different ${queued.name} is queued. To replace it, remove it from system/xy-forever/inbox in Files, then add this file again. Nothing was sent.`,
        );
      return { queued: true as const };
    }
    await sendFirmwareFile(client, `${INBOX}/${UPLOAD}`, data, transfer, sender);
    return { queued: true as const };
  }
  await sendFirmwareFile(client, `${RECOVERY}/backup.ldr`, data, transfer);
  return { queued: false as const, status: await checkRecovery(client, { refresh: true }) };
}

/** Read and recheck the preserved OS. This backup does not include the factory files. */
export async function backupStockOs(client: Client, options: TransferOptions = {}): Promise<Uint8Array> {
  const data = await client.readFile(`${RECOVERY}/os.ldr`, options);
  if (hex(await sha256(data)) !== STOCK_SHA256) throw new Error('OS 1.2.1 did not verify. Check recovery again.');
  return data;
}

/** The original OS 1.2.1 (os.ldr) from the OP-XY itself, checked by SHA-256: the copy kept for recovery, else the
 * library's. null: neither is there whole, so ask for the original .tfw. It is teenage engineering's: use it in the page,
 * never store, log or send it on. */
export async function readStockOs(client: Client, options: TransferOptions = {}): Promise<Uint8Array | null> {
  for (const path of [`${RECOVERY}/os.ldr`, `${LIBRARY_ROOT}/${STOCK_ID}/os.ldr`]) {
    const data = await orMissing(client.readFile(path, options), null);
    if (data && hex(await sha256(data)) === STOCK_SHA256) return data;
  }
  return null;
}

export interface RestoreChoice {
  readonly target: 'stock' | 'previous' | 'upgrade';
  readonly label: string;
  readonly os: boolean;
  readonly content: boolean;
  readonly token: number;
}

/* A completed check with no usable target. Distinct from a failed check or loss of contact. */
export class RestoreUnavailable extends Error {
  readonly os: boolean;
  readonly content: boolean;

  constructor(os: boolean, content: boolean) {
    super(
      os
        ? 'OS 1.2.1 needs its factory files. Supply the original 1.2.1 .tfw and restart before uninstalling.'
        : 'No verified OS to restore. Supply the original 1.2.1 .tfw and restart before uninstalling.',
    );
    this.os = os;
    this.content = content;
  }
}

/** Ask the OP-XY which OS uninstall can actually restore. It answers from its files' names and sizes, and checks their
 * contents once the uninstall starts, before it changes anything. A version without that look runs the whole check here.
 * Only pre-1.51 devices return null. A failed check or an unavailable OS must stop confirmation, never fall through to
 * a tokenless start. */
export async function previewRestore(client: Client): Promise<RestoreChoice | null> {
  if (!client.info.hello.answers(TYPE['boot.restore_status'])) return null;
  const start = (mode: number) => whenFree(client, () => client.call('boot.restore_status', { mode }));
  let result = await start(2).catch((error: unknown) => {
    if (isXyfError(error, 'bad_request')) return start(1);
    throw error;
  });
  const { job } = result;
  // This check ends without an uninstall job. Only mode 0 holds the choice, even for "no OS".
  for (let waited = 0; result.job; waited += 250) {
    if (waited >= 900_000) throw new Error('Restore check timed out. Choose Uninstall again to recheck.');
    await client.pause(250);
    try {
      result = await client.call('boot.restore_status', { mode: 0 });
    } catch (error) {
      if (!isXyfError(error, 'busy')) throw error;
    }
  }
  if (job && result.checked !== 1) {
    // The check could not finish: its job says why (space to free, a content switch to finish or undo).
    const status = await orMissing(jobStatus(client, job), null); // null: another job has run since
    if (status?.phase === 'failed' && status.detail)
      throw new Error(`Uninstall can’t start: ${status.detail}. Then choose Uninstall again.`);
  }
  if (result.checked === 1 && result.target === 0) throw new RestoreUnavailable(result.os === 1, result.content === 1);
  const target = ([undefined, 'stock', 'previous', 'upgrade'] as const)[result.target];
  const label = new TextDecoder().decode(result.label).split('\0')[0]?.trim();
  if (!target || !label || !result.token || result.checked !== 1 || (target === 'stock' && result.os !== 1))
    throw new Error('Could not verify what uninstall would restore. Choose Uninstall again to recheck.');
  return { target, label, os: result.os === 1, content: result.content === 1, token: result.token };
}
