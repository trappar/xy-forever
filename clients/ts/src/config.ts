// The saved inputs over USB (protocol 1.24): config.get reads them, config.set saves them. Nothing changes then:
// the next boot of XY Forever converges to what is saved. Version 2 of both (protocol 1.36) carries the
// content packs: the names turned on (one choice for every base since 1.39) and the delete marks (the next boot
// applies them). The mod fields stay in the wire format, always empty: XY Forever builds no mods.
import { sha256 } from './client.ts';
import type { CallOptions, Client } from './client.ts';
import { XyfError, isXyfError } from './errors.ts';
import { packInputs, packText } from './mods-config.ts';
import type { PackInputs } from './mods-config.ts';
import { encodeConfigSetRequest, encodeConfigSetV2Request, encodeMenuConvergeRequest } from './v1.ts';

/** config.get / config.set flags (bits 0 and 1 were Mod memory and safe mode until protocol 1.45). */
export const CONFIG_FLAGS = { unverified: 4 } as const;
/** What an OP-XY before protocol 1.46 saved for its mods (Mod memory, safe mode): config.set sends it back as read. */
const MOD_FLAGS = 3;

export interface SavedInputs {
  /** A record is saved (config.json); false: the startup firmware boots as it is. */
  readonly saved: boolean;
  /** An unknown base is allowed. */
  readonly unverified: boolean;
  /** 'saved': what the next start uses; 'writing': a set or a flip on the device waits for its quiet moment; 'failed': its write failed. */
  readonly write: 'saved' | 'writing' | 'failed';
  readonly base: string;
  readonly generation: string;
  /** The content packs saved (config.get version 2). */
  readonly packs: PackInputs;
}

export interface InputsRequest {
  readonly unverified?: boolean;
  /** Replace the saved content packs too (config.set version 2: every base's choice and the delete marks). */
  readonly packs?: PackInputs;
}

/** config.get version 2: the saved base and the content packs. */
async function readInputs(client: Client, options: CallOptions) {
  const r = await client.call('config.get_v2', { version: 2 }, options);
  return { ...r, packs: packInputs(r.packs) };
}

/** The saved inputs (config.get). The device answers busy while it writes them (a change it took, at its quiet moment)
 * or reads its package list for a config.set: asked again for up to readMs (0: busy is thrown). */
export async function configGet(
  client: Client,
  options: CallOptions & { readMs?: number; pollMs?: number } = {},
): Promise<SavedInputs> {
  const { readMs = 60000, pollMs = 200, ...call } = options;
  let r: Awaited<ReturnType<typeof readInputs>>;
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  for (let waited = 0; ; waited += pollMs) {
    try {
      r = await readInputs(client, call);
      break;
    } catch (error) {
      if (!isXyfError(error, 'busy') || waited >= readMs) throw error;
      await client.pause(pollMs, call.signal);
    }
  }
  return {
    saved: r.record === 1,
    unverified: (r.flags & CONFIG_FLAGS.unverified) !== 0,
    write: r.saving === 0 ? 'saved' : r.saving === 1 ? 'writing' : 'failed',
    base: r.base,
    generation: r.generation,
    packs: r.packs,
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
  // An OP-XY on protocol 1.45 (development builds only) keeps its mod selection, Mod memory and safe mode through a pack change:
  // they go back as config.get read them. A later one reports none (and refuses any).
  const send = async (saved: { flags: number; base: string; mods: string }) => {
    const flags = (saved.flags & MOD_FLAGS) | (request.unverified ? CONFIG_FLAGS.unverified : 0);
    const mods = saved.mods;
    if (packs) {
      const fields = { version: 2, flags, base: saved.base, mods, packs: packText(packs) };
      const body = encodeConfigSetV2Request({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
      const confirmed = { ...fields, sha256: await sha256(body) };
      return () => client.call('config.set_v2', confirmed, options);
    }
    const fields = { version: 1, flags, mods };
    const body = encodeConfigSetRequest({ ...fields, sha256: new Uint8Array(32) }).subarray(0, -32);
    const confirmed = { ...fields, sha256: await sha256(body) };
    return () => client.call('config.set', confirmed, options);
  };
  let set: Awaited<ReturnType<typeof send>> | undefined;
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  const pollMs = options.pollMs ?? 200,
    readMs = options.readMs ?? 60000;
  for (let waited = 0; ; waited += pollMs) {
    try {
      set ??= await send(
        packs
          ? await client.call('config.get_v2', { version: 2 }, options)
          : await client.call('config.get', { version: 1 }, options),
      );
      await set();
      return;
    } catch (error) {
      if (isXyfError(error, 'busy') && waited < readMs) {
        await client.pause(pollMs, options.signal);
        continue;
      }
      if (isXyfError(error, 'refused')) {
        const reason = String(error.fields?.['reason'] ?? '') || 'the inputs cannot be saved';
        throw new XyfError('refused', reason, {
          command: error.command ?? 'config.set',
          status: error.status,
          fields: error.fields,
          cause: error,
        });
      }
      throw error;
    }
  }
}

/**
 * Destructive: saves the inputs (config.set); nothing changes until the next boot. With packs, the content packs are
 * saved (config.set version 2, bound to the base config.get reported). Busy: sent again for up to readMs. Inputs the
 * device refuses are an XyfError with code 'refused' and the device's reason as its message; on success it resolves
 * with config.get once the record is written.
 */
export async function configSet(
  client: Client,
  request: InputsRequest,
  options: CallOptions & { readMs?: number; pollMs?: number } = {},
): Promise<SavedInputs> {
  await configSend(client, request, options);
  const pollMs = options.pollMs ?? 200;
  for (let waited = 0; ; waited += pollMs) {
    const saved = await configGet(client, { ...options, readMs: 0 }).catch((error: unknown) => {
      if (isXyfError(error, 'busy')) return null;
      throw error;
    });
    if (saved && saved.write !== 'writing') return saved;
    if (waited > 30000)
      throw new XyfError('timeout', 'config.set: the inputs were not written in time', { command: 'config.set' });
    await client.pause(pollMs, options.signal);
  }
}

/**
 * Picks library entry id as the startup firmware (config.startup, protocol 1.45), as the OP-XY's Firmware page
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
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  for (let waited = 0; ; waited += pollMs) {
    try {
      await client.call('config.startup', { version: 1, prepare: prepare ? 1 : 0, id }, call);
      return;
    } catch (error) {
      if (!isXyfError(error, 'busy') || waited >= readMs) throw error;
      await client.pause(pollMs, call.signal);
    }
  }
}

/** How the menu's running or last sequence (the setup, a boot's plan) stands: menu.converge mode 0, which starts
 * nothing. stopped: it ended early, with the menu's words. */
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
  const r = await client.call('menu.converge', { ...fields, sha256: await sha256(body) }, options);
  return {
    state: (['idle', 'running', 'stopped', 'booting'] as const)[r.state] ?? 'idle',
    reason: r.reason,
    job: r.job,
  };
}
