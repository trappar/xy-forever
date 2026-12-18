// What several pages and the sidebar read from the OP-XY (#457): the free space, the sound packs with their saved
// inputs, and the firmware library with what boots next. Each is one TanStack Query, read again after a change.
import { useQuery } from '@tanstack/react-query';
import { configGet, isXyfError, libraryBases, listPacks, replaceable } from 'xy-forever-client';
import type { BaseEntry, ContentPack, SavedInputs } from 'xy-forever-client';
import { device, queryClient } from './device.ts';

/** Free bytes on the OP-XY's storage (storage.space); while a job holds the storage (busy), the last value read. */
async function freeSpace(): Promise<number | null> {
  try {
    const r = await device().call('storage.space', { version: 1 });
    return r.free_high * 2 ** 32 + r.free_low;
  } catch (error) {
    if (isXyfError(error, 'busy')) return queryClient.getQueryData<number | null>(['space']) ?? null;
    throw error;
  }
}

export const useFreeSpace = (enabled: boolean) =>
  useQuery({ queryKey: ['space'], queryFn: freeSpace, enabled }).data ?? null;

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
    queryFn: async (): Promise<Library> => {
      const client = device();
      const entries = (await libraryBases(client)).map((e) => ({ ...e, own: replaceable(e) }));
      return { entries, saved: await configGet(client), running: (await client.readState())?.default ?? null };
    },
  });

/** After a change: what the pages and the sidebar show, read again. */
export const reread = (...keys: ('packs' | 'firmware' | 'space' | 'device')[]): Promise<void[]> =>
  Promise.all(keys.map((key) => queryClient.invalidateQueries({ queryKey: [key] })));

export function bytesText(n: number): string {
  if (n < 1 << 20) return `${(n / 1024).toFixed(1)} KiB`;
  const mib = n / (1 << 20);
  return `${mib >= 100 ? Math.round(mib).toLocaleString('en-US') : mib.toFixed(1)} MiB`;
}
