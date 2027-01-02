// The saved inputs over USB: config.get reads them, config.set saves them. Nothing changes then:
// the next boot of XY Forever converges to what is saved. Version 2 of both carries the
// content packs: the names turned on (one choice for every base) and the delete marks (the next boot
// applies them), and Open-XY's mods to turn on or off (since protocol 1.58) or delete (1.60) at that boot.
import { patient } from './busy.ts';
import { RESEND_MS, sha256 } from './client.ts';
import type { CallOptions, Client } from './client.ts';
import { XyfError, isXyfError } from './errors.ts';
import { packEdits, packInputs, packText } from './mods-config.ts';
import type { PackInputs } from './mods-config.ts';
import {
  MAX_PACKS,
  encodeConfigSetRequest,
  encodeConfigSetV2Request,
  encodeConfigSetV3Request,
  encodeMenuConvergeRequest,
} from './v1.ts';

/** config.get / config.set flags. */
export const CONFIG_FLAGS = { unverified: 4 } as const;

export interface SavedInputs {
  /** A record is saved (config.json); false: the startup firmware boots as it is. */
  readonly saved: boolean;
  /** An unknown base is allowed. */
  readonly unverified: boolean;
  /** 'saved': what the next start uses; 'writing': a set or a flip on the device waits for its quiet moment; 'failed': its write failed. */
  readonly write: 'saved' | 'writing' | 'failed';
  readonly base: string;
  readonly generation: string;
  /** The content packs saved. */
  readonly packs: PackInputs;
  /** The most sound packs this OP-XY lists, on, off and in the inbox. */
  readonly packLimit: number;
  /** Open-XY's mods the next boot turns on (true) or off, by ID, without those it deletes. */
  readonly mods: ReadonlyMap<string, boolean>;
  /** Those of Open-XY's mods whose files the next boot deletes, marked on the OP-XY's Mods page (protocol 1.60), and
   * whether each is on once it is kept. A switch sent for one keeps it. */
  readonly deleting: ReadonlyMap<string, boolean>;
}

export interface InputsRequest {
  readonly unverified?: boolean;
  /** Replace the saved content packs too (config.set version 2: every base's choice and the delete marks). */
  readonly packs?: PackInputs;
  /** With packs: the one among them whose .tfw was just put in the inbox. Its name is sent even when it is saved on
   * already: the OP-XY reads its packs again only when a change comes, and so finds the new file. */
  readonly sent?: string | undefined;
  /** Without packs: Open-XY's mods to turn on or off at the next boot (modSwitchesSupported). */
  readonly mods?: ReadonlyMap<string, boolean>;
}

/** Whether the OP-XY keeps switches of Open-XY's mods for its next boot, as its own Mods page does (protocol 1.58). */
export const modSwitchesSupported = (client: Client): boolean => minor(client) >= 58;
const minor = (client: Client): number => Number(client.info.hello.proto.split('.')[1] ?? 0);

/** Whether the pack lists are read in pieces and changed by name, however long (config.get and config.set version 3). */
export const longPackLists = (client: Client): boolean => minor(client) >= 61;

/** The saved pack lists whole, from config.get version 3's pieces, and the most packs the OP-XY lists. */
async function readPackLists(client: Client, options: CallOptions) {
  for (let text = '', edition: number | undefined; ;) {
    const r = await client.call('config.get_v3', { version: 3, from: text.length }, options);
    if (edition !== undefined && r.edition !== edition) text = '';
    else text += r.packs;
    edition = text || !r.total ? r.edition : undefined;
    if (edition !== undefined && text.length >= r.total) return { packs: packInputs(text), packLimit: r.limit };
  }
}

/** config.get version 2: the saved base and the content packs (version 3's, where the OP-XY has it). */
async function readInputs(client: Client, options: CallOptions) {
  const r = await client.call('config.get_v2', { version: 2 }, options);
  const lists = longPackLists(client)
    ? await readPackLists(client, options)
    : { packs: packInputs(r.packs), packLimit: MAX_PACKS };
  return { ...r, ...lists };
}

/** The saved inputs (config.get). The device answers busy while it writes them (a change it took, at its quiet moment)
 * or reads its package list for a config.set: asked again for up to readMs (0: busy is thrown). */
export async function configGet(
  client: Client,
  options: CallOptions & { readMs?: number; pollMs?: number } = {},
): Promise<SavedInputs> {
  const { readMs = 60000, pollMs = 200, ...call } = options;
  const r = await patient(client, { readMs, pollMs, signal: call.signal }, () => readInputs(client, call));
  const all = r.mods.split(',').filter(Boolean);
  const switches = (items: string[]) => new Map(items.map((item) => [item.slice(1), item[0] === '+']));
  // (a mod to delete comes twice: "-halo" for clients that know no mark, and "!+halo")
  const deleting = switches(all.filter((item) => item[0] === '!').map((item) => item.slice(1)));
  return {
    saved: r.record === 1,
    unverified: (r.flags & CONFIG_FLAGS.unverified) !== 0,
    write: r.saving === 0 ? 'saved' : r.saving === 1 ? 'writing' : 'failed',
    base: r.base,
    generation: r.generation,
    packs: r.packs,
    packLimit: r.packLimit,
    mods: switches(all.filter((item) => item[0] !== '!' && !deleting.has(item.slice(1)))),
    deleting,
  };
}

/** configSet without waiting for the write: resolves once the device took the inputs (config.get reports it at
 * once; the device writes it at its next quiet moment). */
