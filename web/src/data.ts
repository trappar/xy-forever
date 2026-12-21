// What several pages and the sidebar read from the OP-XY (#457): the free space, the sound packs with their saved
// inputs, and the firmware library with what boots next. Each is one TanStack Query, read again after a change. A
// change saved from here shows at once (showChange, savePack); one made on the OP-XY itself shows once checkDevice
// sees it.
import { shownEntry } from './boots-next.ts';
import { useEffect } from 'react';
import { MutationObserver, useQuery } from '@tanstack/react-query';
import {
  changedInputs,
  configGet,
  freeSpace,
  isXyfError,
  libraryBases,
  listPacks,
  packOn,
  replaceable,
  savePackChanges,
  userSpaceAnswered,
} from 'xy-forever';
import type { BaseEntry, Client, ContentPack, PackChange, PackInputs, SavedInputs } from 'xy-forever';
import { useConnection } from './connection.ts';
import { device, deviceBusy, errorText, queryClient } from './device.ts';
import { notice } from './notice.ts';
import { checkSettings } from './settings.ts';

/** Free bytes on the OP-XY's two storages; user is null on an OP-XY before protocol 1.44 (system only). */
export interface Space {
  readonly system: number;
  readonly user: number | null;
}

/** storage.space for each storage; while a job holds the storage (busy), the last value read. */
export async function readSpace(): Promise<Space | null> {
  try {
    const client = device();
    const system = await freeSpace(client, 'system');
    return { system, user: userSpaceAnswered(client) ? await freeSpace(client, 'user') : null };
  } catch (error) {
    if (isXyfError(error, 'busy')) return queryClient.getQueryData<Space | null>(['space']) ?? null;
    throw error;
  }
}

export const useFreeSpace = (enabled: boolean) =>
  useQuery({ queryKey: ['space'], queryFn: readSpace, enabled }).data ?? null;

export interface Packs {
  readonly packs: readonly ContentPack[];
  /** The saved inputs (config.get): null from an OP-XY too old to save packs (protocol before 1.36). */
  readonly saved: SavedInputs;
}

export const usePacks = (enabled = true) =>
  useQuery({
    queryKey: ['packs'],
    queryFn: async (): Promise<Packs> => {
      const client = device();
      return { packs: await listPacks(client), saved: await configGet(client) };
    },
    enabled,
  });

/** How many packs are on, of how many (the sidebar's Content count, the Device page's line); undefined until read. */
export function usePacksOn(): { on: number; total: number } | undefined {
  const packs = usePacks().data;
  return packs && { on: packs.packs.filter((p) => packOn(p, packs.saved.packs)).length, total: packs.packs.length };
}

export interface FirmwareRow extends BaseEntry {
  /** Added here or by xyf dev --persist: it can be replaced and renamed. */
  readonly own: boolean;
}

export interface Library {
  readonly entries: readonly FirmwareRow[];
  /** The saved inputs: base is the firmware that boots next, packs.deleted the delete marks. */
  readonly saved: SavedInputs;
  /** The library's default (state files): the one that starts now, with mods off. */
  readonly running: string | null;
}

export const useLibrary = () =>
  useQuery({
    queryKey: ['firmware'],
    // (a change just saved: the OP-XY writes it in a short job of its own, which each file command waits out)
    queryFn: async (): Promise<Library> => {
      const client = device();
      const entries = (await libraryBases(client)).map((e) => ({ ...shownEntry(e), own: replaceable(e) }));
      return { entries, saved: await configGet(client), running: (await client.readState())?.default ?? null };
    },
  });

/** The saved pack inputs changed in what the pages show (packs, firmware), the rest as read. */
function showInputs(packs: PackInputs): void {
  queryClient.setQueryData<Packs>(['packs'], (d) => d && { ...d, saved: { ...d.saved, packs } });
  queryClient.setQueryData<Library>(['firmware'], (d) => d && { ...d, saved: { ...d.saved, packs } });
}

type Shown = 'packs' | 'firmware';
/** Reads a change shown at once stopped: read again once every change is saved (rereadStopped). */
const stopped = new Set<Shown>();
/** Changes are shown in the order they were made. */
let showing: Promise<void> = Promise.resolve();

/**
 * A change shown at once in what keys hold (show: the cached data changed), then saved (save: its mutation, in the
 * device scope after any earlier one). A read of keys under way is stopped first: its answer, from before the change,
 * would put the row back; rereadStopped reads it again once saved.
 */
export function showChange(keys: readonly Shown[], show: () => void, save: () => void): void {
  showing = showing
    .then(async () => {
      const reading = keys.filter((key) => queryClient.isFetching({ queryKey: [key] }) > 0);
      for (const key of reading) stopped.add(key);
      await Promise.all(reading.map((key) => queryClient.cancelQueries({ queryKey: [key] })));
      show();
      save();
    })
    .catch((error: unknown) => notice(errorText(error), 'error'));
}

/** At the end of a save: the reads a shown change stopped, read again once no other save waits (the OP-XY then has
 * every change). */
export function rereadStopped(): void {
  if (queryClient.isMutating() > 1 || !stopped.size) return; // (the save calling this one counts)
  const keys = [...stopped];
  stopped.clear();
  void reread(...keys);
}

type PackRef = Pick<ContentPack, 'id' | 'source' | 'where'>;
/** Pack changes shown and not sent yet: the next save sends them all, in order, as one config.set. */
let unsent: { pack: PackRef; change: PackChange }[] = [];
/** The pack inputs shown before the first change in unsent: what the OP-XY has once every earlier save is done. */
let unsentBefore: PackInputs | null = null;

