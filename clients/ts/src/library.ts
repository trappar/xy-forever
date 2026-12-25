// The firmware library and the device's jobs: library entries (libraryBases, firmwareName), a package record's views
// (infoValues, listPaths), job.status (jobStatus, JobError) and makeDefault (setStartup with prepare), which installs
// an entry's content first when it is not installed (the content switch, a job followed through job.status).
import { firmwareInboxSupported, firmwarePreview, inboxFirmwareFile, inboxFiles, inboxHead } from './firmware-tfw.ts';
import { whenFree } from './busy.ts';
import { setStartup } from './config.ts';
import type { CallOptions, Client, ReplyOf } from './client.ts';
import { XyfError, isXyfError, orMissing } from './errors.ts';
import { parseFileList } from './package-manifest.ts';
import { LIBRARY_ROOT, TMP_ROOT } from './paths.ts';
import { NATIVE_MANIFEST, packageValues, recordName } from './package-records.ts';

/** A package record the device or a file holds is not usable. */
class PackageError extends Error {
  constructor(message: string) {
    super(message);
    this.name = 'PackageError';
  }
}

const order = (a: string, b: string): number => (a < b ? -1 : a > b ? 1 : 0);

/** manifest.json -> the semantic field view. */
export function infoValues(data: Uint8Array, name = NATIVE_MANIFEST): Record<string, string> {
  return packageValues(data, name);
}

/** files.sha256 -> [sha256 hex, path] in file order. */
export function listPaths(data: Uint8Array): [string, string][] {
  try {
    return parseFileList(data);
  } catch (error) {
    throw new PackageError((error as Error).message);
  }
}

// ---- The device's jobs (job.status) ------------------

export { LIBRARY_ROOT, TMP_ROOT };
/** A job's work folder (where a failed one's debris stays). */
export const jobFolder = (job: number): string => `${TMP_ROOT}/job-${job}`;

export const JOB_PHASES = [
  'idle',
  'inputs',
  'link',
  'patch',
  'content',
  'write',
  'verify',
  'finish',
  'done',
  'failed',
  'cancelled',
] as const;
export type JobPhase = (typeof JOB_PHASES)[number] | `phase ${number}`;
export const JOB_ERRORS = [
  'none',
  'argument',
  'path',
  'region',
  'open',
  'read',
  'truncated',
  'size',
  'list',
  'unlisted',
  'sha256',
  'info',
  'base',
  'linker',
  'patch',
  'content',
  'write',
  'rename',
  'verify',
  'cancelled',
  'image',
  'link',
  'catalog',
] as const;
/** job.status error -> plain words. */
const ERROR_WORDS: Readonly<Record<string, string>> = {
  argument: 'the request was not usable',
  path: 'a path was not usable',
  region: 'the work area was too small',
  open: 'a file could not be opened (is every chosen package on the device?)',
  read: 'a file could not be read',
  truncated: 'a file was shorter than it should be',
  size: 'a file had the wrong size',
  list: "a package's files.sha256 could not be read",
  unlisted: "a file is not in its package's files.sha256",
  sha256: "a file differs from its package's files.sha256 (send the package again)",
  info: "a package's manifest.json is not usable",
  base: 'the base is not a known stock firmware (confirm an unknown base to build anyway)',
  linker: 'the machines could not be linked into the firmware',
  patch: 'the firmware could not be patched',
  content: 'the content could not be put together',
  write: 'writing the result failed',
  rename: 'renaming a written file failed',
  verify: 'a written file read back differently',
  cancelled: 'it was cancelled',
  image: "the base's os.ldr is not a usable firmware image",
  link: 'processor A stopped answering',
  catalog: "op1_factory.json can't be put back to OS 1.2.1's own",
};
export interface JobStatus {
  readonly job: number;
  readonly phase: JobPhase;
  /** Units of the phase done, of total (0: not known ahead): inputs bytes, link and patch steps, content packages, outputs. */
  readonly done: number;
  readonly total: number;
  /** 'none', or why it failed (JOB_ERRORS); code: the refusing step's own status number. */
  readonly error: string;
  readonly code: number;
  readonly elapsedMs: number;
  readonly steps: number;
  /** The longest menu-loop pass the job took. */
  readonly longestMs: number;
  /** Work-region bytes used at most. */
  readonly peak: number;
  /** A failed or cancelled job's files or folders may remain in its folder. */
  readonly debris: boolean;
  /** Which file, object, edit or check; when done, the library entry id (a content switch's target). */
  readonly detail: string;
  /** done, failed or cancelled. */
  readonly final: boolean;
  /** Its work folder in tmp/ (where a failed or cancelled job's debris stays). */
  readonly folder: string;
  /** The boot plan's step (1-based) of steps and its label; 0 of 0 and '' when no plan runs. */
  readonly planStep: number;
  readonly planSteps: number;
  readonly planLabel: string;
}