export async function configSend(
  client: Client,
  request: InputsRequest,
  options: CallOptions & { readMs?: number; pollMs?: number } = {},
): Promise<void> {
  const packs = request.packs;
  const flags = request.unverified ? CONFIG_FLAGS.unverified : 0;
  const mods = [...(request.mods ?? [])].map(([id, on]) => `${on ? '+' : '-'}${id}`).join(',');
  const send = async () => {
    if (packs && longPackLists(client)) {
      const edits = packEdits((await readPackLists(client, options)).packs, packs, request.sent);
      return async () => {
        while (edits.length) {
          const fields = { version: 3, packs: edits[0]! };
          const body = encodeConfigSetV3Request({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
          await client.call('config.set_v3', { ...fields, sha256: await sha256(body) }, options);
          edits.shift(); // (busy: sent again from the one it refused)
        }
      };
    }
    if (packs || mods) {
      const { base } = await client.call('config.get_v2', { version: 2 }, options);
      const fields = { version: 2, flags, base, mods, packs: packs ? packText(packs) : '' };
      const body = encodeConfigSetV2Request({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
      const confirmed = { ...fields, sha256: await sha256(body) };
      return () => client.call('config.set_v2', confirmed, options);
    }
    const fields = { version: 1, flags, mods: '' };
    const body = encodeConfigSetRequest({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
    const confirmed = { ...fields, sha256: await sha256(body) };
    return () => client.call('config.set', confirmed, options);
  };
  let set: Awaited<ReturnType<typeof send>> | undefined;
  const { readMs = 60000, pollMs = 200, signal } = options;
  try {
    await patient(client, { readMs, pollMs, signal }, async () => {
      set ??= await send();
      await set();
    });
  } catch (error) {
    if (!isXyfError(error, 'refused')) throw error;
    const reason = String(error.fields?.['reason'] ?? '') || 'the inputs cannot be saved';
    throw new XyfError('refused', reason, {
      command: error.command ?? 'config.set',
      status: error.status,
      fields: error.fields,
      cause: error,
    });
  }
}

/**
 * Destructive: saves the inputs (config.set); nothing changes until the next boot. With packs, the content packs are
 * saved (config.set version 2, bound to the base config.get reported; version 3: what differs from those saved). Busy: sent again for up to readMs. Inputs the
 * device refuses are an XyfError with code 'refused' and the device's reason as its message; on success it resolves
 * with config.get once the record is written.
 */
export async function configSet(
  client: Client,
  request: InputsRequest,
  options: CallOptions & { readMs?: number; pollMs?: number } = {},
): Promise<SavedInputs> {
  await configSend(client, request, options);
  const saved = await configWritten(client, options);
  if (!saved)
    throw new XyfError('timeout', 'config.set: the inputs were not written in time', { command: 'config.set' });
  return saved;
}

/** config.get once no change waits to be written (its write is done, or failed); null: one still waits after 30 s. The
 * OP-XY reports a change (config.set, config.startup) at once, but writes it at a quiet moment, about a second later, and
 * not while files are uploaded: until then a power cut loses it. */
export async function configWritten(
  client: Client,
  options: CallOptions & { pollMs?: number } = {},
): Promise<SavedInputs | null> {
  const { pollMs = 200 } = options;
  for (let waited = 0; ; waited += pollMs) {
    const saved = await configGet(client, { ...options, readMs: 0 }).catch((error: unknown) => {
      if (isXyfError(error, 'busy')) return null;
      throw error;
    });
    if (saved && saved.write !== 'writing') return saved;
    if (waited > 30000) return null;
    await client.pause(pollMs, options.signal);
  }
}

/**
 * Picks library entry id as the startup firmware (config.startup), as the OP-XY's Firmware page
 * does: config.get reports it at once and the device saves it at a quiet moment. Nothing else changes now (the state
 * files, /yaffs2/content/): the next boot switches to it. Asked again while the device answers busy (it
 * converges) for up to readMs. Refused as an XyfError: not_found (no such entry), state (it does not boot alone, or it
 * is marked for deletion).
 *
 * prepare: pick it and get it ready now: its content is installed at once, still at the menu, so the next start boots
 * straight in (destructive: it rewrites /yaffs2/content/; device tests, and replacing the firmware whose content is
 * in place). An entry whose content is not installed answers `started` (an XyfError): the content switch runs as a
 * job, then the device writes its state (makeDefault follows it).
 */
export async function setStartup(
  client: Client,
  id: string,
  options: CallOptions & { readMs?: number; pollMs?: number; prepare?: boolean } = {},
): Promise<void> {
  const { readMs = 10000, pollMs = 200, prepare = false, ...call } = options;
  await patient(client, { readMs, pollMs, signal: call.signal }, () =>
    client.call('config.startup', { version: 1, prepare: prepare ? 1 : 0, id }, call),
  );
}

/** How the menu's running or last sequence (the setup, a boot's plan) stands: menu.converge mode 0, which starts
 * nothing, so it is asked again while no answer comes. stopped: it ended early, with the menu's words. */
export async function sequenceReport(
  client: Client,
  options: CallOptions = {},
): Promise<{
  readonly state: 'idle' | 'running' | 'stopped' | 'booting';
  readonly reason: string;
  readonly job: number;
}> {
  const fields = { version: 1, mode: 0, id: '' };
  const body = encodeMenuConvergeRequest({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
  const r = await client.call(
    'menu.converge',
    { ...fields, sha256: await sha256(body) },
    {
      again: () => RESEND_MS,
      ...options,
    },
  );
  return {
    state: (['idle', 'running', 'stopped', 'booting'] as const)[r.state] ?? 'idle',
    reason: r.reason,
    job: r.job,
  };
}
