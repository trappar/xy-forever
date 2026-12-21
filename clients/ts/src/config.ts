// The saved inputs over USB (#26, protocol 1.24): config.get reads them, config.set saves a selection as the device's
// Mods page does. The device reads its package list again, checks that the selection can be built and saves it (or
// refuses, saying why). Nothing is built then: the next boot of XY Forever converges to what is saved (#197). Safe mode
// (Boot without mods) is a recovery action on the device only: config.set carries it, and configSet sends it back as
// saved, never changing it. Version 2 of both (protocol 1.36, #290) carries the content packs too: the names turned on
// (one choice for every base since 1.39, #413) and the delete marks, saved with the selection (the next boot applies
// them).
import { sha256 } from './client.ts';
import type { CallOptions, Client } from './client.ts';
import { XyfError, isXyfError } from './errors.ts';
import { packInputs, packText } from './mods-config.ts';
import type { PackInputs } from './mods-config.ts';
import { encodeConfigSetRequest, encodeConfigSetV2Request } from './v1.ts';

/** config.get / config.set flags (safe: kept as saved, never set here). */
export const CONFIG_FLAGS = { expanded: 1, safe: 2, unverified: 4 } as const;

export interface SavedInputs {
  /** A record is saved (config.json); false: no mods, the default stock entry boots. */
  readonly saved: boolean;
  /** The selection as saved: machine folders, then ext-<id>. */
  readonly mods: readonly string[];
  /** Mod memory is the 4 MiB layout. */
  readonly expanded: boolean;
  /** An unknown base is allowed. */
  readonly unverified: boolean;
  /** 'saved': what boots next; 'writing': a set or a flip on the device waits for its quiet moment; 'failed': its write failed. */
  readonly write: 'saved' | 'writing' | 'failed';
  readonly base: string;
  readonly generation: string;
  /** The content packs saved (config.get version 2); null from a device before protocol 1.36. */
  readonly packs: PackInputs | null;
}

export interface InputsRequest {
  readonly mods: readonly string[];
  readonly expanded?: boolean;
  readonly unverified?: boolean;
  /** Replace the saved content packs too (config.set version 2: every base's choice and the delete marks). */
  readonly packs?: PackInputs;
}

/** config.get version 2, or version 1 (packs null) from a device before protocol 1.36. */
async function readInputs(client: Client, options: CallOptions) {
  try {
    const r = await client.call('config.get_v2', { version: 2 }, options);
    return { ...r, packs: packInputs(r.packs) };
  } catch (error) {
    if (!isXyfError(error, 'unsupported')) throw error;
    return { ...(await client.call('config.get', { version: 1 }, options)), packs: null };
  }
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
    mods: r.mods ? r.mods.split(',') : [],
    expanded: (r.flags & 1) !== 0,
    unverified: (r.flags & 4) !== 0,
    write: r.saving === 0 ? 'saved' : r.saving === 1 ? 'writing' : 'failed',
    base: r.base,
    generation: r.generation,
    packs: r.packs,
  };
}

/** configSet without waiting for the write: resolves once the device took the selection (config.get reports it at
 * once; the device writes it at its next quiet moment). */
export async function configSend(
  client: Client,
  request: InputsRequest,
  options: CallOptions & { readMs?: number; pollMs?: number } = {},
): Promise<void> {
  const packs = request.packs;
  const send = async (saved: { flags: number; base: string }) => {
    const flags =
      (request.expanded ? CONFIG_FLAGS.expanded : 0) |
      (saved.flags & CONFIG_FLAGS.safe) |
      (request.unverified ? CONFIG_FLAGS.unverified : 0);
    const mods = request.mods.join(',');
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
        const reason = String(error.fields?.['reason'] ?? '') || 'the selection cannot be built';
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
 * Destructive: saves a selection and Mod memory (config.set), as flipping the toggles on the device does, safe mode as
 * saved (read with config.get first); it builds nothing (the next boot does). With packs, the content packs are saved
 * with it (config.set version 2, bound to the base config.get reported; a device before protocol 1.36 answers
 * unsupported). The device first reads its package list (busy: sent again for up to readMs). A
 * selection it cannot build is an XyfError with code 'refused' and the device's reason as its message; on success it
 * resolves with config.get once the record is written.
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
      throw new XyfError('timeout', 'config.set: the selection was not written in time', { command: 'config.set' });
    await client.pause(pollMs, options.signal);
  }
}

/**
 * Picks library entry id as the firmware that boots next (config.boots_next, protocol 1.45), as knob 2 on the OP-XY's
 * Firmware page does: config.get reports it at once and the device saves it at a quiet moment. Nothing else changes
 * now (the default, /yaffs2/content/): the next boot switches to it. Asked again while the device answers busy (it
 * converges) for up to readMs. Refused as an XyfError: not_found (no such entry), state (it does not boot alone, or it
 * is marked for deletion); update_required from an OP-XY before 1.45.
 *
 * prepare: pick it and get it ready now: its content is installed at once, still at the menu, so the next start boots
 * straight in (destructive: it rewrites /yaffs2/content/; device tests, and replacing the firmware whose content is
 * in place). An entry whose content is not installed answers `started` (an XyfError): the content switch runs as a
 * job, then the device writes the default (makeDefault follows it).
 */
export async function setBootsNext(
  client: Client,
  id: string,
  options: CallOptions & { readMs?: number; pollMs?: number; prepare?: boolean } = {},
): Promise<void> {
  const { readMs = 10000, pollMs = 200, prepare = false, ...call } = options;
  // Waits are counted in pauses (Client.pause: device time on the simulator), not in wall time.
  for (let waited = 0; ; waited += pollMs) {
    try {
      await client.call('config.boots_next', { version: 1, prepare: prepare ? 1 : 0, id }, call);
      return;
    } catch (error) {
      if (!isXyfError(error, 'busy') || waited >= readMs) throw error;
      await client.pause(pollMs, call.signal);
    }
  }
}