/** The bytes before the first NUL. */
function cString(bytes: Uint8Array): Uint8Array {
  const nul = bytes.indexOf(0);
  return nul < 0 ? bytes : bytes.subarray(0, nul);
}

function jobStatusOf(f: ReplyOf<'job.status'>): JobStatus {
  const nul = f.detail.indexOf(0);
  return {
    job: f.job,
    phase: JOB_PHASES[f.phase] ?? `phase ${f.phase}`,
    done: f.done,
    total: f.total,
    error: JOB_ERRORS[f.error] ?? `error ${f.error}`,
    code: f.code,
    elapsedMs: f.elapsed_ms,
    steps: f.steps,
    longestMs: f.longest_ms,
    peak: f.peak,
    debris: f.debris !== 0,
    detail: String.fromCharCode(...(nul < 0 ? f.detail : f.detail.subarray(0, nul))),
    final: f.phase >= 8 && f.phase <= 10,
    folder: jobFolder(f.job),
    planStep: f.plan_step ?? 0,
    planSteps: f.plan_steps ?? 0,
    planLabel: f.plan_label ? new TextDecoder().decode(cString(f.plan_label)) : '',
  };
}

/** A content switch (makeDefault) that ended failed; status: its final job.status. The default is unchanged. */
export class JobError extends Error {
  readonly status: JobStatus;
  constructor(status: JobStatus) {
    const left = status.debris ? `; files may remain in ${status.folder}/` : '';
    super(
      status.phase === 'cancelled'
        ? `the content switch was cancelled${left}`
        : `the content switch failed: ${ERROR_WORDS[status.error] ?? status.error} (${status.error}${status.code ? ` ${status.code}` : ''}` +
            `${status.detail ? `: ${status.detail}` : ''})${left}`,
    );
    this.name = 'JobError';
    this.status = status;
  }
}

/** The running or last job's progress (job 0), or that job's. A job this boot has not started: XyfError `not_found`. */
export async function jobStatus(client: Client, job = 0, options: CallOptions = {}): Promise<JobStatus> {
  return jobStatusOf(await client.call('job.status', { job }, options));
}

export interface FollowOptions {
  /** Every job.status while it runs, and the final one. */
  onProgress?: ((status: JobStatus) => void) | undefined;
  /** Between job.status polls (default 500 ms). */
  pollMs?: number | undefined;
  /** Gives up waiting (XyfError `timeout`, the job keeps running) when its step count has not moved for this long (default 90 s). */
  stallMs?: number | undefined;
}

/** Polls job.status until job ends; done: its status, failed or cancelled: JobError. */
export async function follow(client: Client, job: number, options: FollowOptions): Promise<JobStatus> {
  const stallMs = options.stallMs ?? 90_000;
  const pollMs = options.pollMs ?? 500;
  let steps = -1,
    still = 0; // paused since the step count last moved (Client.pause: device time on the simulator)
  for (;;) {
    const status = await jobStatus(client, job);
    options.onProgress?.(status);
    if (status.phase === 'done') return status;
    if (status.final) throw new JobError(status);
    if (status.steps !== steps) {
      steps = status.steps;
      still = 0;
    }
    if (still > stallMs) {
      throw new XyfError(
        'timeout',
        `job ${job}: no progress for ${Math.round(stallMs / 1000)} s (${steps} steps); stopped waiting`,
        { command: 'job.status' },
      );
    }
    await client.pause(pollMs);
    still += pollMs;
  }
}

/** What makeDefault did: switched: the entry's content was installed first (status: the switch's final job.status). */
export interface DefaultResult {
  readonly id: string;
  readonly switched: boolean;
  readonly status: JobStatus | null;
}

/**
 * Destructive: picks library entry id and gets it ready now (setStartup with prepare): its content in place, it made
 * the startup firmware. An entry whose content is not installed (any entry while another one's content is installed)
 * gets its content first: the device answers `started` and runs the content switch as a job, followed here through
 * job.status until it writes the state (done) or fails (JobError; the startup firmware is unchanged). It
 * cannot be cancelled. Ask the user first: it rewrites files in /yaffs2/content/. Not exported from the package root:
 * the website's replace of a firmware whose content is installed, and device tests.
 */