/** Sends every change in unsent as one config.set (a mutation in the device scope, after any earlier one). */
async function sendUnsent(): Promise<void> {
  const changes = unsent,
    before = unsentBefore;
  unsent = [];
  unsentBefore = null;
  if (!changes.length) return; // sent with an earlier save
  try {
    await savePackChanges(device(), changes, queryClient.getQueryData<Packs>(['packs'])?.packs ?? [], {
      untilWritten: false,
    });
  } catch (error) {
    unsent = [];
    unsentBefore = null;
    if (before) showInputs(before); // at once: a booting OP-XY (#470) reads nothing more
    if (!isXyfError(error, 'booting')) await reread('packs', 'firmware');
    throw error;
  }
  rereadStopped();
}

/**
 * One change to a pack (or a firmware's delete mark: pack, its library id), shown at once and saved as the OP-XY's own
 * pages save it: the OP-XY takes it at once and writes it at its next quiet moment, which nothing here waits for.
 * Changes made while a save runs go together in the next one, in order. A save that fails puts the rows back as they
 * were before its changes (and drops the changes not sent yet), reads them again (not from an OP-XY that refused it
 * because it started booting, #470: the change never reaches that boot) and says why in the notice.
 */
export function savePack(pack: PackRef, change: PackChange): void {
  showChange(
    ['packs', 'firmware'],
    () => {
      const shown = queryClient.getQueryData<Packs>(['packs']) ?? queryClient.getQueryData<Library>(['firmware']);
      const inputs = shown?.saved.packs;
      const packs = queryClient.getQueryData<Packs>(['packs'])?.packs ?? [];
      if (inputs) {
        if (!unsent.length) unsentBefore = inputs;
        showInputs(changedInputs(inputs, packs, pack, change));
      }
      unsent.push({ pack, change });
    },
    () => void new MutationObserver(queryClient, { mutationFn: sendUnsent }).mutate().catch(() => {}), // (notice)
  );
}

const sorted = (list: readonly string[] | null | undefined) => (list ? [...list].sort() : null);
const packsPrint = (p: PackInputs | null) => JSON.stringify(p && [sorted(p.on), sorted(p.deleted), sorted(p.off)]);

// A switch or delete mark only changes the saved inputs until the next start. A name we haven't seen
// may instead be a new pack or firmware, so keep the full refresh for that case.
function knownInputs(inputs: PackInputs, packs: Packs, lib: Library | undefined): boolean {
  const names = new Set(packs.packs.flatMap((p) => [p.id, p.source]));
  return (
    (inputs.on ?? []).every((id) => names.has(id)) &&
    (inputs.off ?? []).every((id) => names.has(id)) &&
    inputs.deleted.every((id) => names.has(id) || lib?.entries.some((e) => e.id === id))
  );
}

// Focus, visibility and the timer can fire together. A new connection can poll while an old one settles.
const checking = new WeakSet<Client>();

/**
 * Whether the OP-XY's saved inputs (config.get: one small request) still match what the pages show; a change made on
 * the OP-XY itself (its Content or Firmware page, an undo in its changes list) is read again; then its settings, once
 * the Settings page has read them (settings.get, #516). Skipped while this app
 * works with the OP-XY: its own changes show already.
 */
export async function checkDevice(): Promise<void> {
  const { client } = useConnection.getState();
  if (!client || checking.has(client) || deviceBusy()) return;
  let now: SavedInputs;
  checking.add(client);
  try {
    now = await configGet(client, { readMs: 0 });
  } catch {
    if (!client.connected && useConnection.getState().client === client) useConnection.setState({ client: null });
    return; // busy (a job of its own), or an OP-XY that saves no packs: the next check
  } finally {
    checking.delete(client);
  }
  if (deviceBusy() || useConnection.getState().client !== client) return; // a change of ours started meanwhile
  const packs = queryClient.getQueryState<Packs>(['packs']);
  const lib = queryClient.getQueryState<Library>(['firmware']);
  const print = packsPrint(now.packs);
  const packsChanged = packs?.data && packsPrint(packs.data.saved.packs) !== print;
  const marksChanged = lib?.data && packsPrint(lib.data.saved.packs) !== print;
  const baseChanged = lib?.data && lib.data.saved.base !== now.base;
  if (
    (packsChanged || marksChanged) &&
    !baseChanged &&
    now.packs &&
    packs?.data &&
    !packs.isInvalidated &&
    !lib?.isInvalidated &&
    knownInputs(now.packs, packs.data, lib?.data)
  ) {
    showInputs(now.packs);
  } else {
    if (packsChanged) void reread('packs');
    if (baseChanged || marksChanged) void reread('firmware');
  }
  if (deviceBusy()) return;
  checking.add(client);
  await checkSettings(client)
    .catch(() => {}) // busy, or serial off: the next check
    .finally(() => checking.delete(client));
}

/** How often checkDevice runs while the page is in front (and at once when it comes back to the front). */
const CHECK_MS = 3000;

/** While connected: checkDevice every CHECK_MS while this page is in front, and when it comes back to the front. */
export function useDeviceCheck(connected: boolean): void {
  useEffect(() => {
    if (!connected) return;
    const check = (): void => {
      if (document.visibilityState === 'visible') void checkDevice();
    };
    const timer = setInterval(check, CHECK_MS);
    window.addEventListener('focus', check);
    document.addEventListener('visibilitychange', check);
    return () => {
      clearInterval(timer);
      window.removeEventListener('focus', check);
      document.removeEventListener('visibilitychange', check);
    };
  }, [connected]);
}

/** After a change: what the pages and the sidebar show, read again. */
export const reread = (...keys: ('packs' | 'firmware' | 'space' | 'device')[]): Promise<void[]> =>
  Promise.all(keys.map((key) => queryClient.invalidateQueries({ queryKey: [key] })));