export async function makeDefault(client: Client, id: string, options: FollowOptions = {}): Promise<DefaultResult> {
  try {
    // a change just saved (a pack switch, a delete mark): the OP-XY writes it in a short job of its own, which this
    // waits out (busy until it ends)
    await whenFree(client, () => setStartup(client, id, { prepare: true, timeoutMs: 75_000 }));
    return { id, switched: false, status: null };
  } catch (error) {
    if (!isXyfError(error, 'started')) throw error;
  }
  const status = await follow(client, 0, options);
  return { id, switched: true, status };
}

/** contentList: the entry has content.sha256, its content list (`xyf-host library-add --content` writes it). */
export interface BaseEntry {
  readonly id: string;
  readonly name: string;
  readonly contentList: boolean;
  /** Present for an official .tfw waiting to be checked and unpacked at the next start. */
  readonly pending?: boolean;
  /** manifest.json's kind: official, open-xy, unverified, custom (a firmware added from the web app); '' without one */
  readonly kind: string;
  /** manifest.json's source (xyf-persist: an `xyf dev --persist` slot); '' without one */
  readonly source: string;
  /** manifest.json's loader: 'yes' when an Open-XY loads mods from files, 'no' when it can't, '' when it doesn't say */
  readonly loader?: string;
  /** manifest.json's version ('' without one): the device shows it after the name (the adopted stock OS is "OP-XY"
   * with version 1.2.1) */
  readonly version?: string;
  /** manifest.json's core: the firmware number its core, a file of its own, has to be for (open-xy-core.ts) */
  readonly core?: number;
}

/** A firmware as the OP-XY's menu names it: its name, then its version (menu_view.cpp firmware_text); a firmware
 * added from the website (kind custom) by its name alone (its version is its image's hash), nor twice when the name has
 * it already. */
export function firmwareName(entry: Pick<BaseEntry, 'name' | 'kind' | 'version'>): string {
  const version = entry.version ?? '';
  return version && entry.kind !== 'custom' && !entry.name.includes(version) ? `${entry.name} ${version}` : entry.name;
}

/** An entry's kind as its record names it, read across the rename: 'user' is today's custom, and the 'custom' 0.4.0
 * wrote for previous and upgrade is today's unverified (as target/boot/library.hpp reads them). Both can go after the
 * next release. */
export const storedKind = (id: string, kind: string): string =>
  kind === 'user' ? 'custom' : kind === 'custom' && (id === 'previous' || id === 'upgrade') ? 'unverified' : kind;

/** Official updates in the inbox, one per version. Never treat an unverified preview as installed. */
export async function pendingFirmware(client: Client, options: CallOptions): Promise<BaseEntry[]> {
  if (!firmwareInboxSupported(client)) return [];
  const pending = new Map<string, BaseEntry>();
  for (const file of (await inboxFiles(client, options)).filter(inboxFirmwareFile)) {
    const preview = firmwarePreview(await inboxHead(client, file, options));
    if (preview)
      pending.set(preview.id, { ...preview, kind: 'official', source: file.name, pending: true, contentList: false });
  }
  return [...pending.values()];
}

/**
 * Installed firmware and selectable inbox entries, by id; name from manifest.json (else the id). A mod set an older
 * XY Forever built on the device (`generation` in manifest.json) is left out.
 */
export async function libraryBases(client: Client, options: CallOptions = {}): Promise<BaseEntry[]> {
  const entries = await orMissing(client.listDir(LIBRARY_ROOT, options), null);
  if (!entries) return pendingFirmware(client, options);
  const out: BaseEntry[] = [];
  for (const e of entries.filter((x) => x.kind === 'folder').sort((a, b) => order(a.name, b.name))) {
    const files = await client.listDir(`${LIBRARY_ROOT}/${e.name}`, options);
    if (!files.some((f) => f.kind === 'file' && f.name === 'os.ldr')) continue;
    const metadata = recordName(files.map((file) => file.name));
    const info =
      metadata !== undefined
        ? infoValues(await client.readFile(`${LIBRARY_ROOT}/${e.name}/${metadata}`, options), metadata)
        : {};
    if (info['generation']) continue; // a built mod set, not a firmware
    const contentList = files.some((f) => f.kind === 'file' && f.name === 'content.sha256');
    out.push({
      id: e.name,
      name: info['name'] || e.name,
      contentList,
      kind: storedKind(e.name, info['kind'] ?? ''),
      source: info['source'] ?? '',
      loader: info['loader'] ?? (info['core'] ? 'yes' : ''),
      version: info['version'] ?? '',
      ...(info['core'] && { core: Number(info['core']) }),
    });
  }
  for (const entry of await pendingFirmware(client, options)) if (!out.some((e) => e.id === entry.id)) out.push(entry);
  return out;
}
